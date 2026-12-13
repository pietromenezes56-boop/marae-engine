#include <stdlib.h>
#include <string.h>

#include "uv.h"

#include "scheduler.h"
#include "stat.h"
#include "vm.h"
#include "liodas.h"

#include <stdio.h>
#include <fcntl.h>

typedef struct sFileRequestData
{
  LiodasHandle* fiber;
  uv_buf_t buffer;
} FileRequestData;

static const int stdinDescriptor = 0;

// Handle to the Stat class object.
static LiodasHandle* statClass = NULL;

// Handle to the Stdin class object.
static LiodasHandle* stdinClass = NULL;

// Handle to an onData_() method call. Called when libuv provides data on stdin.
static LiodasHandle* stdinOnData = NULL;

// The stream used to read from stdin. Initialized on the first read.
static uv_stream_t* stdinStream = NULL;

// True if stdin has been set to raw mode.
static bool isStdinRaw = false;

// Frees all resources related to stdin.
static void shutdownStdin()
{
  if (stdinStream != NULL)
  {
    uv_tty_reset_mode();
    uv_close((uv_handle_t*)stdinStream, NULL);
    free(stdinStream);
    stdinStream = NULL;
  }
  
  if (stdinClass != NULL)
  {
    liodasReleaseHandle(getVM(), stdinClass);
    stdinClass = NULL;
  }
  
  if (stdinOnData != NULL)
  {
    liodasReleaseHandle(getVM(), stdinOnData);
    stdinOnData = NULL;
  }
}

void ioShutdown()
{
  shutdownStdin();
  
  if (statClass != NULL)
  {
    liodasReleaseHandle(getVM(), statClass);
    statClass = NULL;
  }
}

// If [request] failed with an error, sends the runtime error to the VM and
// frees the request.
//
// Returns true if an error was reported.
static bool handleRequestError(uv_fs_t* request)
{
  if (request->result >= 0) return false;

  FileRequestData* data = (FileRequestData*)request->data;
  LiodasHandle* fiber = (LiodasHandle*)data->fiber;
  
  int error = (int)request->result;
  free(data);
  uv_fs_req_cleanup(request);
  free(request);
  
  schedulerResumeError(fiber, uv_strerror(error));
  return true;
}

// Allocates a new request that resumes [fiber] when it completes.
uv_fs_t* createRequest(LiodasHandle* fiber)
{
  uv_fs_t* request = (uv_fs_t*)malloc(sizeof(uv_fs_t));
  
  FileRequestData* data = (FileRequestData*)malloc(sizeof(FileRequestData));
  data->fiber = fiber;
  
  request->data = data;
  return request;
}

// Releases resources used by [request].
//
// Returns the fiber that should be resumed after [request] completes.
LiodasHandle* freeRequest(uv_fs_t* request)
{
  FileRequestData* data = (FileRequestData*)request->data;
  LiodasHandle* fiber = data->fiber;
  
  free(data);
  uv_fs_req_cleanup(request);
  free(request);
  
  return fiber;
}

static void directoryListCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;

  uv_dirent_t entry;

  LiodasVM* vm = getVM();
  liodasEnsureSlots(vm, 3);
  liodasSetSlotNewList(vm, 2);
  
  while (uv_fs_scandir_next(request, &entry) != UV_EOF)
  {
    liodasSetSlotString(vm, 1, entry.name);
    liodasInsertInList(vm, 2, -1, 1);
  }
  
  schedulerResume(freeRequest(request), true);
  schedulerFinishResume();
}

void directoryList(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  LiodasHandle* fiber = liodasGetSlotHandle(vm, 2);
  uv_fs_t* request = createRequest(fiber);
  
  int error = uv_fs_scandir(getLoop(), request, path, 0, directoryListCallback);
  if (error != 0 ) schedulerResumeError(fiber, uv_strerror(error));
}

void fileDirectoryCallback(uv_fs_t* request) {
  if (handleRequestError(request)) return;

  schedulerResume(freeRequest(request), false);
}

void directoryCreate(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 2));
  uv_fs_mkdir(getLoop(), request, path, 0, fileDirectoryCallback);
}

