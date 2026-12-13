#include <stdio.h>
#include <string.h>

#include "liodas.h"
#include "../test.h"

int callLiodasCallRootRunTests(LiodasVM* vm)
{
  int exitCode = 0;
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm, "./test/api/call_liodas_call_root", "Test", 0);
  LiodasHandle* testClass = liodasGetSlotHandle(vm, 0);

  LiodasHandle* run = liodasMakeCallHandle(vm, "run()");

  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, testClass);
  LiodasInterpretResult result = liodasCall(vm, run);
  if (result == LIODAS_RESULT_RUNTIME_ERROR)
  {
    exitCode = LIODAS_EX_SOFTWARE;
  }
  else
  {
    printf("Missing runtime error.\n");
  }

  liodasReleaseHandle(vm, testClass);
  liodasReleaseHandle(vm, run);
  return exitCode;
}
