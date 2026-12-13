// Worker threads: each Worker runs Liodas code on its own OS thread with its
// own LiodasVM (isolated heap, so no locking is needed on Liodas objects).
// Workers communicate with their parent and each other through mailboxes that
// carry serialized values (null, bool, num, string, list, map).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uv.h"

#include "liodas.h"
#include "liodas_vm.h"

#include "modules.h"

// ---------------------------------------------------------------------------
// Serialized messages
//
// Values cannot cross VM boundaries as objects, so they are converted to a
// plain C tree when sent and rebuilt in the receiving VM when received.
// ---------------------------------------------------------------------------

typedef enum
{
  M_NULL,
  M_BOOL,
  M_NUM,
  M_STRING,
  M_LIST,
  M_MAP
} MType;

typedef struct MValue MValue;
struct MValue
{
  MType type;
  bool boolean;
  double number;
  char* string;        // Owned copy for M_STRING.
  MValue** items;      // Owned array for M_LIST.
  int count;
  MValue** keys;       // Owned arrays for M_MAP.
  MValue** values;
  int mapCount;
};

static MValue* mvalueNew(MType type)
{
  MValue* m = (MValue*)calloc(1, sizeof(MValue));
  m->type = type;
  return m;
}

static void mvalueFree(MValue* m)
{
  if (m == NULL) return;

  free(m->string);

  for (int i = 0; i < m->count; i++) mvalueFree(m->items[i]);
  free(m->items);

  for (int i = 0; i < m->mapCount; i++)
  {
    mvalueFree(m->keys[i]);
    mvalueFree(m->values[i]);
  }
  free(m->keys);
  free(m->values);

  free(m);
}

// ---------------------------------------------------------------------------
// Mailbox: a thread-safe FIFO of serialized messages.
// ---------------------------------------------------------------------------

typedef struct
{
  uv_mutex_t mutex;
  uv_cond_t cond;
  MValue** messages;
  int count;
  int capacity;
  bool closed;
} Mailbox;

static void mailboxInit(Mailbox* box)
{
  uv_mutex_init(&box->mutex);
  uv_cond_init(&box->cond);
  box->messages = NULL;
  box->count = 0;
  box->capacity = 0;
  box->closed = false;
}

static void mailboxPush(Mailbox* box, MValue* message)
{
  uv_mutex_lock(&box->mutex);

  if (box->count == box->capacity)
  {
    box->capacity = box->capacity == 0 ? 8 : box->capacity * 2;
    box->messages = (MValue**)realloc(box->messages,
                                      box->capacity * sizeof(MValue*));
  }
  box->messages[box->count++] = message;

  uv_cond_signal(&box->cond);
  uv_mutex_unlock(&box->mutex);
}

// Returns the next message, or NULL when the mailbox is closed and empty.
static MValue* mailboxPop(Mailbox* box)
{
  uv_mutex_lock(&box->mutex);

  while (box->count == 0 && !box->closed)
  {
    uv_cond_wait(&box->cond, &box->mutex);
  }

  MValue* message = NULL;
  if (box->count > 0)
  {
    message = box->messages[0];
    memmove(box->messages, box->messages + 1,
            (box->count - 1) * sizeof(MValue*));
    box->count--;
  }

  uv_mutex_unlock(&box->mutex);
  return message;
}

static void mailboxClose(Mailbox* box)
{
  uv_mutex_lock(&box->mutex);
  box->closed = true;
  uv_cond_broadcast(&box->cond);
  uv_mutex_unlock(&box->mutex);
}

// ---------------------------------------------------------------------------
// Worker registry (only touched on the parent VM's thread).
// ---------------------------------------------------------------------------

#define MAX_WORKERS 256

// Each WorkerState is intentionally never freed: the worker thread may still
// reference it when the Liodas-side Worker object is garbage collected. The
// struct is tiny and the registry slot keeps ids stable.
typedef struct
{
  uv_thread_t thread;
  LiodasVM* vm;          // Owned by the worker thread; NULL until it starts.
  Mailbox in;          // Messages from the parent to the worker.
  Mailbox out;         // Messages from the worker to the parent.
  char* code;          // Owned copy of the worker source.
  volatile bool exited;
} WorkerState;

