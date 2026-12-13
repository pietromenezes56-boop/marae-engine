// Precompiled core module snapshot: serializes the object graph produced by
// interpreting liodas_core.liodas so later VM boots can skip parsing,
// compiling, and interpreting it entirely.
//
// Format (all integers little-endian):
//   char[8]   magic "LIODASNP"
//   u32       version
//   u64       fingerprint (core source + struct sizes + build timestamp)
//   u32       symbolCount, then symbolCount x {u32 len, bytes}
//             (vm->methodNames strings in index order)
//   u32       objectCount
//   objectCount x 12-byte headers {u8 type, u8 pad[3], u32 a, u32 b}
//   then payloads in the same order.
//
// Every payload begins with a u32 classObj reference. References between
// objects are u32 ids into the object table (0xFFFFFFFF = null). Primitive,
// foreign, and function-call method slots are stored as METHOD_NONE and
// restored by re-running the primitive bindings after load; inherited slots
// are refilled by liodasSnapshotFixup.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "liodas_snapshot.h"
#include "liodas_common.h"
#include "liodas_core.h"
#include "liodas_math.h"
#include "liodas_utils.h"

#define SNAP_MAGIC "LIODASNP"
#define SNAP_MAGIC_LEN 8
#define SNAP_VERSION 1u

#define SNAP_NULL_REF 0xFFFFFFFFu
#define SNAP_MAX_FILE_SIZE (64u * 1024u * 1024u)

// ---------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------

typedef struct
{
  LiodasVM* vm;
  uint8_t* data;
  size_t len;
  size_t cap;
} SnapBuf;

static void swFree(LiodasVM* vm, SnapBuf* b)
{
  if (b->data != NULL) liodasReallocate(vm, b->data, b->cap, 0);
  b->data = NULL;
  b->len = b->cap = 0;
}

static bool swNeed(SnapBuf* b, size_t n)
{
  if (b->len + n <= b->cap) return true;
  size_t cap = b->cap == 0 ? 4096 : b->cap;
  while (cap < b->len + n) cap *= 2;
  uint8_t* p = (uint8_t*)liodasReallocate(b->vm, b->data, b->cap, cap);
  if (p == NULL) return false;
  b->data = p;
  b->cap = cap;
  return true;
}

static bool sw8(SnapBuf* b, uint8_t v)
{
  if (!swNeed(b, 1)) return false;
  b->data[b->len++] = v;
  return true;
}

static bool sw32(SnapBuf* b, uint32_t v)
{
  if (!swNeed(b, 4)) return false;
  memcpy(b->data + b->len, &v, 4);
  b->len += 4;
  return true;
}

static bool sw64(SnapBuf* b, uint64_t v)
{
  if (!swNeed(b, 8)) return false;
  memcpy(b->data + b->len, &v, 8);
  b->len += 8;
  return true;
}

static bool swBytes(SnapBuf* b, const void* data, size_t n)
{
  if (n == 0) return true;
  if (!swNeed(b, n)) return false;
  memcpy(b->data + b->len, data, n);
  b->len += n;
  return true;
}

// Writes a Value: tag u32 0 = immediate, 1 = object id (u32 follows).
static bool swValue(SnapBuf* b, Value v, int objId)
{
#if LIODAS_NAN_TAGGING
  if (IS_OBJ(v))
  {
    return sw32(b, 1) && sw32(b, (uint32_t)objId);
  }
  return sw32(b, 0) && sw64(b, v);
#else
  if (v.type == VAL_OBJ)
  {
    return sw32(b, 1) && sw32(b, (uint32_t)objId);
  }
  if (!sw32(b, 0) || !sw32(b, (uint32_t)v.type)) return false;
  if (v.type == VAL_NUM) return sw64(b, liodasDoubleToBits(v.as.num));
  return true;
#endif
}

// ---------------------------------------------------------------------------
// Object collection (save side)
// ---------------------------------------------------------------------------

typedef struct
{
  Obj** objs;      // id -> object
  int count;
  int cap;

  uint32_t* map;   // open addressing: stores id+1, 0 = empty
  int mapCap;
} SnapSet;

static uint32_t snapHashPtr(Obj* obj)
{
  uintptr_t p = (uintptr_t)obj;
  return (uint32_t)((p >> 4) ^ (p >> 16));
}

static void snapSetInit(SnapSet* s)
{
  memset(s, 0, sizeof(*s));
  s->mapCap = 1024;
  s->map = (uint32_t*)calloc((size_t)s->mapCap, sizeof(uint32_t));
}

static void snapSetFree(LiodasVM* vm, SnapSet* s)
{
  if (s->objs != NULL) liodasReallocate(vm, s->objs, (size_t)s->cap * sizeof(Obj*), 0);
  free(s->map);
  memset(s, 0, sizeof(*s));
}

static int snapFind(SnapSet* s, Obj* obj)
{
  if (s->map == NULL) return -1;
  uint32_t slot = snapHashPtr(obj) & (uint32_t)(s->mapCap - 1);
  while (s->map[slot] != 0)
  {
    if (s->objs[s->map[slot] - 1] == obj) return (int)s->map[slot] - 1;
    slot = (slot + 1) & (uint32_t)(s->mapCap - 1);
  }
  return -1;
}