void directoryDelete(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 2));
  uv_fs_rmdir(getLoop(), request, path, fileDirectoryCallback);
}

void fileAllocate(LiodasVM* vm)
{
  // Store the file descriptor in the foreign data, so that we can get to it
  // in the finalizer.
  int* fd = (int*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(int));
  *fd = (int)liodasGetSlotDouble(vm, 1);
}

void fileFinalize(void* data)
{
  int fd = *(int*)data;
  
  // Already closed.
  if (fd == -1) return;
  
  uv_fs_t request;
  uv_fs_close(getLoop(), &request, fd, NULL);
  uv_fs_req_cleanup(&request);
}

static void fileDeleteCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;
  schedulerResume(freeRequest(request), false);
}

void fileDelete(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  LiodasHandle* fiber = liodasGetSlotHandle(vm, 2);
  uv_fs_t* request = createRequest(fiber);
  
  int error = uv_fs_unlink(getLoop(), request, path, fileDeleteCallback);
  if (error != 0 ) schedulerResumeError(fiber, uv_strerror(error));
}

static void fileOpenCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;
  
  double fd = (double)request->result;
  schedulerResume(freeRequest(request), true);
  liodasSetSlotDouble(getVM(), 2, fd);
  schedulerFinishResume();
}

// The UNIX file flags have specified names but not values. So we define our
// own values in FileFlags and remap them to the host OS's values here.
static int mapFileFlags(int flags)
{
  int result = 0;
  
  // Note: These must be kept in sync with FileFlags in io.liodas.
  if (flags & 0x01) result |= O_RDONLY;
  if (flags & 0x02) result |= O_WRONLY;
  if (flags & 0x04) result |= O_RDWR;
  if (flags & 0x08) result |= O_SYNC;
  if (flags & 0x10) result |= O_CREAT;
  if (flags & 0x20) result |= O_TRUNC;
  if (flags & 0x40) result |= O_EXCL;
  
  return result;
}

void fileOpen(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  int flags = (int)liodasGetSlotDouble(vm, 2);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 3));

  // TODO: Allow controlling access.
  uv_fs_open(getLoop(), request, path, mapFileFlags(flags), S_IRUSR | S_IWUSR,
             fileOpenCallback);
}

// Called by libuv when the stat call for size completes.
static void fileSizeCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;

  double size = (double)request->statbuf.st_size;
  schedulerResume(freeRequest(request), true);
  liodasSetSlotDouble(getVM(), 2, size);
  schedulerFinishResume();
}

void fileSizePath(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 2));
  uv_fs_stat(getLoop(), request, path, fileSizeCallback);
}

static void fileCloseCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;

  schedulerResume(freeRequest(request), false);
}

void fileClose(LiodasVM* vm)
{
  int* foreign = (int*)liodasGetSlotForeign(vm, 0);
  int fd = *foreign;

  // If it's already closed, we're done.
  if (fd == -1)
  {
    liodasSetSlotBool(vm, 0, true);
    return;
  }

  // Mark it closed immediately.
  *foreign = -1;

  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 1));
  uv_fs_close(getLoop(), request, fd, fileCloseCallback);
  liodasSetSlotBool(vm, 0, false);
}

void fileDescriptor(LiodasVM* vm)
{
  int* foreign = (int*)liodasGetSlotForeign(vm, 0);
  int fd = *foreign;
  liodasSetSlotDouble(vm, 0, fd);
}

static void fileReadBytesCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;

  FileRequestData* data = (FileRequestData*)request->data;
  uv_buf_t buffer = data->buffer;
  size_t count = request->result;

  // TODO: Having to copy the bytes here is a drag. It would be good if Liodas's
  // embedding API supported a way to *give* it bytes that were previously
  // allocated using Liodas's own allocator.
  schedulerResume(freeRequest(request), true);
  liodasSetSlotBytes(getVM(), 2, buffer.base, count);
  schedulerFinishResume();

  // TODO: Likewise, freeing this after we resume is lame.
  free(buffer.base);
}

