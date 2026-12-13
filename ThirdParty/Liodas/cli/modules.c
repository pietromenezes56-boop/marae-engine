#include <stdlib.h>
#include <string.h>

#include "modules.h"

#include "io.liodas.inc"
#include "json.liodas.inc"
#include "os.liodas.inc"
#include "repl.liodas.inc"
#include "scheduler.liodas.inc"
#include "timer.liodas.inc"
#include "worker.liodas.inc"

extern void directoryList(LiodasVM* vm);
extern void directoryCreate(LiodasVM* vm);
extern void directoryDelete(LiodasVM* vm);
extern void fileAllocate(LiodasVM* vm);
extern void fileFinalize(void* data);
extern void fileDelete(LiodasVM* vm);
extern void fileOpen(LiodasVM* vm);
extern void fileSizePath(LiodasVM* vm);
extern void fileClose(LiodasVM* vm);
extern void fileDescriptor(LiodasVM* vm);
extern void fileReadBytes(LiodasVM* vm);
extern void fileRealPath(LiodasVM* vm);
extern void fileSize(LiodasVM* vm);
extern void fileStat(LiodasVM* vm);
extern void fileWriteBytes(LiodasVM* vm);
extern void platformHomePath(LiodasVM* vm);
extern void platformIsPosix(LiodasVM* vm);
extern void platformName(LiodasVM* vm);
extern void processAllArguments(LiodasVM* vm);
extern void processCwd(LiodasVM* vm);
extern void processPid(LiodasVM* vm);
extern void processPpid(LiodasVM* vm);
extern void processVersion(LiodasVM* vm);
extern void statPath(LiodasVM* vm);
extern void statBlockCount(LiodasVM* vm);
extern void statBlockSize(LiodasVM* vm);
extern void statDevice(LiodasVM* vm);
extern void statGroup(LiodasVM* vm);
extern void statInode(LiodasVM* vm);
extern void statLinkCount(LiodasVM* vm);
extern void statMode(LiodasVM* vm);
extern void statSize(LiodasVM* vm);
extern void statSpecialDevice(LiodasVM* vm);
extern void statUser(LiodasVM* vm);
extern void statIsDirectory(LiodasVM* vm);
extern void statIsFile(LiodasVM* vm);
extern void stdinIsRaw(LiodasVM* vm);
extern void stdinIsRawSet(LiodasVM* vm);
extern void stdinIsTerminal(LiodasVM* vm);
extern void stdinReadStart(LiodasVM* vm);
extern void stdinReadStop(LiodasVM* vm);
extern void stdoutFlush(LiodasVM* vm);
extern void schedulerCaptureMethods(LiodasVM* vm);
extern void timerStartTimer(LiodasVM* vm);
extern void workerAllocate(LiodasVM* vm);
extern void workerFinalize(void* data);
extern void workerSpawn(LiodasVM* vm);
extern void workerSpawnFile(LiodasVM* vm);
extern void workerSend(LiodasVM* vm);
extern void workerRecv(LiodasVM* vm);
extern void workerSendMessage(LiodasVM* vm);
extern void workerRecvMessage(LiodasVM* vm);
extern void jsonParse(LiodasVM* vm);
extern void jsonStringify(LiodasVM* vm);

// The maximum number of foreign methods a single class defines. Ideally, we
// would use variable-length arrays for each class in the table below, but
// C++98 doesn't have any easy syntax for nested global static data, so we
// just use worst-case fixed-size arrays instead.
//
// If you add a new method to the longest class below, make sure to bump this.
// Note that it also includes an extra slot for the sentinel value indicating
// the end of the list.
#define MAX_METHODS_PER_CLASS 14

// The maximum number of foreign classes a single built-in module defines.
//
// If you add a new class to the largest module below, make sure to bump this.
// Note that it also includes an extra slot for the sentinel value indicating
// the end of the list.
#define MAX_CLASSES_PER_MODULE 6

// Describes one foreign method in a class.
typedef struct
{
  bool isStatic;
  const char* signature;
  LiodasForeignMethodFn method;
} MethodRegistry;

// Describes one class in a built-in module.
typedef struct
{
  const char* name;

  MethodRegistry methods[MAX_METHODS_PER_CLASS];
} ClassRegistry;