static int snapSetAdd(SnapSet* s, LiodasVM* vm, Obj* obj)
{
  int existing = snapFind(s, obj);
  if (existing >= 0) return existing;

  if ((s->count + 1) * 4 > s->mapCap * 3)
  {
    int newCap = s->mapCap * 2;
    uint32_t* nm = (uint32_t*)calloc((size_t)newCap, sizeof(uint32_t));
    if (nm == NULL) return -1;
    for (int i = 0; i < s->count; i++)
    {
      uint32_t sl = snapHashPtr(s->objs[i]) & (uint32_t)(newCap - 1);
      while (nm[sl] != 0) sl = (sl + 1) & (uint32_t)(newCap - 1);
      nm[sl] = (uint32_t)(i + 1);
    }
    free(s->map);
    s->map = nm;
    s->mapCap = newCap;
  }

  if (s->count == s->cap)
  {
    int cap = s->cap == 0 ? 256 : s->cap * 2;
    Obj** p = (Obj**)liodasReallocate(vm, s->objs,
                                      (size_t)s->cap * sizeof(Obj*),
                                      (size_t)cap * sizeof(Obj*));
    if (p == NULL) return -1;
    s->objs = p;
    s->cap = cap;
  }

  int id = s->count++;
  s->objs[id] = obj;
  uint32_t slot = snapHashPtr(obj) & (uint32_t)(s->mapCap - 1);
  while (s->map[slot] != 0) slot = (slot + 1) & (uint32_t)(s->mapCap - 1);
  s->map[slot] = (uint32_t)(id + 1);
  return id;
}

static bool snapSupportedType(ObjType type)
{
  switch (type)
  {
    case OBJ_STRING:
    case OBJ_FN:
    case OBJ_CLOSURE:
    case OBJ_UPVALUE:
    case OBJ_CLASS:
    case OBJ_MODULE:
    case OBJ_INSTANCE:
      return true;
    default:
      return false;
  }
}

typedef struct
{
  Obj** data;
  int count;
  int cap;
} SnapStack;

static bool snapPush(LiodasVM* vm, SnapStack* st, Obj* obj)
{
  if (st->count == st->cap)
  {
    int ncap = st->cap == 0 ? 256 : st->cap * 2;
    Obj** p = (Obj**)liodasReallocate(vm, st->data,
                                      (size_t)st->cap * sizeof(Obj*),
                                      (size_t)ncap * sizeof(Obj*));
    if (p == NULL) return false;
    st->data = p;
    st->cap = ncap;
  }
  st->data[st->count++] = obj;
  return true;
}

#define SNAP_VISIT(v)                                                          \
  do                                                                          \
  {                                                                           \
    if (IS_OBJ(v))                                                            \
    {                                                                         \
      Obj* child = AS_OBJ(v);                                                 \
      if (!snapSupportedType(child->type)) return false;                      \
      if (snapFind(set, child) < 0)                                           \
      {                                                                       \
        if (snapSetAdd(set, vm, child) < 0) return false;                      \
        if (!snapPush(vm, st, child)) return false;                            \
      }                                                                       \
    }                                                                         \
  } while (0)

// Visits every object directly referenced by [obj]. Returns false on
// unsupported types or allocation failure.
static bool snapVisitChildren(LiodasVM* vm, Obj* obj, SnapSet* set,
                              SnapStack* st)
{
  switch (obj->type)
  {
    case OBJ_STRING:
      break;

    case OBJ_FN:
    {
      ObjFn* fn = (ObjFn*)obj;
      SNAP_VISIT(OBJ_VAL(fn->module));
      for (int i = 0; i < fn->constants.count; i++)
      {
        SNAP_VISIT(fn->constants.data[i]);
      }
      break;
    }

    case OBJ_CLOSURE:
    {
      ObjClosure* closure = (ObjClosure*)obj;
      SNAP_VISIT(OBJ_VAL(closure->fn));
      for (int i = 0; i < closure->fn->numUpvalues; i++)
      {
        SNAP_VISIT(OBJ_VAL(closure->upvalues[i]));
      }
      break;
    }

    case OBJ_UPVALUE:
    {
      ObjUpvalue* upvalue = (ObjUpvalue*)obj;
      // Open upvalues point into a fiber stack that no longer exists after
      // boot; they must have been closed. Bail out if not.
      if (upvalue->value != &upvalue->closed) return false;
      SNAP_VISIT(upvalue->closed);
      break;
    }

    case OBJ_CLASS:
    {
      ObjClass* classObj = (ObjClass*)obj;
      SNAP_VISIT(OBJ_VAL(classObj->name));
      if (classObj->superclass != NULL) SNAP_VISIT(OBJ_VAL(classObj->superclass));
      if (classObj->obj.classObj != NULL) SNAP_VISIT(OBJ_VAL(classObj->obj.classObj));
      SNAP_VISIT(classObj->attributes);
      for (int i = 0; i < classObj->methods.count; i++)
      {
        if (classObj->methods.data[i].type == METHOD_BLOCK)
        {
          SNAP_VISIT(OBJ_VAL(classObj->methods.data[i].as.closure));
        }
      }
      break;
    }

    case OBJ_MODULE:
    {
      ObjModule* module = (ObjModule*)obj;
      if (module->name != NULL) SNAP_VISIT(OBJ_VAL(module->name));
      for (int i = 0; i < module->variables.count; i++)
      {
        SNAP_VISIT(module->variables.data[i]);
      }
      for (int i = 0; i < module->variableNames.count; i++)
      {
        SNAP_VISIT(OBJ_VAL(module->variableNames.data[i]));
      }
      break;
    }

    case OBJ_INSTANCE:
    {
      ObjInstance* instance = (ObjInstance*)obj;
      SNAP_VISIT(OBJ_VAL(instance->obj.classObj));
      int n = instance->obj.classObj != NULL
          ? instance->obj.classObj->numFields : 0;
      for (int i = 0; i < n; i++) SNAP_VISIT(instance->fields[i]);
      break;
    }

    default:
      return false;
  }

#undef SNAP_VISIT
  return true;
}

