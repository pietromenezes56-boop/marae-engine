#include <stdio.h>
#include <string.h>

#include "liodas.h"

static void api(LiodasVM *vm) {
  // Grow the slot array. This should trigger the stack to be moved.
  liodasEnsureSlots(vm, 10);
  liodasSetSlotNewList(vm, 0);

  for (int i = 1; i < 10; i++)
  {
    liodasSetSlotDouble(vm, i, i);
    liodasInsertInList(vm, 0, -1, i);
  }
}

LiodasForeignMethodFn callCallsForeignBindMethod(const char* signature)
{
  if (strcmp(signature, "static CallCallsForeign.api()") == 0) return api;

  return NULL;
}

int callCallsForeignRunTests(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm, "./test/api/call_calls_foreign", "CallCallsForeign", 0);
  LiodasHandle* apiClass = liodasGetSlotHandle(vm, 0);
  LiodasHandle *call = liodasMakeCallHandle(vm, "call(_)");

  liodasEnsureSlots(vm, 2);
  liodasSetSlotHandle(vm, 0, apiClass);
  liodasSetSlotString(vm, 1, "parameter");

  printf("slots before %d\n", liodasGetSlotCount(vm));
  liodasCall(vm, call);

  // We should have a single slot count for the return.
  printf("slots after %d\n", liodasGetSlotCount(vm));

  liodasReleaseHandle(vm, call);
  liodasReleaseHandle(vm, apiClass);
  return 0;
}
