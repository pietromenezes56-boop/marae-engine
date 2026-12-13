#include <stdio.h>
#include <string.h>

#include "call.h"

int callRunTests(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasGetVariable(vm, "./test/api/call", "Call", 0);
  LiodasHandle* callClass = liodasGetSlotHandle(vm, 0);

  LiodasHandle* noParams = liodasMakeCallHandle(vm, "noParams");
  LiodasHandle* zero = liodasMakeCallHandle(vm, "zero()");
  LiodasHandle* one = liodasMakeCallHandle(vm, "one(_)");
  LiodasHandle* two = liodasMakeCallHandle(vm, "two(_,_)");
  LiodasHandle* unary = liodasMakeCallHandle(vm, "-");
  LiodasHandle* binary = liodasMakeCallHandle(vm, "-(_)");
  LiodasHandle* subscript = liodasMakeCallHandle(vm, "[_,_]");
  LiodasHandle* subscriptSet = liodasMakeCallHandle(vm, "[_,_]=(_)");

  // Different arity.
  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasCall(vm, noParams);

  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasCall(vm, zero);

  liodasEnsureSlots(vm, 2);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasCall(vm, one);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 2.0);
  liodasCall(vm, two);

  // Operators.
  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasCall(vm, unary);

  liodasEnsureSlots(vm, 2);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasCall(vm, binary);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 2.0);
  liodasCall(vm, subscript);

  liodasEnsureSlots(vm, 4);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.0);
  liodasSetSlotDouble(vm, 2, 2.0);
  liodasSetSlotDouble(vm, 3, 3.0);
  liodasCall(vm, subscriptSet);

  // Returning a value.
  LiodasHandle* getValue = liodasMakeCallHandle(vm, "getValue()");
  liodasEnsureSlots(vm, 1);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasCall(vm, getValue);
  printf("slots after call: %d\n", liodasGetSlotCount(vm));
  LiodasHandle* value = liodasGetSlotHandle(vm, 0);

  // Different argument types.
  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotBool(vm, 1, true);
  liodasSetSlotBool(vm, 2, false);
  liodasCall(vm, two);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotDouble(vm, 1, 1.2);
  liodasSetSlotDouble(vm, 2, 3.4);
  liodasCall(vm, two);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotString(vm, 1, "string");
  liodasSetSlotString(vm, 2, "another");
  liodasCall(vm, two);

  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotNull(vm, 1);
  liodasSetSlotHandle(vm, 2, value);
  liodasCall(vm, two);

  // Truncate a string, or allow null bytes.
  liodasEnsureSlots(vm, 3);
  liodasSetSlotHandle(vm, 0, callClass);
  liodasSetSlotBytes(vm, 1, "string", 3);
  liodasSetSlotBytes(vm, 2, "b\0y\0t\0e", 7);
  liodasCall(vm, two);

  // Call ignores with extra temporary slots on stack.
  liodasEnsureSlots(vm, 10);
  liodasSetSlotHandle(vm, 0, callClass);
  for (int i = 1; i < 10; i++)
  {
    liodasSetSlotDouble(vm, i, i * 0.1);
  }
  liodasCall(vm, one);

  liodasReleaseHandle(vm, callClass);
  liodasReleaseHandle(vm, noParams);
  liodasReleaseHandle(vm, zero);
  liodasReleaseHandle(vm, one);
  liodasReleaseHandle(vm, two);
  liodasReleaseHandle(vm, getValue);
  liodasReleaseHandle(vm, value);
  liodasReleaseHandle(vm, unary);
  liodasReleaseHandle(vm, binary);
  liodasReleaseHandle(vm, subscript);
  liodasReleaseHandle(vm, subscriptSet);

  return 0;
}