// Collects every object reachable from [coreModule]. The module is always
// id 0. Returns false if the graph contains something unserializable.
static bool snapCollect(LiodasVM* vm, ObjModule* coreModule, SnapSet* set)
{
  SnapStack st = { NULL, 0, 0 };
  bool ok = false;

  if (snapSetAdd(set, vm, (Obj*)coreModule) < 0) goto done;
  if (!snapPush(vm, &st, (Obj*)coreModule)) goto done;

  while (st.count > 0)
  {
    Obj* obj = st.data[--st.count];
    if (!snapSupportedType(obj->type)) goto done;
    if (!snapVisitChildren(vm, obj, set, &st)) goto done;
  }

  ok = true;

done:
  if (st.data != NULL)
  {
    liodasReallocate(vm, st.data, (size_t)st.cap * sizeof(Obj*), 0);
  }
  return ok;
}

// ---------------------------------------------------------------------------
// Save
// ---------------------------------------------------------------------------

static bool swHeader(SnapBuf* b, Obj* obj, uint32_t a, uint32_t c)
{
  return sw8(b, (uint8_t)obj->type) &&
         sw8(b, 0) && sw8(b, 0) && sw8(b, 0) &&
         sw32(b, a) && sw32(b, c);
}

static bool swObjRef(SnapBuf* b, SnapSet* set, Obj* obj)
{
  if (obj == NULL) return sw32(b, SNAP_NULL_REF);
  int id = snapFind(set, obj);
  if (id < 0) return false;
  return sw32(b, (uint32_t)id);
}

static bool swValueRef(SnapBuf* b, SnapSet* set, Value v)
{
  int id = IS_OBJ(v) ? snapFind(set, AS_OBJ(v)) : -1;
  if (IS_OBJ(v) && id < 0) return false;
  return swValue(b, v, id);
}

// Writes the payload for [obj] (after the classObj ref already written).
static bool swPayload(LiodasVM* vm, SnapBuf* b, Obj* obj, SnapSet* set)
{
  switch (obj->type)
  {
    case OBJ_STRING:
    {
      ObjString* s = (ObjString*)obj;
      return swBytes(b, s->value, s->length);
    }

    case OBJ_FN:
    {
      ObjFn* fn = (ObjFn*)obj;
      if (!swObjRef(b, set, (Obj*)fn->module)) return false;
      if (!sw32(b, (uint32_t)fn->maxSlots)) return false;
      if (!sw32(b, (uint32_t)fn->numUpvalues)) return false;
      if (!sw32(b, (uint32_t)fn->arity)) return false;
      if (!sw32(b, (uint32_t)fn->code.count)) return false;
      if (fn->code.count > 0 &&
          !swBytes(b, fn->code.data, (size_t)fn->code.count)) return false;
      if (!sw32(b, (uint32_t)fn->constants.count)) return false;
      for (int i = 0; i < fn->constants.count; i++)
      {
        if (!swValueRef(b, set, fn->constants.data[i])) return false;
      }
      // Debug info: 0 = none, 1 = name + line table.
      if (fn->debug == NULL)
      {
        if (!sw32(b, 0)) return false;
      }
      else
      {
        if (!sw32(b, 1)) return false;
        const char* name = fn->debug->name;
        size_t nl = name != NULL ? strlen(name) : 0;
        if (!sw32(b, (uint32_t)nl)) return false;
        if (nl > 0 && !swBytes(b, name, nl)) return false;
        if (!sw32(b, (uint32_t)fn->debug->sourceLines.count)) return false;
        for (int i = 0; i < fn->debug->sourceLines.count; i++)
        {
          if (!sw32(b, (uint32_t)fn->debug->sourceLines.data[i])) return false;
        }
      }
      return true;
    }

    case OBJ_CLOSURE:
    {
      ObjClosure* closure = (ObjClosure*)obj;
      if (!swObjRef(b, set, (Obj*)closure->fn)) return false;
      for (int i = 0; i < closure->fn->numUpvalues; i++)
      {
        if (!swObjRef(b, set, (Obj*)closure->upvalues[i])) return false;
      }
      return true;
    }

    case OBJ_UPVALUE:
    {
      ObjUpvalue* upvalue = (ObjUpvalue*)obj;
      return swValueRef(b, set, upvalue->closed);
    }

    case OBJ_CLASS:
    {
      ObjClass* classObj = (ObjClass*)obj;
      if (!swObjRef(b, set, (Obj*)classObj->superclass)) return false;
      if (!swObjRef(b, set, (Obj*)classObj->name)) return false;
      if (!swValueRef(b, set, classObj->attributes)) return false;
      if (!swObjRef(b, set, (Obj*)classObj->obj.classObj)) return false;

      for (int i = 0; i < classObj->methods.count; i++)
      {
        Method* m = &classObj->methods.data[i];
        uint8_t mt = (uint8_t)m->type;
        uint32_t ref = 0;
        if (m->type == METHOD_BLOCK)
        {
          int cid = snapFind(set, (Obj*)m->as.closure);
          if (cid < 0) return false;
          ref = (uint32_t)cid;
        }
        else if (m->type != METHOD_NONE)
        {
          // Primitive/foreign/function-call methods are stripped and
          // restored by re-running the bindings after load.
          mt = (uint8_t)METHOD_NONE;
          ref = 0;
        }
        if (!sw8(b, mt) || !sw8(b, 0) || !sw8(b, 0) || !sw8(b, 0)) return false;
        if (!sw32(b, ref)) return false;
      }
      return true;
    }

    case OBJ_MODULE:
    {
      ObjModule* module = (ObjModule*)obj;
      if (!swObjRef(b, set, (Obj*)module->name)) return false;
      for (int i = 0; i < module->variables.count; i++)
      {
        if (!swValueRef(b, set, module->variables.data[i])) return false;
      }
      for (int i = 0; i < module->variableNames.count; i++)
      {
        ObjString* s = module->variableNames.data[i];
        if (!sw32(b, (uint32_t)s->length)) return false;
        if (!swBytes(b, s->value, s->length)) return false;
      }
      if (!sw32(b, (uint32_t)module->constVariables.count)) return false;
      for (int i = 0; i < module->constVariables.count; i++)
      {
        if (!sw32(b, (uint32_t)module->constVariables.data[i])) return false;
      }
      return true;
    }

    case OBJ_INSTANCE:
    {
      ObjInstance* instance = (ObjInstance*)obj;
      if (!swObjRef(b, set, (Obj*)instance->obj.classObj)) return false;
      int n = instance->obj.classObj->numFields;
      for (int i = 0; i < n; i++)
      {
        if (!swValueRef(b, set, instance->fields[i])) return false;
      }
      return true;
    }

    default:
      return false;
  }
}