// Describes one built-in module.
typedef struct
{
  // The name of the module.
  const char* name;

  // Pointer to the string containing the source code of the module. We use a
  // pointer here because the string variable itself is not a constant
  // expression so can't be used in the initializer below.
  const char **source;

  ClassRegistry classes[MAX_CLASSES_PER_MODULE];
} ModuleRegistry;

// To locate foreign classes and modules, we build a big directory for them in
// static data. The nested collection initializer syntax gets pretty noisy, so
// define a couple of macros to make it easier.
#define SENTINEL_METHOD { false, NULL, NULL }
#define SENTINEL_CLASS { NULL, { SENTINEL_METHOD } }
#define SENTINEL_MODULE {NULL, NULL, { SENTINEL_CLASS } }

#define MODULE(name) { #name, &name##ModuleSource, {
#define END_MODULE SENTINEL_CLASS } },

#define CLASS(name) { #name, {
#define END_CLASS SENTINEL_METHOD } },

#define METHOD(signature, fn) { false, signature, fn },
#define STATIC_METHOD(signature, fn) { true, signature, fn },
#define ALLOCATE(fn) { true, "<allocate>", (LiodasForeignMethodFn)fn },
#define FINALIZE(fn) { true, "<finalize>", (LiodasForeignMethodFn)fn },

// The array of built-in modules.
static ModuleRegistry modules[] =
{
  MODULE(io)
    CLASS(Directory)
      STATIC_METHOD("create_(_,_)", directoryCreate)
      STATIC_METHOD("delete_(_,_)", directoryDelete)
      STATIC_METHOD("list_(_,_)", directoryList)
    END_CLASS
    CLASS(File)
      ALLOCATE(fileAllocate)
      FINALIZE(fileFinalize)
      STATIC_METHOD("delete_(_,_)", fileDelete)
      STATIC_METHOD("open_(_,_,_)", fileOpen)
      STATIC_METHOD("realPath_(_,_)", fileRealPath)
      STATIC_METHOD("sizePath_(_,_)", fileSizePath)
      METHOD("close_(_)", fileClose)
      METHOD("descriptor", fileDescriptor)
      METHOD("readBytes_(_,_,_)", fileReadBytes)
      METHOD("size_(_)", fileSize)
      METHOD("stat_(_)", fileStat)
      METHOD("writeBytes_(_,_,_)", fileWriteBytes)
    END_CLASS
    CLASS(Stat)
      STATIC_METHOD("path_(_,_)", statPath)
      METHOD("blockCount", statBlockCount)
      METHOD("blockSize", statBlockSize)
      METHOD("device", statDevice)
      METHOD("group", statGroup)
      METHOD("inode", statInode)
      METHOD("linkCount", statLinkCount)
      METHOD("mode", statMode)
      METHOD("size", statSize)
      METHOD("specialDevice", statSpecialDevice)
      METHOD("user", statUser)
      METHOD("isDirectory", statIsDirectory)
      METHOD("isFile", statIsFile)
    END_CLASS
    CLASS(Stdin)
      STATIC_METHOD("isRaw", stdinIsRaw)
      STATIC_METHOD("isRaw=(_)", stdinIsRawSet)
      STATIC_METHOD("isTerminal", stdinIsTerminal)
      STATIC_METHOD("readStart_()", stdinReadStart)
      STATIC_METHOD("readStop_()", stdinReadStop)
    END_CLASS
    CLASS(Stdout)
      STATIC_METHOD("flush()", stdoutFlush)
    END_CLASS
  END_MODULE
  MODULE(json)
    CLASS(Json)
      STATIC_METHOD("parse(_)", jsonParse)
      STATIC_METHOD("stringify(_)", jsonStringify)
    END_CLASS
  END_MODULE
  MODULE(os)
    CLASS(Platform)
      STATIC_METHOD("homePath", platformHomePath)
      STATIC_METHOD("isPosix", platformIsPosix)
      STATIC_METHOD("name", platformName)
    END_CLASS
    CLASS(Process)
      STATIC_METHOD("allArguments", processAllArguments)
      STATIC_METHOD("cwd", processCwd)
      STATIC_METHOD("pid", processPid)
      STATIC_METHOD("ppid", processPpid)
      STATIC_METHOD("version", processVersion)
    END_CLASS
  END_MODULE
  MODULE(repl)
  END_MODULE
  MODULE(scheduler)
    CLASS(Scheduler)
      STATIC_METHOD("captureMethods_()", schedulerCaptureMethods)
    END_CLASS
  END_MODULE
  MODULE(timer)
    CLASS(Timer)
      STATIC_METHOD("startTimer_(_,_)", timerStartTimer)
    END_CLASS
  END_MODULE
  MODULE(worker)
    CLASS(Worker)
      ALLOCATE(workerAllocate)
      FINALIZE(workerFinalize)
      STATIC_METHOD("spawn_(_)", workerSpawn)
      STATIC_METHOD("spawnFile_(_)", workerSpawnFile)
      METHOD("send_(_)", workerSend)
      METHOD("recv_()", workerRecv)
      STATIC_METHOD("sendMessage_(_)", workerSendMessage)
      STATIC_METHOD("recvMessage_()", workerRecvMessage)
    END_CLASS
  END_MODULE

  SENTINEL_MODULE
};

