#include <string.h>

#include "get_variable.h"

static void beforeDefined(LiodasVM* vm)
{
  liodasGetVariable(vm, "./test/api/get_variable", "A", 0);
}

static void afterDefined(LiodasVM* vm)
{
  liodasGetVariable(vm, "./test/api/get_variable", "A", 0);
}

static void afterAssigned(LiodasVM* vm)
{
  liodasGetVariable(vm, "./test/api/get_variable", "A", 0);
}

static void otherSlot(LiodasVM* vm)
{
  liodasEnsureSlots(vm, 3);
  liodasGetVariable(vm, "./test/api/get_variable", "B", 2);

  // Move it into return position.
  const char* string = liodasGetSlotString(vm, 2);
  liodasSetSlotString(vm, 0, string);
}

static void otherModule(LiodasVM* vm)
{
  liodasGetVariable(vm, "./test/api/get_variable_module", "Variable", 0);
}

static void hasVariable(LiodasVM* vm)
{
  const char* module = liodasGetSlotString(vm, 1);
  const char* variable = liodasGetSlotString(vm, 2);

  bool result = liodasHasVariable(vm, module, variable);
  liodasEnsureSlots(vm, 1);
  liodasSetSlotBool(vm, 0, result);
}

static void hasModule(LiodasVM* vm)
{
  const char* module = liodasGetSlotString(vm, 1);

  bool result = liodasHasModule(vm, module);
  liodasEnsureSlots(vm, 1);
  liodasSetSlotBool(vm, 0, result);
}

LiodasForeignMethodFn getVariableBindMethod(const char* signature)
{
  if (strcmp(signature, "static GetVariable.beforeDefined()") == 0) return beforeDefined;
  if (strcmp(signature, "static GetVariable.afterDefined()") == 0) return afterDefined;
  if (strcmp(signature, "static GetVariable.afterAssigned()") == 0) return afterAssigned;
  if (strcmp(signature, "static GetVariable.otherSlot()") == 0) return otherSlot;
  if (strcmp(signature, "static GetVariable.otherModule()") == 0) return otherModule;
  
  if (strcmp(signature, "static Has.variable(_,_)") == 0) return hasVariable;
  if (strcmp(signature, "static Has.module(_)") == 0) return hasModule;

  return NULL;
}
