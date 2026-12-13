#include <stdio.h>
#include <string.h>

#include "liodas.h"

static void counterAllocate(LiodasVM* vm)
{
  double* counter = (double*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(double));
  *counter = liodasGetSlotDouble(vm, 1);
}

void resetStackAfterForeignConstructBindClass(
    const char* className, LiodasForeignClassMethods* methods)
{
  if (strcmp(className, "ResetStackForeign") == 0)
  {
    methods->allocate = counterAllocate;
    return;
  }
}

int resetStackAfterForeignConstructRunTests(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm,
      "./test/api/reset_stack_after_foreign_construct", "Test", 0);
  LiodasHandle* testClass = liodasGetSlotHandle(vm, 0);

  LiodasHandle* callConstruct = liodasMakeCallHandle(vm, "callConstruct()");
  LiodasHandle* afterConstruct = liodasMakeCallHandle(vm, "afterConstruct(_,_)");

  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, testClass);
  liodasCall(vm, callConstruct);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, testClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 2.0);
  liodasCall(vm, afterConstruct);

  liodasReleaseHandle(vm, testClass);
  liodasReleaseHandle(vm, callConstruct);
  liodasReleaseHandle(vm, afterConstruct);

  return 0;
}