void fileReadBytes(LiodasVM* vm)
{
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 3));

  int fd = *(int*)liodasGetSlotForeign(vm, 0);
  // TODO: Assert fd != -1.

  FileRequestData* data = (FileRequestData*)request->data;
  size_t length = (size_t)liodasGetSlotDouble(vm, 1);
  size_t offset = (size_t)liodasGetSlotDouble(vm, 2);

  data->buffer.len = length;
  data->buffer.base = (char*)malloc(length);

  uv_fs_read(getLoop(), request, fd, &data->buffer, 1, offset,
             fileReadBytesCallback);
}

static void realPathCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;
  
  liodasEnsureSlots(getVM(), 3);
  liodasSetSlotString(getVM(), 2, (char*)request->ptr);
  schedulerResume(freeRequest(request), true);
  schedulerFinishResume();
}

void fileRealPath(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 2));
  uv_fs_realpath(getLoop(), request, path, realPathCallback);
}

// Called by libuv when the stat call completes.
static void statCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;
  
  LiodasVM* vm = getVM();
  liodasEnsureSlots(vm, 3);
  
  // Get a handle to the Stat class. We'll hang on to this so we don't have to
  // look it up by name every time.
  if (statClass == NULL)
  {
    liodasGetVariable(vm, "io", "Stat", 0);
    statClass = liodasGetSlotHandle(vm, 0);
  }
  
  // Create a foreign Stat object to store the stat struct.
  liodasSetSlotHandle(vm, 2, statClass);
  liodasSetSlotNewForeign(vm, 2, 2, sizeof(uv_stat_t));
  
  // Copy the stat data.
  uv_stat_t* data = (uv_stat_t*)liodasGetSlotForeign(vm, 2);
  *data = request->statbuf;
  
  schedulerResume(freeRequest(request), true);
  schedulerFinishResume();
}

void fileStat(LiodasVM* vm)
{
  int fd = *(int*)liodasGetSlotForeign(vm, 0);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 1));
  uv_fs_fstat(getLoop(), request, fd, statCallback);
}

void fileSize(LiodasVM* vm)
{
  int fd = *(int*)liodasGetSlotForeign(vm, 0);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 1));
  uv_fs_fstat(getLoop(), request, fd, fileSizeCallback);
}

static void fileWriteBytesCallback(uv_fs_t* request)
{
  if (handleRequestError(request)) return;
 
  FileRequestData* data = (FileRequestData*)request->data;
  free(data->buffer.base);

  schedulerResume(freeRequest(request), false);
}

void fileWriteBytes(LiodasVM* vm)
{
  int fd = *(int*)liodasGetSlotForeign(vm, 0);
  int length;
  const char* bytes = liodasGetSlotBytes(vm, 1, &length);
  size_t offset = (size_t)liodasGetSlotDouble(vm, 2);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 3));
  
  FileRequestData* data = (FileRequestData*)request->data;

  data->buffer.len = length;
  // TODO: Instead of copying, just create a LiodasHandle for the byte string and
  // hold on to it in the request until the write is done.
  // TODO: Handle allocation failure.
  data->buffer.base = (char*)malloc(length);
  memcpy(data->buffer.base, bytes, length);

  uv_fs_write(getLoop(), request, fd, &data->buffer, 1, offset,
              fileWriteBytesCallback);
}

void statPath(LiodasVM* vm)
{
  const char* path = liodasGetSlotString(vm, 1);
  uv_fs_t* request = createRequest(liodasGetSlotHandle(vm, 2));
  uv_fs_stat(getLoop(), request, path, statCallback);
}

void statBlockCount(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_blocks);
}

void statBlockSize(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_blksize);
}

void statDevice(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_dev);
}

void statGroup(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_gid);
}

void statInode(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_ino);
}

void statLinkCount(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_nlink);
}

void statMode(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_mode);
}

void statSize(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_size);
}

void statSpecialDevice(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_rdev);
}

void statUser(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotDouble(vm, 0, (double)stat->st_uid);
}

void statIsDirectory(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotBool(vm, 0, S_ISDIR(stat->st_mode));
}

