#include "os.h"
#include "uv.h"
#include "liodas.h"

#if __APPLE__
  #include "TargetConditionals.h"
#endif

int numArgs;
const char** args;

void osSetArguments(int argc, const char* argv[])
{
  numArgs = argc;
  args = argv;
}

void platformHomePath(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);

  char _buffer[LIODAS_PATH_MAX];
  char* buffer = _buffer;
  size_t length = sizeof(_buffer);
  int result = uv_os_homedir(buffer, &length);

  if (result == UV_ENOBUFS)
  {
    buffer = (char*)malloc(length);
    result = uv_os_homedir(buffer, &length);
  }

  if (result != 0)
  {
    liodasSetSlotString(vm, 0, "Cannot get the current user's home directory.");
    liodasAbortFiber(vm, 0);
    return;
  }

  liodasSetSlotString(vm, 0, buffer);

  if (buffer != _buffer) free(buffer);
}

void platformName(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  
  #ifdef _WIN32
    liodasSetSlotString(vm, 0, "Windows");
  #elif __APPLE__
    #if TARGET_IPHONE_SIMULATOR || TARGET_OS_IPHONE
      liodasSetSlotString(vm, 0, "iOS");
    #elif TARGET_OS_MAC
      liodasSetSlotString(vm, 0, "OS X");
    #else
      liodasSetSlotString(vm, 0, "Unknown");
    #endif
  #elif __linux__
    liodasSetSlotString(vm, 0, "Linux");
  #elif __unix__
    liodasSetSlotString(vm, 0, "Unix");
  #elif defined(_POSIX_VERSION)
    liodasSetSlotString(vm, 0, "POSIX");
  #else
    liodasSetSlotString(vm, 0, "Unknown");
  #endif
}

void platformIsPosix(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  
  #ifdef _WIN32
    liodasSetSlotBool(vm, 0, false);
  #elif __APPLE__
    liodasSetSlotBool(vm, 0, true);
  #elif __linux__
    liodasSetSlotBool(vm, 0, true);
  #elif __unix__
    liodasSetSlotBool(vm, 0, true);
  #elif defined(_POSIX_VERSION)
    liodasSetSlotBool(vm, 0, true);
  #else
    liodasSetSlotString(vm, 0, false);
  #endif
}

void processAllArguments(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 2);
  liodasSetSlotNewList(vm, 0);

  for (int i = 0; i < numArgs; i++)
  {
    liodasSetSlotString(vm, 1, args[i]);
    liodasInsertInList(vm, 0, -1, 1);
  }
}

void processCwd(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);

  char buffer[LIODAS_PATH_MAX * 4];
  size_t length = sizeof(buffer);
  if (uv_cwd(buffer, &length) != 0)
  {
    liodasSetSlotString(vm, 0, "Cannot get current working directory.");
    liodasAbortFiber(vm, 0);
    return;
  }

  liodasSetSlotString(vm, 0, buffer);
}

void processPid(LiodasVM* vm) {
  liodasEnsureSlots(vm, 1);
  liodasSetSlotDouble(vm, 0, uv_os_getpid());
}

void processPpid(LiodasVM* vm) {
  liodasEnsureSlots(vm, 1);
  liodasSetSlotDouble(vm, 0, uv_os_getppid());
}

void processVersion(LiodasVM* vm) {
  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 0, LIODAS_VERSION_STRING);
}