static WorkerState* registry[MAX_WORKERS];

static WorkerState* registryGet(int id)
{
  if (id < 0 || id >= MAX_WORKERS) return NULL;
  return registry[id];
}

static int registryAdd(WorkerState* state)
{
  for (int i = 0; i < MAX_WORKERS; i++)
  {
    if (registry[i] == NULL)
    {
      registry[i] = state;
      return i;
    }
  }
  return -1;
}

// ---------------------------------------------------------------------------
// Value serialization
// ---------------------------------------------------------------------------

static void runtimeError(LiodasVM* vm, const char* message)
{
  // Slot 0 is free to use for the error value in foreign methods.
  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 0, message);
  liodasAbortFiber(vm, 0);
}

// Serializes the Liodas [value] into a freshly allocated MValue.
// Returns NULL and sets [error] if the value cannot be sent.
static MValue* serializeValue(LiodasVM* vm, Value value, const char** error)
{
  if (IS_NULL(value)) return mvalueNew(M_NULL);

  if (IS_BOOL(value))
  {
    MValue* m = mvalueNew(M_BOOL);
    m->boolean = AS_BOOL(value);
    return m;
  }

  if (IS_NUM(value))
  {
    MValue* m = mvalueNew(M_NUM);
    m->number = AS_NUM(value);
    return m;
  }

  if (IS_STRING(value))
  {
    ObjString* string = AS_STRING(value);
    MValue* m = mvalueNew(M_STRING);
    m->string = (char*)malloc(string->length + 1);
    memcpy(m->string, string->value, string->length);
    m->string[string->length] = '\0';
    return m;
  }

  if (IS_LIST(value))
  {
    ObjList* list = AS_LIST(value);
    MValue* m = mvalueNew(M_LIST);
    m->count = list->elements.count;
    m->items = (MValue**)calloc(m->count == 0 ? 1 : m->count,
                                sizeof(MValue*));

    for (int i = 0; i < m->count; i++)
    {
      m->items[i] = serializeValue(vm, list->elements.data[i], error);
      if (m->items[i] == NULL) return NULL;
    }
    return m;
  }

  if (IS_MAP(value))
  {
    ObjMap* map = AS_MAP(value);
    MValue* m = mvalueNew(M_MAP);

    // Count live entries first.
    for (uint32_t i = 0; i < map->capacity; i++)
    {
      if (!IS_UNDEFINED(map->entries[i].key)) m->mapCount++;
    }

    m->keys = (MValue**)calloc(m->mapCount == 0 ? 1 : m->mapCount,
                               sizeof(MValue*));
    m->values = (MValue**)calloc(m->mapCount == 0 ? 1 : m->mapCount,
                                 sizeof(MValue*));

    int index = 0;
    for (uint32_t i = 0; i < map->capacity && index < m->mapCount; i++)
    {
      if (IS_UNDEFINED(map->entries[i].key)) continue;

      m->keys[index] = serializeValue(vm, map->entries[i].key, error);
      if (m->keys[index] == NULL) return NULL;
      m->values[index] = serializeValue(vm, map->entries[i].value, error);
      if (m->values[index] == NULL) return NULL;
      index++;
    }
    return m;
  }

  *error = "Only null, bool, num, string, list and map values can be sent "
           "between workers.";
  return NULL;
}

// Rebuilds a Liodas value from [m] and stores it in [slot] of [vm].
static void deserializeValue(LiodasVM* vm, MValue* m, int slot)
{
  switch (m->type)
  {
    case M_NULL:
      liodasSetSlotNull(vm, slot);
      break;

    case M_BOOL:
      liodasSetSlotBool(vm, slot, m->boolean);
      break;

    case M_NUM:
      liodasSetSlotDouble(vm, slot, m->number);
      break;

    case M_STRING:
      liodasSetSlotString(vm, slot, m->string);
      break;

    case M_LIST:
    {
      liodasSetSlotNewList(vm, slot);
      for (int i = 0; i < m->count; i++)
      {
        liodasEnsureSlots(vm, slot + 2);
        deserializeValue(vm, m->items[i], slot + 1);
        liodasInsertInList(vm, slot, i, slot + 1);
      }
      break;
    }

    case M_MAP:
    {
      liodasSetSlotNewMap(vm, slot);
      for (int i = 0; i < m->mapCount; i++)
      {
        liodasEnsureSlots(vm, slot + 3);
        deserializeValue(vm, m->keys[i], slot + 1);
        deserializeValue(vm, m->values[i], slot + 2);
        liodasSetMapValue(vm, slot, slot + 1, slot + 2);
      }
      break;
    }
  }
}