// ---------------------------------------------------------------------------
// Fingerprint / path
// ---------------------------------------------------------------------------

static uint64_t fnv1a(const void* data, size_t len, uint64_t h)
{
  const uint8_t* p = (const uint8_t*)data;
  for (size_t i = 0; i < len; i++)
  {
    h ^= p[i];
    h *= 1099511628211ULL;
  }
  return h;
}

uint64_t liodasSnapshotFingerprint(void)
{
  uint64_t h = 14695981039346656037ULL;
  const char* src = liodasCoreModuleSource();
  h = fnv1a(src, strlen(src), h);

  // Mix in struct sizes and the build timestamp so C-level changes
  // invalidate the cache even when the core source is unchanged.
  size_t sizes[] = {
      sizeof(Obj), sizeof(ObjString), sizeof(ObjFn), sizeof(ObjClosure),
      sizeof(ObjUpvalue), sizeof(ObjClass), sizeof(ObjModule),
      sizeof(ObjInstance), sizeof(Value), sizeof(Method) };
  for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
  {
    h = fnv1a(&sizes[i], sizeof(sizes[i]), h);
  }
  // Mix in the Value representation and the snapshot format version so ABI
  // changes invalidate the cache. Deliberately no build timestamp: the cache
  // should survive rebuilds that don't change the core or object layout.
  uint64_t abi = LIODAS_NAN_TAGGING ? 1 : 0;
  h = fnv1a(&abi, sizeof(abi), h);
  uint32_t version = SNAP_VERSION;
  h = fnv1a(&version, sizeof(version), h);
  return h;
}

static bool snapshotPath(char* buf, size_t n, uint64_t fp)
{
  const char* env = getenv("LIODAS_SNAPSHOT");
  if (env != NULL && env[0] == '0') return false;
  if (env != NULL && env[0] != '\0')
  {
    strncpy(buf, env, n - 1);
    buf[n - 1] = '\0';
    return true;
  }

  const char* dir = getenv("TMPDIR");
  if (dir == NULL || dir[0] == '\0') dir = getenv("TEMP");
  if (dir == NULL || dir[0] == '\0') dir = getenv("TMP");
  if (dir == NULL || dir[0] == '\0') dir = "/tmp";

  snprintf(buf, n, "%s/liodas_core_%016llx.snap", dir,
           (unsigned long long)fp);
  return true;
}

// ---------------------------------------------------------------------------
// Public API: save
// ---------------------------------------------------------------------------

