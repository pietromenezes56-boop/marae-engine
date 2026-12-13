#include <stdio.h>
#include <string.h>

#include "error.h"

static void runtimeError(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 1);
  liodasSetSlotString(vm, 0, "Error!");
  liodasAbortFiber(vm, 0);
}

LiodasForeignMethodFn errorBindMethod(const char* signature)
{
  if (strcmp(signature, "static Error.runtimeError") == 0) return runtimeError;

  return NULL;
}
