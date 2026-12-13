#include "../test/test.h"

#include <stdio.h>
#include <string.h>

static LiodasVM* vm = NULL;

//This is a simple program that exposes liodas to the browser
//for https://liodas.io/try and runs scripts.

static LiodasVM* initVM()
{
  LiodasConfiguration config;
  liodasInitConfiguration(&config);

  config.resolveModuleFn = resolveModule;
  config.loadModuleFn = readModule;
  config.writeFn = vm_write;
  config.errorFn = reportError;

  // Might be a more reasonable value, 
  // but since this is simple, keep it simple.
  config.initialHeapSize = 1024 * 1024 * 100;
  return liodasNewVM(&config);
}

//The endpoint we call from the browser
int liodas_compile(const char* input) {
  LiodasVM* vm = initVM();
  LiodasInterpretResult result = liodasInterpret(vm, "compile", input);
  liodasFreeVM(vm);
  return (int)result;
}

//Main not used, but required. We call liodas_compile directly.
int main(int argc, const char* argv[]) {
  return 0;
}