void liodasSnapshotSave(LiodasVM* vm, ObjModule* coreModule)
{
#if defined(__EMSCRIPTEN__)
  (void)vm; (void)coreModule;
  return;
#else
  uint64_t fp = liodasSnapshotFingerprint();
  char path[1024];
  if (!snapshotPath(path, sizeof(path), fp)) return;

  SnapSet set;
  snapSetInit(&set);
  SnapBuf headers = { vm, NULL, 0, 0 };
  SnapBuf payloads = { vm, NULL, 0, 0 };
  SnapBuf file = { vm, NULL, 0, 0 };
  bool ok = false;

  if (snapCollect(vm, coreModule, &set))
  {
    // Headers for all objects.
    for (int i = 0; i < set.count; i++)
    {
      Obj* obj = set.objs[i];
      uint32_t a = 0, b = 0;
      switch (obj->type)
      {
        case OBJ_STRING:
          a = ((ObjString*)obj)->length;
          b = ((ObjString*)obj)->hash;
          break;
        case OBJ_FN:
          a = (uint32_t)((ObjFn*)obj)->code.count;
          b = (uint32_t)((ObjFn*)obj)->constants.count;
          break;
        case OBJ_CLOSURE:
          a = (uint32_t)((ObjClosure*)obj)->fn->numUpvalues;
          break;
        case OBJ_UPVALUE:
          break;
        case OBJ_CLASS:
          a = (uint32_t)((ObjClass*)obj)->methods.count;
          b = (uint32_t)((ObjClass*)obj)->numFields;
          break;
        case OBJ_MODULE:
          a = (uint32_t)((ObjModule*)obj)->variables.count;
          b = (uint32_t)((ObjModule*)obj)->variableNames.count;
          break;
        case OBJ_INSTANCE:
          a = (uint32_t)((ObjInstance*)obj)->obj.classObj->numFields;
          break;
        default:
          goto done;
      }
      if (!swHeader(&headers, obj, a, b)) goto done;
    }

    // Payloads in the same order; each starts with the classObj reference.
    for (int i = 0; i < set.count; i++)
    {
      Obj* obj = set.objs[i];
      if (!swObjRef(&payloads, &set, (Obj*)obj->classObj)) goto done;
      if (!swPayload(vm, &payloads, obj, &set)) goto done;
    }

    ok = swBytes(&file, SNAP_MAGIC, SNAP_MAGIC_LEN) &&
         sw32(&file, SNAP_VERSION) &&
         sw64(&file, fp) &&
         sw32(&file, (uint32_t)vm->methodNames.count);

    for (int i = 0; ok && i < vm->methodNames.count; i++)
    {
      ObjString* s = vm->methodNames.data[i];
      ok = sw32(&file, s->length) && swBytes(&file, s->value, s->length);
    }

    ok = ok && sw32(&file, (uint32_t)set.count) &&
         swBytes(&file, headers.data, headers.len) &&
         swBytes(&file, payloads.data, payloads.len);

    if (ok)
    {
      FILE* f = fopen(path, "wb");
      if (f == NULL) { ok = false; goto done; }
      ok = fwrite(file.data, 1, file.len, f) == file.len;
      fclose(f);
    }
  }

done:
  if (getenv("LIODAS_SNAPSHOT_DEBUG") != NULL)
  {
    fprintf(stderr, "liodas snapshot: save %s (%d objects, %zu bytes)\n",
            ok ? "ok" : "FAILED", set.count, file.len);
  }
  swFree(vm, &headers);
  swFree(vm, &payloads);
  swFree(vm, &file);
  snapSetFree(vm, &set);
#endif
}

// ---------------------------------------------------------------------------
// Load
// ---------------------------------------------------------------------------

typedef struct
{
  const uint8_t* p;
  const uint8_t* end;
  bool ok;
} SnapRd;

static uint32_t rd32(SnapRd* r)
{
  if (r->end - r->p < 4) { r->ok = false; return 0; }
  uint32_t v;
  memcpy(&v, r->p, 4);
  r->p += 4;
  return v;
}

static uint64_t rd64(SnapRd* r)
{
  if (r->end - r->p < 8) { r->ok = false; return 0; }
  uint64_t v;
  memcpy(&v, r->p, 8);
  r->p += 8;
  return v;
}

static const uint8_t* rdBytes(SnapRd* r, size_t n)
{
  if (n > (size_t)(r->end - r->p)) { r->ok = false; return NULL; }
  const uint8_t* p = r->p;
  r->p += n;
  return p;
}

// Reads a u32 object reference and resolves it through [objs].
static Obj* rdObj(SnapRd* r, Obj** objs, uint32_t objCount)
{
  uint32_t id = rd32(r);
  if (!r->ok) return NULL;
  if (id == SNAP_NULL_REF) return NULL;
  if (id >= objCount) { r->ok = false; return NULL; }
  return objs[id];
}

// Reads a Value; object references resolve through [objs].
static bool rdValue(SnapRd* r, Obj** objs, uint32_t objCount, Value* out)
{
  uint32_t tag = rd32(r);
  if (!r->ok) return false;
#if LIODAS_NAN_TAGGING
  if (tag == 0)
  {
    uint64_t bits = rd64(r);
    if (!r->ok) return false;
    *out = bits;
    return true;
  }
#else
  if (tag == 0)
  {
    uint32_t t = rd32(r);
    if (!r->ok) return false;
    Value v;
    v.type = (ValueType)t;
    v.as.obj = NULL;
    if (t == VAL_NUM)
    {
      uint64_t bits = rd64(r);
      if (!r->ok) return false;
      double d;
      memcpy(&d, &bits, 8);
      v.as.num = d;
    }
    *out = v;
    return true;
  }
#endif
  if (tag != 1) { r->ok = false; return false; }
  uint32_t id = rd32(r);
  if (!r->ok) return false;
  if (id == SNAP_NULL_REF || id >= objCount) { r->ok = false; return false; }
  *out = OBJ_VAL(objs[id]);
  return true;
}

// Initializes the object header without linking into vm->first. Objects are
// linked only after the whole graph parses successfully, so a malformed
// snapshot can't leave half-initialized objects visible to the GC.
static void snapInitHeader(LiodasVM* vm, Obj* obj, ObjType type)
{
  (void)vm;
  obj->type = type;
  obj->isDark = false;
  obj->classObj = NULL;
  obj->next = NULL;
}

