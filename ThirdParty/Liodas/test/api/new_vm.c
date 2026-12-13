#include <string.h>

#include "new_vm.h"

static void nullConfig(LiodasVM* vm)
{
  LiodasVM* otherVM = liodasNewVM(NULL);

  // We should be able to execute code.
  LiodasInterpretResult result = liodasInterpret(otherVM, "main", "1 + 2");
  liodasSetSlotBool(vm, 0, result == LIODAS_RESULT_SUCCESS);

  liodasFreeVM(otherVM);
}

static void multipleInterpretCalls(LiodasVM* vm)
{
  LiodasVM* otherVM = liodasNewVM(NULL);
  LiodasInterpretResult result;

  bool correct = true;

  // Handles should be valid across calls into Liodas code.
  LiodasHandle* absMethod = liodasMakeCallHandle(otherVM, "abs");

  result = liodasInterpret(otherVM, "main", "import \"random\" for Random");
  correct = correct && (result == LIODAS_RESULT_SUCCESS);

  for (int i = 0; i < 5; i++) {
    // Calling `liodasEnsureSlots()` before `liodasInterpret()` should not introduce
    // problems later.
    liodasEnsureSlots(otherVM, 2);

    // Calling a foreign function should succeed.
    result = liodasInterpret(otherVM, "main", "Random.new(12345)");
    correct = correct && (result == LIODAS_RESULT_SUCCESS);

    liodasEnsureSlots(otherVM, 2);
    liodasSetSlotDouble(otherVM, 0, -i);
    result = liodasCall(otherVM, absMethod);
    correct = correct && (result == LIODAS_RESULT_SUCCESS);

    double absValue = liodasGetSlotDouble(otherVM, 0);
    correct = correct && (absValue == (double)i);
  }

  liodasSetSlotBool(vm, 0, correct);

  liodasReleaseHandle(otherVM, absMethod);
  liodasFreeVM(otherVM);
}

LiodasForeignMethodFn newVMBindMethod(const char* signature)
{
  if (strcmp(signature, "static VM.nullConfig()") == 0) return nullConfig;
  if (strcmp(signature, "static VM.multipleInterpretCalls()") == 0) return multipleInterpretCalls;

  return NULL;
}