// ---------------------------------------------------------------------------
// Worker thread
// ---------------------------------------------------------------------------

static void workerWrite(LiodasVM* vm, const char* text)
{
  printf("%s", text);
}

static void workerError(LiodasVM* vm, LiodasErrorType type,
                        const char* module, int line, const char* message)
{
  switch (type)
  {
    case LIODAS_ERROR_COMPILE:
      fprintf(stderr, "[worker %s line %d] %s\n", module, line, message);
      break;

    case LIODAS_ERROR_RUNTIME:
      fprintf(stderr, "[worker] %s\n", message);
      break;

    case LIODAS_ERROR_STACK_TRACE:
      fprintf(stderr, "[worker %s line %d] in %s\n", module, line, message);
      break;
  }
}

// Loads only the "worker" module inside worker VMs. Other modules (io, os,
// etc.) depend on the parent process's event loop and are unavailable.
static LiodasLoadModuleResult workerLoadModule(LiodasVM* vm, const char* module)
{
  LiodasLoadModuleResult result = {0};

  if (strcmp(module, "worker") != 0) return result;

  return loadBuiltInModule(module);
}

static LiodasForeignMethodFn workerBindForeign(LiodasVM* vm, const char* module,
    const char* className, bool isStatic, const char* signature)
{
  return bindBuiltInForeignMethod(vm, module, className, isStatic, signature);
}

static void workerMain(void* arg)
{
  WorkerState* state = (WorkerState*)arg;

  LiodasConfiguration config;
  liodasInitConfiguration(&config);
  config.bindForeignMethodFn = workerBindForeign;
  config.loadModuleFn = workerLoadModule;
  config.writeFn = workerWrite;
  config.errorFn = workerError;
  config.userData = state;

  LiodasVM* vm = liodasNewVM(&config);
  state->vm = vm;

  // Give the worker access to Worker.sendMessage/recvMessage.
  const char* prelude = "import \"worker\" for Worker\n";
  size_t preludeLength = strlen(prelude);
  size_t codeLength = strlen(state->code);
  char* source = (char*)malloc(codeLength + preludeLength + 1);
  memcpy(source, prelude, preludeLength);
  memcpy(source + preludeLength, state->code, codeLength + 1);

  liodasInterpret(vm, "worker_main", source);
  free(source);

  // Signal completion so blocked receivers wake up.
  mailboxClose(&state->out);
  mailboxClose(&state->in);

  liodasFreeVM(vm);
  state->vm = NULL;
  state->exited = true;

  free(state->code);
  state->code = NULL;
  // Mailbox structs and the state itself are intentionally leaked: the
  // registry keeps the id valid for the finalizer.
}

// ---------------------------------------------------------------------------
// Foreign methods
// ---------------------------------------------------------------------------

// <allocate>: stores the worker id passed to `Worker.new_(id)`.
void workerAllocate(LiodasVM* vm)
{
  int* id = (int*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(int));
  *id = (int)liodasGetSlotDouble(vm, 1);
}

// <finalize>: wakes up anyone blocked on this worker's mailboxes.
void workerFinalize(void* data)
{
  int id = *(int*)data;
  WorkerState* state = registryGet(id);
  if (state == NULL) return;

  mailboxClose(&state->in);
  mailboxClose(&state->out);
}