// Parses the snapshot image. The caller must have disabled GC
// (vm->nextGC = (size_t)-1) for the duration. Returns the core module or
// NULL on any failure.
static ObjModule* snapshotParse(LiodasVM* vm, const uint8_t* data, size_t len)
{
  SnapRd r = { data, data + len, true };

  if (len < SNAP_MAGIC_LEN + 4 + 8 + 4) return NULL;
  if (memcmp(r.p, SNAP_MAGIC, SNAP_MAGIC_LEN) != 0) return NULL;
  r.p += SNAP_MAGIC_LEN;

  uint32_t version = rd32(&r);
  uint64_t fp = rd64(&r);
  if (!r.ok || version != SNAP_VERSION) return NULL;
  if (fp != liodasSnapshotFingerprint()) return NULL;

  uint32_t symCount = rd32(&r);
  if (!r.ok || symCount > (1u << 24)) return NULL;
  // Symbols must be restored into an empty table so bytecode symbol
  // indexes line up exactly.
  if (vm->methodNames.count != 0) return NULL;

  // Symbols are restored in index order so bytecode symbol ids match.
  for (uint32_t i = 0; i < symCount; i++)
  {
    uint32_t slen = rd32(&r);
    const uint8_t* s = rdBytes(&r, slen);
    if (!r.ok || slen > (1u << 24)) return NULL;
    liodasSymbolTableEnsure(vm, &vm->methodNames, (const char*)s, slen);
  }

  uint32_t objCount = rd32(&r);
  if (!r.ok || objCount == 0 || objCount > (1u << 22)) return NULL;

  typedef struct { uint8_t type; uint32_t a, b; } SnapHead;
  SnapHead* heads = (SnapHead*)malloc(sizeof(SnapHead) * objCount);
  Obj** objs = (Obj**)calloc(objCount, sizeof(Obj*));
  if (heads == NULL || objs == NULL)
  {
    free(heads);
    free(objs);
    return NULL;
  }

  // Pass 1a: read headers.
  for (uint32_t i = 0; i < objCount; i++)
  {
    if (r.end - r.p < 12) { r.ok = false; break; }
    heads[i].type = r.p[0];
    r.p += 4;  // type + 3 pad bytes
    heads[i].a = rd32(&r);
    heads[i].b = rd32(&r);
  }
  if (!r.ok) { free(heads); free(objs); return NULL; }

  // Pass 1b: create shell objects.
  for (uint32_t i = 0; i < objCount; i++)
  {
    Obj* obj = NULL;
    switch (heads[i].type)
    {
      case OBJ_STRING:
      {
        if (heads[i].a > (64u << 20)) goto fail;
        ObjString* s = ALLOCATE_FLEX(vm, ObjString, char, heads[i].a + 1);
        snapInitHeader(vm, &s->obj, OBJ_STRING);
        s->length = heads[i].a;
        s->hash = heads[i].b;
        s->value[heads[i].a] = '\0';
        obj = &s->obj;
        break;
      }
      case OBJ_FN:
      {
        ObjFn* fn = ALLOCATE(vm, ObjFn);
        snapInitHeader(vm, &fn->obj, OBJ_FN);
        fn->module = NULL;
        fn->maxSlots = 0;
        fn->numUpvalues = 0;
        fn->arity = 0;
        fn->debug = NULL;
        liodasByteBufferInit(&fn->code);
        liodasValueBufferInit(&fn->constants);
        obj = &fn->obj;
        break;
      }
      case OBJ_CLOSURE:
      {
        ObjClosure* c = ALLOCATE_FLEX(vm, ObjClosure, ObjUpvalue*,
                                      (int)heads[i].a);
        snapInitHeader(vm, &c->obj, OBJ_CLOSURE);
        c->fn = NULL;
        for (uint32_t j = 0; j < heads[i].a; j++) c->upvalues[j] = NULL;
        obj = &c->obj;
        break;
      }
      case OBJ_UPVALUE:
      {
        ObjUpvalue* u = ALLOCATE(vm, ObjUpvalue);
        snapInitHeader(vm, &u->obj, OBJ_UPVALUE);
        u->value = &u->closed;
        u->closed = NULL_VAL;
        u->next = NULL;
        obj = &u->obj;
        break;
      }
      case OBJ_CLASS:
      {
        ObjClass* c = ALLOCATE(vm, ObjClass);
        snapInitHeader(vm, &c->obj, OBJ_CLASS);
        c->superclass = NULL;
        c->numFields = (int)heads[i].b;
        c->name = NULL;
        c->attributes = NULL_VAL;
        liodasMethodBufferInit(&c->methods);
        obj = &c->obj;
        break;
      }
      case OBJ_MODULE:
      {
        ObjModule* m = ALLOCATE(vm, ObjModule);
        snapInitHeader(vm, &m->obj, OBJ_MODULE);
        m->name = NULL;
        liodasValueBufferInit(&m->variables);
        liodasSymbolTableInit(&m->variableNames);
        liodasIntBufferInit(&m->constVariables);
        obj = &m->obj;
        break;
      }
      case OBJ_INSTANCE:
      {
        if (heads[i].a > (1u << 20)) goto fail;
        ObjInstance* in = ALLOCATE_FLEX(vm, ObjInstance, Value, heads[i].a);
        snapInitHeader(vm, &in->obj, OBJ_INSTANCE);
        for (uint32_t j = 0; j < heads[i].a; j++) in->fields[j] = NULL_VAL;
        obj = &in->obj;
        break;
      }
      default:
        goto fail;
    }
    objs[i] = obj;
  }

  // Pass 2: parse payloads and fill fields.
  for (uint32_t i = 0; i < objCount && r.ok; i++)
  {
    Obj* obj = objs[i];
    obj->classObj = (ObjClass*)rdObj(&r, objs, objCount);

    switch (heads[i].type)
    {
      case OBJ_STRING:
      {
        ObjString* s = (ObjString*)obj;
        const uint8_t* chars = rdBytes(&r, s->length);
        if (!r.ok) break;
        memcpy(s->value, chars, s->length);
        s->value[s->length] = '\0';
        break;
      }

      case OBJ_FN:
      {
        ObjFn* fn = (ObjFn*)obj;
        fn->module = (ObjModule*)rdObj(&r, objs, objCount);
        fn->maxSlots = (int)rd32(&r);
        fn->numUpvalues = (int)rd32(&r);
        fn->arity = (int)rd32(&r);
        uint32_t codeLen = rd32(&r);
        if (!r.ok || codeLen > (64u << 20)) break;
        const uint8_t* code = rdBytes(&r, codeLen);
        if (!r.ok) break;
        if (codeLen > 0)
        {
          fn->code.data = ALLOCATE_ARRAY(vm, uint8_t, codeLen);
          fn->code.capacity = (int)codeLen;
          fn->code.count = (int)codeLen;
          memcpy(fn->code.data, code, codeLen);
        }
        uint32_t constCount = rd32(&r);
        if (!r.ok || constCount > (1u << 22)) break;
        for (uint32_t j = 0; j < constCount && r.ok; j++)
        {
          Value v;
          if (!rdValue(&r, objs, objCount, &v)) break;
          liodasValueBufferWrite(vm, &fn->constants, v);
        }
        uint32_t hasDebug = rd32(&r);
        if (!r.ok) break;
        if (hasDebug)
        {
          fn->debug = ALLOCATE(vm, FnDebug);
          fn->debug->name = NULL;
          liodasIntBufferInit(&fn->debug->sourceLines);
          uint32_t nl = rd32(&r);
          if (!r.ok || nl > (1u << 20)) break;
          const uint8_t* name = rdBytes(&r, nl);
          if (!r.ok) break;
          if (nl > 0)
          {
            fn->debug->name = ALLOCATE_ARRAY(vm, char, nl + 1);
            memcpy(fn->debug->name, name, nl);
            fn->debug->name[nl] = '\0';
          }
          uint32_t lineCount = rd32(&r);
          if (!r.ok || lineCount > (1u << 24)) break;
          for (uint32_t j = 0; j < lineCount && r.ok; j++)
          {
            int line = (int)rd32(&r);
            liodasIntBufferWrite(vm, &fn->debug->sourceLines, line);
          }
        }
        break;
      }

      case OBJ_CLOSURE:
      {
        ObjClosure* c = (ObjClosure*)obj;
        c->fn = (ObjFn*)rdObj(&r, objs, objCount);
        if (!r.ok || c->fn == NULL) break;
        for (uint32_t j = 0; j < heads[i].a && r.ok; j++)
        {
          c->upvalues[j] = (ObjUpvalue*)rdObj(&r, objs, objCount);
        }
        break;
      }

      case OBJ_UPVALUE:
      {
        ObjUpvalue* u = (ObjUpvalue*)obj;
        if (!rdValue(&r, objs, objCount, &u->closed)) break;
        u->value = &u->closed;
        break;
      }

      case OBJ_CLASS:
      {
        ObjClass* c = (ObjClass*)obj;
        c->superclass = (ObjClass*)rdObj(&r, objs, objCount);
        c->name = (ObjString*)rdObj(&r, objs, objCount);
        if (!rdValue(&r, objs, objCount, &c->attributes)) break;
        c->obj.classObj = (ObjClass*)rdObj(&r, objs, objCount);
        uint32_t mcount = heads[i].a;
        if (!r.ok || mcount > (1u << 20)) break;
        for (uint32_t j = 0; j < mcount && r.ok; j++)
        {
          if (r.end - r.p < 8) { r.ok = false; break; }
          Method m;
          m.type = (MethodType)r.p[0];
          r.p += 4;
          uint32_t ref = rd32(&r);
          m.as.closure = NULL;
          m.as.primitive = NULL;
          m.as.foreign = NULL;
          if (m.type == METHOD_BLOCK)
          {
            if (ref >= objCount) { r.ok = false; break; }
            m.as.closure = (ObjClosure*)objs[ref];
          }
          else
          {
            m.type = METHOD_NONE;
          }
          liodasMethodBufferWrite(vm, &c->methods, m);
        }
        break;
      }

      case OBJ_MODULE:
      {
        ObjModule* m = (ObjModule*)obj;
        m->name = (ObjString*)rdObj(&r, objs, objCount);
        uint32_t varCount = heads[i].a;
        for (uint32_t j = 0; j < varCount && r.ok; j++)
        {
          Value v;
          if (!rdValue(&r, objs, objCount, &v)) break;
          liodasValueBufferWrite(vm, &m->variables, v);
        }
        uint32_t nameCount = heads[i].b;
        for (uint32_t j = 0; j < nameCount && r.ok; j++)
        {
          uint32_t slen = rd32(&r);
          const uint8_t* s = rdBytes(&r, slen);
          if (!r.ok || slen > (1u << 24)) break;
          liodasSymbolTableEnsure(vm, &m->variableNames, (const char*)s, slen);
        }
        // Ensure() deduplicates; a mismatch means indices would not line up
        // with the variables array.
        if (!r.ok || (uint32_t)m->variableNames.count != nameCount)
        {
          r.ok = false;
          break;
        }
        uint32_t constCount = rd32(&r);
        if (!r.ok || constCount > (1u << 22)) break;
        for (uint32_t j = 0; j < constCount && r.ok; j++)
        {
          int cv = (int)rd32(&r);
          liodasIntBufferWrite(vm, &m->constVariables, cv);
        }
        break;
      }

      case OBJ_INSTANCE:
      {
        ObjInstance* in = (ObjInstance*)obj;
        in->obj.classObj = (ObjClass*)rdObj(&r, objs, objCount);
        uint32_t n = heads[i].a;
        for (uint32_t j = 0; j < n && r.ok; j++)
        {
          if (!rdValue(&r, objs, objCount, &in->fields[j])) break;
        }
        break;
      }

      default:
        break;
    }
  }

  if (!r.ok || objs[0] == NULL || objs[0]->type != OBJ_MODULE)
  {
    free(heads);
    free(objs);
    return NULL;
  }

  // Link every object into the VM's object list now that the graph is
  // fully formed. Order doesn't matter for GC.
  for (uint32_t i = 0; i < objCount; i++)
  {
    objs[i]->next = vm->first;
    vm->first = objs[i];
  }

  ObjModule* module = (ObjModule*)objs[0];
  free(heads);
  free(objs);
  return module;

fail:
  free(heads);
  free(objs);
  return NULL;
}

