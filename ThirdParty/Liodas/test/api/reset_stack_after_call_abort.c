#include <stdio.h>
#include <string.h>

#include "liodas.h"

int resetStackAfterCallAbortRunTests(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm, "./test/api/reset_stack_after_call_abort", "Test", 0);
  LiodasHandle* testClass = liodasGetSlotHandle(vm, 0);

  LiodasHandle* abortFiber = liodasMakeCallHandle(vm, "abortFiber()");
  LiodasHandle* afterAbort = liodasMakeCallHandle(vm, "afterAbort(_,_)");

  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, testClass);
  liodasCall(vm, abortFiber);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, testClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 2.0);
  liodasCall(vm, afterAbort);

  liodasReleaseHandle(vm, testClass);
  liodasReleaseHandle(vm, abortFiber);
  liodasReleaseHandle(vm, afterAbort);
  return 0;
}
