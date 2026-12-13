#include <string.h>

#include "handle.h"

static LiodasHandle* handle;

static void setValue(LiodasVM* vm)
{
  handle = liodasGetSlotHandle(vm, 1);
}

static void getValue(LiodasVM* vm)
{
  liodasSetSlotHandle(vm, 0, handle);
  liodasReleaseHandle(vm, handle);
}

LiodasForeignMethodFn handleBindMethod(const char* signature)
{
  if (strcmp(signature, "static Handle.value=(_)") == 0) return setValue;
  if (strcmp(signature, "static Handle.value") == 0) return getValue;

  return NULL;
}