bool liodasSnapshotLoad(LiodasVM* vm, ObjModule** outModule)
{
#if defined(__EMSCRIPTEN__)
  (void)vm; (void)outModule;
  return false;
#else
  uint64_t fp = liodasSnapshotFingerprint();
  char path[1024];
  if (!snapshotPath(path, sizeof(path), fp)) return false;

  FILE* f = fopen(path, "rb");
  if (f == NULL) return false;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
  long size = ftell(f);
  if (size <= 0 || (unsigned long)size > SNAP_MAX_FILE_SIZE)
  {
    fclose(f);
    return false;
  }
  rewind(f);

  uint8_t* data = (uint8_t*)malloc((size_t)size);
  if (data == NULL) { fclose(f); return false; }
  bool readOk = fread(data, 1, (size_t)size, f) == (size_t)size;
  fclose(f);
  if (!readOk) { free(data); return false; }

  // Disable GC while the graph is being rebuilt: freshly allocated objects
  // are not yet reachable from GC roots.
  size_t savedGC = vm->nextGC;
  vm->nextGC = (size_t)-1;

  ObjModule* module = snapshotParse(vm, data, (size_t)size);
  free(data);

  if (module == NULL)
  {
    vm->nextGC = savedGC;
    return false;
  }

  // Register the module under the null key (the core module's key).
  liodasMapSet(vm, vm->modules, NULL_VAL, OBJ_VAL(module));

  vm->nextGC = savedGC;
  *outModule = module;
  return true;
#endif
}