// Reads the file at [path] into a malloc'd string, or NULL if not found.
static char* readWorkerFile(const char* path)
{
  FILE* file = fopen(path, "rb");
  if (file == NULL) return NULL;

  fseek(file, 0L, SEEK_END);
  long size = ftell(file);
  rewind(file);

  char* buffer = (char*)malloc(size + 1);
  if (buffer == NULL || fread(buffer, 1, size, file) != (size_t)size)
  {
    fclose(file);
    free(buffer);
    return NULL;
  }

  buffer[size] = '\0';
  fclose(file);
  return buffer;
}

// Shared implementation for Worker.spawn_ and Worker.spawnFile_.
static void spawnWorker(LiodasVM* vm, const char* code)
{
  WorkerState* state = (WorkerState*)calloc(1, sizeof(WorkerState));
  state->code = strdup(code);
  mailboxInit(&state->in);
  mailboxInit(&state->out);

  int id = registryAdd(state);
  if (id == -1)
  {
    runtimeError(vm, "Too many workers.");
    free(state->code);
    free(state);
    return;
  }

  if (uv_thread_create(&state->thread, workerMain, state) != 0)
  {
    registry[id] = NULL;
    runtimeError(vm, "Could not create worker thread.");
    free(state->code);
    free(state);
    return;
  }

  liodasSetSlotDouble(vm, 0, id);
}

// Worker.spawn_(code): creates the thread and returns its registry id.
void workerSpawn(LiodasVM* vm)
{
  spawnWorker(vm, liodasGetSlotString(vm, 1));
}

// Worker.spawnFile_(path): reads the file and spawns a worker with it.
void workerSpawnFile(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  char* code = readWorkerFile(path);
  if (code == NULL)
  {
    runtimeError(vm, "Could not read worker file.");
    return;
  }

  spawnWorker(vm, code);
  free(code);
}

// worker.send_(value): serializes the value and queues it for the worker.
void workerSend(LiodasVM* vm)
{
  int id = *(int*)liodasGetSlotForeign(vm, 0);
  WorkerState* state = registryGet(id);
  if (state == NULL)
  {
    runtimeError(vm, "Worker is not running.");
    return;
  }

  const char* error = NULL;
  MValue* message = serializeValue(vm, vm->apiStack[1], &error);
  if (message == NULL)
  {
    runtimeError(vm, error);
    return;
  }

  mailboxPush(&state->in, message);
  liodasSetSlotNull(vm, 0);
}

// worker.recv_(): blocks until the worker sends a value or exits.
void workerRecv(LiodasVM* vm)
{
  int id = *(int*)liodasGetSlotForeign(vm, 0);
  WorkerState* state = registryGet(id);
  if (state == NULL)
  {
    runtimeError(vm, "Worker is not running.");
    return;
  }

  MValue* message = mailboxPop(&state->out);
  if (message == NULL)
  {
    // Worker exited and there is nothing left to receive.
    liodasSetSlotNull(vm, 0);
    return;
  }

  deserializeValue(vm, message, 0);
  mvalueFree(message);
}

// Worker.sendMessage_(value): called inside a worker VM to reply to the
// parent. The worker's own mailbox is found through the VM's user data.
void workerSendMessage(LiodasVM* vm)
{
  WorkerState* state = (WorkerState*)liodasGetUserData(vm);
  if (state == NULL)
  {
    runtimeError(vm, "Worker.sendMessage can only be called inside a worker.");
    return;
  }

  const char* error = NULL;
  MValue* message = serializeValue(vm, vm->apiStack[1], &error);
  if (message == NULL)
  {
    runtimeError(vm, error);
    return;
  }

  mailboxPush(&state->out, message);
  liodasSetSlotNull(vm, 0);
}

// Worker.recvMessage_(): called inside a worker VM to receive the next
// message from the parent. Returns null when the parent is done sending.
void workerRecvMessage(LiodasVM* vm)
{
  WorkerState* state = (WorkerState*)liodasGetUserData(vm);
  if (state == NULL)
  {
    runtimeError(vm, "Worker.recvMessage can only be called inside a worker.");
    return;
  }

  MValue* message = mailboxPop(&state->in);
  if (message == NULL)
  {
    liodasSetSlotNull(vm, 0);
    return;
  }

  deserializeValue(vm, message, 0);
  mvalueFree(message);
}
