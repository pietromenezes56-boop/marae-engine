//For more details, visit https://liodas.io/embedding/

#include <stdio.h>
#include "liodas.h"

static void writeFn(LiodasVM* vm, const char* text)
{
  printf("%s", text);
}

void errorFn(LiodasVM* vm, LiodasErrorType errorType,
             const char* module, const int line,
             const char* msg)
{
  switch (errorType)
  {
    case LIODAS_ERROR_COMPILE:
    {
      printf("[%s line %d] [Error] %s\n", module, line, msg);
    } break;
    case LIODAS_ERROR_STACK_TRACE:
    {
      printf("[%s line %d] in %s\n", module, line, msg);
    } break;
    case LIODAS_ERROR_RUNTIME:
    {
      printf("[Runtime Error] %s\n", msg);
    } break;
  }
}

int main()
{

  LiodasConfiguration config;
  liodasInitConfiguration(&config);
    config.writeFn = &writeFn;
    config.errorFn = &errorFn;
  LiodasVM* vm = liodasNewVM(&config);

  const char* module = "main";
  const char* script = "System.print(\"I am running in a VM!\")";

  LiodasInterpretResult result = liodasInterpret(vm, module, script);

  switch (result)
  {
    case LIODAS_RESULT_COMPILE_ERROR:
      { printf("Compile Error!\n"); } break;
    case LIODAS_RESULT_RUNTIME_ERROR:
      { printf("Runtime Error!\n"); } break;
    case LIODAS_RESULT_SUCCESS:
      { printf("Success!\n"); } break;
  }

  liodasFreeVM(vm);

}