#undef SENTINEL_METHOD
#undef SENTINEL_CLASS
#undef SENTINEL_MODULE
#undef MODULE
#undef END_MODULE
#undef CLASS
#undef END_CLASS
#undef METHOD
#undef STATIC_METHOD
#undef FINALIZER

// Looks for a built-in module with [name].
//
// Returns the BuildInModule for it or NULL if not found.
static ModuleRegistry* findModule(const char* name)
{
  for (int i = 0; modules[i].name != NULL; i++)
  {
    if (strcmp(name, modules[i].name) == 0) return &modules[i];
  }

  return NULL;
}

// Looks for a class with [name] in [module].
static ClassRegistry* findClass(ModuleRegistry* module, const char* name)
{
  for (int i = 0; module->classes[i].name != NULL; i++)
  {
    if (strcmp(name, module->classes[i].name) == 0) return &module->classes[i];
  }

  return NULL;
}

// Looks for a method with [signature] in [clas].
static LiodasForeignMethodFn findMethod(ClassRegistry* clas,
                                      bool isStatic, const char* signature)
{
  for (int i = 0; clas->methods[i].signature != NULL; i++)
  {
    MethodRegistry* method = &clas->methods[i];
    if (isStatic == method->isStatic &&
        strcmp(signature, method->signature) == 0)
    {
      return method->method;
    }
  }

  return NULL;
}

void loadModuleComplete(LiodasVM* vm, const char* name, struct LiodasLoadModuleResult result)
{
  if (result.source == NULL) return;

  free((void*)result.source);
}

LiodasLoadModuleResult loadBuiltInModule(const char* name)
{
  LiodasLoadModuleResult result = {0};
  ModuleRegistry* module = findModule(name);
  if (module == NULL) return result;

  size_t length = strlen(*module->source);
  char* copy = (char*)malloc(length + 1);
  memcpy(copy, *module->source, length + 1);
   
  result.onComplete = loadModuleComplete;
  result.source = copy;
  return result;
}

LiodasForeignMethodFn bindBuiltInForeignMethod(
    LiodasVM* vm, const char* moduleName, const char* className, bool isStatic,
    const char* signature)
{
  // TODO: Assert instead of return NULL?
  ModuleRegistry* module = findModule(moduleName);
  if (module == NULL) return NULL;

  ClassRegistry* clas = findClass(module, className);
  if (clas == NULL) return NULL;

  return findMethod(clas, isStatic, signature);
}

LiodasForeignClassMethods bindBuiltInForeignClass(
    LiodasVM* vm, const char* moduleName, const char* className)
{
  LiodasForeignClassMethods methods = { NULL, NULL };

  ModuleRegistry* module = findModule(moduleName);
  if (module == NULL) return methods;

  ClassRegistry* clas = findClass(module, className);
  if (clas == NULL) return methods;

  methods.allocate = findMethod(clas, true, "<allocate>");
  methods.finalize = (LiodasFinalizerFn)findMethod(clas, true, "<finalize>");

  return methods;
}