void statIsFile(LiodasVM* vm)
{
  uv_stat_t* stat = (uv_stat_t*)liodasGetSlotForeign(vm, 0);
  liodasSetSlotBool(vm, 0, S_ISREG(stat->st_mode));
}

// Sets up the stdin stream if not already initialized.
static void initStdin()
{
  if (stdinStream == NULL)
  {
    if (uv_guess_handle(stdinDescriptor) == UV_TTY)
    {
      // stdin is connected to a terminal.
      uv_tty_t* handle = (uv_tty_t*)malloc(sizeof(uv_tty_t));
      uv_tty_init(getLoop(), handle, stdinDescriptor, true);
      
      stdinStream = (uv_stream_t*)handle;
    }
    else
    {
      // stdin is a pipe or a file.
      uv_pipe_t* handle = (uv_pipe_t*)malloc(sizeof(uv_pipe_t));
      uv_pipe_init(getLoop(), handle, false);
      uv_pipe_open(handle, stdinDescriptor);
      stdinStream = (uv_stream_t*)handle;
    }
  }
}

void stdinIsRaw(LiodasVM* vm)
{
  liodasSetSlotBool(vm, 0, isStdinRaw);
}

void stdinIsRawSet(LiodasVM* vm)
{
  initStdin();
  
  isStdinRaw = liodasGetSlotBool(vm, 1);
  
  if (uv_guess_handle(stdinDescriptor) == UV_TTY)
  {
    uv_tty_t* handle = (uv_tty_t*)stdinStream;
    uv_tty_set_mode(handle, isStdinRaw ? UV_TTY_MODE_RAW : UV_TTY_MODE_NORMAL);
  }
  else
  {
    // Can't set raw mode when not talking to a TTY.
    // TODO: Make this a runtime error?
  }
}

void stdinIsTerminal(LiodasVM* vm)
{
  initStdin();
  liodasSetSlotBool(vm, 0, uv_guess_handle(stdinDescriptor) == UV_TTY);
}

void stdoutFlush(LiodasVM* vm)
{
  fflush(stdout);
  liodasSetSlotNull(vm, 0);
}

static void allocCallback(uv_handle_t* handle, size_t suggestedSize,
                          uv_buf_t* buf)
{
  // TODO: Handle allocation failure.
  buf->base = (char*)malloc(suggestedSize);
  buf->len = suggestedSize;
}

static void stdinReadCallback(uv_stream_t* stream, ssize_t numRead,
                              const uv_buf_t* buffer)
{
  LiodasVM* vm = getVM();
  
  if (stdinClass == NULL)
  {
    liodasEnsureSlots(vm, 1);
    liodasGetVariable(vm, "io", "Stdin", 0);
    stdinClass = liodasGetSlotHandle(vm, 0);
  }
  
  if (stdinOnData == NULL)
  {
    stdinOnData = liodasMakeCallHandle(vm, "onData_(_)");
  }
  
  // If stdin was closed, send null to let io.liodas know.
  if (numRead == UV_EOF)
  {
    liodasEnsureSlots(vm, 2);
    liodasSetSlotHandle(vm, 0, stdinClass);
    liodasSetSlotNull(vm, 1);
    liodasCall(vm, stdinOnData);
    
    shutdownStdin();
    return;
  }

  // TODO: Handle other errors.

  // TODO: Having to copy the bytes here is a drag. It would be good if Liodas's
  // embedding API supported a way to *give* it bytes that were previously
  // allocated using Liodas's own allocator.
  liodasEnsureSlots(vm, 2);
  liodasSetSlotHandle(vm, 0, stdinClass);
  liodasSetSlotBytes(vm, 1, buffer->base, numRead);
  liodasCall(vm, stdinOnData);

  // TODO: Likewise, freeing this after we resume is lame.
  free(buffer->base);
}

void stdinReadStart(LiodasVM* vm)
{
  initStdin();
  uv_read_start(stdinStream, allocCallback, stdinReadCallback);
  // TODO: Check return.
}

void stdinReadStop(LiodasVM* vm)
{
  uv_read_stop(stdinStream);
}