// ---------------------------------------------------------------------------
// Fixup: refill METHOD_NONE slots from superclasses
// ---------------------------------------------------------------------------

void liodasSnapshotFixup(LiodasVM* vm, ObjModule* coreModule)
{
  // Collect every class reachable from module variables, plus metaclasses.
  ObjClass** classes = NULL;
  int count = 0, cap = 0;

#define FIXUP_ADD(c)                                                          \
  do                                                                          \
  {                                                                           \
    ObjClass* cc_ = (c);                                                      \
    bool dup_ = false;                                                        \
    for (int i = 0; i < count; i++)                                           \
      if (classes[i] == cc_) { dup_ = true; break; }                          \
    if (!dup_)                                                                \
    {                                                                         \
      if (count == cap)                                                       \
      {                                                                       \
        int ncap_ = cap == 0 ? 32 : cap * 2;                                  \
        classes = (ObjClass**)liodasReallocate(vm, classes,                   \
            (size_t)cap * sizeof(ObjClass*),                                  \
            (size_t)ncap_ * sizeof(ObjClass*));                               \
        cap = ncap_;                                                          \
      }                                                                       \
      classes[count++] = cc_;                                                 \
    }                                                                         \
  } while (0)

  for (int i = 0; i < coreModule->variables.count; i++)
  {
    Value v = coreModule->variables.data[i];
    if (IS_OBJ(v) && AS_OBJ(v)->type == OBJ_CLASS)
    {
      ObjClass* c = (ObjClass*)AS_OBJ(v);
      FIXUP_ADD(c);
      if (c->obj.classObj != NULL) FIXUP_ADD(c->obj.classObj);
    }
  }

  // Propagate methods downward until stable. Classes deeper in the
  // hierarchy may need multiple passes.
  for (int pass = 0; pass < count; pass++)
  {
    bool changed = false;
    for (int i = 0; i < count; i++)
    {
      ObjClass* c = classes[i];
      ObjClass* sup = c->superclass;
      if (sup == NULL) continue;
      int n = c->methods.count < sup->methods.count
          ? c->methods.count : sup->methods.count;
      for (int j = 0; j < n; j++)
      {
        if (c->methods.data[j].type == METHOD_NONE &&
            sup->methods.data[j].type != METHOD_NONE)
        {
          c->methods.data[j] = sup->methods.data[j];
          changed = true;
        }
      }
    }
    if (!changed) break;
  }

#undef FIXUP_ADD
  if (classes != NULL)
  {
    liodasReallocate(vm, classes, (size_t)cap * sizeof(ObjClass*), 0);
  }
}

const char* liodasCoreModuleSource(void)
{
  return liodasCoreSource();
}
