#include <stdlib.h>
#include <string.h>

#include "uv.h"

#include "scheduler.h"
#include "liodas.h"
#include "vm.h"

// A handle to the "Scheduler" class object. Used to call static methods on it.
static LiodasHandle* schedulerClass;

// This method resumes a fiber that is suspended waiting on an asynchronous
// operation. The first resumes it with zero arguments, and the second passes
// one.
static LiodasHandle* resume1;
static LiodasHandle* resume2;
static LiodasHandle* resumeError;

static void resume(LiodasHandle* method)
{
  LiodasInterpretResult result = liodasCall(getVM(), method);
  
  // If a runtime error occurs in response to an async operation and nothing
  // catches the error in the fiber, then exit the CLI.
  if (result == LIODAS_RESULT_RUNTIME_ERROR)
  {
    uv_stop(getLoop());
    setExitCode(70); // EX_SOFTWARE.
  }
}

void schedulerCaptureMethods(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm, "scheduler", "Scheduler", 0);
  schedulerClass = liodasGetSlotHandle(vm, 0);
  
  resume1 = liodasMakeCallHandle(vm, "resume_(_)");
  resume2 = liodasMakeCallHandle(vm, "resume_(_,_)");
  resumeError = liodasMakeCallHandle(vm, "resumeError_(_,_)");
}

void schedulerResume(LiodasHandle* fiber, bool hasArgument)
{
  LiodasVM* vm = getVM();
  liodasEnsureSlots(vm, 2 + (hasArgument ? 1 : 0));
  liodasSetSlotHandle(vm, 0, schedulerClass);
  liodasSetSlotHandle(vm, 1, fiber);
  liodasReleaseHandle(vm, fiber);
  
  // If we don't need to wait for an argument to be stored on the stack, resume
  // it now.
  if (!hasArgument) resume(resume1);
}

void schedulerFinishResume()
{
  resume(resume2);
}

void schedulerResumeError(LiodasHandle* fiber, const char* error)
{
  schedulerResume(fiber, true);
  liodasSetSlotString(getVM(), 2, error);
  resume(resumeError);
}

void schedulerShutdown()
{
  // If the module was never loaded, we don't have anything to release.
  if (schedulerClass == NULL) return;
  
  LiodasVM* vm = getVM();
  liodasReleaseHandle(vm, schedulerClass);
  liodasReleaseHandle(vm, resume1);
  liodasReleaseHandle(vm, resume2);
  liodasReleaseHandle(vm, resumeError);
}
