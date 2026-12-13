#include <string.h>
#include <time.h>

#include "benchmark.h"

static void arguments(LiodasVM* vm)
{
  double result = 0;

  result += liodasGetSlotDouble(vm, 1);
  result += liodasGetSlotDouble(vm, 2);
  result += liodasGetSlotDouble(vm, 3);
  result += liodasGetSlotDouble(vm, 4);

  liodasSetSlotDouble(vm, 0, result);
}

const char* testScript =
"class Test {\n"
"  static method(a, b, c, d) { a + b + c + d }\n"
"}\n";

static void call(LiodasVM* vm)
{
  int iterations = (int)liodasGetSlotDouble(vm, 1);

  // Since the VM is not re-entrant, we can't call from within this foreign
  // method. Instead, make a new VM to run the call test in.
  LiodasConfiguration config;
  liodasInitConfiguration(&config);
  LiodasVM* otherVM = liodasNewVM(&config);

  liodasInterpret(otherVM, "main", testScript);

  LiodasHandle* method = liodasMakeCallHandle(otherVM, "method(_,_,_,_)");

  liodasEnsureSlots(otherVM, 1);
  liodasGetVariable(otherVM, "main", "Test", 0);
  LiodasHandle* testClass = liodasGetSlotHandle(otherVM, 0);

  double startTime = (double)clock() / CLOCKS_PER_SEC;

  double result = 0;
  for (int i = 0; i < iterations; i++)
  {
    liodasEnsureSlots(otherVM, 5);
    liodasSetSlotHandle(otherVM, 0, testClass);
    liodasSetSlotDouble(otherVM, 1, 1.0);
    liodasSetSlotDouble(otherVM, 2, 2.0);
    liodasSetSlotDouble(otherVM, 3, 3.0);
    liodasSetSlotDouble(otherVM, 4, 4.0);

    liodasCall(otherVM, method);

    result += liodasGetSlotDouble(otherVM, 0);
  }

  double elapsed = (double)clock() / CLOCKS_PER_SEC - startTime;

  liodasReleaseHandle(otherVM, testClass);
  liodasReleaseHandle(otherVM, method);
  liodasFreeVM(otherVM);

  if (result == (1.0 + 2.0 + 3.0 + 4.0) * iterations)
  {
    liodasSetSlotDouble(vm, 0, elapsed);
  }
  else
  {
    // Got the wrong result.
    liodasSetSlotBool(vm, 0, false);
  }
}

LiodasForeignMethodFn benchmarkBindMethod(const char* signature)
{
  if (strcmp(signature, "static Benchmark.arguments(_,_,_,_)") == 0) return arguments;
  if (strcmp(signature, "static Benchmark.call(_)") == 0) return call;

  return NULL;
}
