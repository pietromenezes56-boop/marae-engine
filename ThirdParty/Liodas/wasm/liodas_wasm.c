// Liodas VM compiled to WebAssembly: exposes liodasWasmInit / liodasWasmRun /
// liodasWasmFree to JavaScript. Output goes through globalThis.liodasWrite and
// globalThis.liodasError callbacks defined by the page.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <emscripten.h>

#include "liodas.h"
#include "liodas_opt_meta.h"
#include "liodas_opt_random.h"

static LiodasVM* wasmVM = NULL;
static int runCounter = 0;

EM_JS(void, jsWrite, (const char* text), {
  if (typeof globalThis.liodasWrite === 'function')
    globalThis.liodasWrite(UTF8ToString(text));
});

EM_JS(void, jsError, (int type, const char* module, int line, const char* msg), {
  if (typeof globalThis.liodasError === 'function')
    globalThis.liodasError(type, UTF8ToString(module), line, UTF8ToString(msg));
});

static void writeFn(LiodasVM* vm, const char* text)
{
  (void)vm;
  jsWrite(text);
}

static void errorFn(LiodasVM* vm, LiodasErrorType type, const char* module,
                    int line, const char* message)
{
  (void)vm;
  jsError((int)type, module, line, message);
}

static LiodasForeignMethodFn bindForeignMethod(LiodasVM* vm, const char* module,
    const char* className, bool isStatic, const char* signature)
{
#if LIODAS_OPT_RANDOM
  if (strcmp(module, "random") == 0)
  {
    return liodasRandomBindForeignMethod(vm, className, isStatic, signature);
  }
#endif
#if LIODAS_OPT_META
  if (strcmp(module, "meta") == 0)
  {
    return liodasMetaBindForeignMethod(vm, className, isStatic, signature);
  }
#endif
  return NULL;
}

static LiodasForeignClassMethods bindForeignClass(LiodasVM* vm,
    const char* module, const char* className)
{
  LiodasForeignClassMethods methods;
  methods.allocate = NULL;
  methods.finalize = NULL;

#if LIODAS_OPT_RANDOM
  if (strcmp(module, "random") == 0)
  {
    return liodasRandomBindForeignClass(vm, module, className);
  }
#endif
  return methods;
}

EMSCRIPTEN_KEEPALIVE
int liodasWasmInit()
{
  if (wasmVM != NULL) return 0;

  LiodasConfiguration config;
  liodasInitConfiguration(&config);
  config.writeFn = writeFn;
  config.errorFn = errorFn;
  config.bindForeignMethodFn = bindForeignMethod;
  config.bindForeignClassFn = bindForeignClass;
  config.initialHeapSize = 1024 * 1024 * 32;

  wasmVM = liodasNewVM(&config);
  return wasmVM != NULL ? 0 : -1;
}

// Interprets [source] as a fresh module ("main<N>") so repeated runs do not
// collide with variables declared by previous runs. Returns the
// LiodasInterpretResult code (0 = success).
EMSCRIPTEN_KEEPALIVE
int liodasWasmRun(const char* source)
{
  if (wasmVM == NULL && liodasWasmInit() != 0) return -1;

  char module[32];
  snprintf(module, sizeof(module), "main%d", runCounter++);

  LiodasInterpretResult result = liodasInterpret(wasmVM, module, source);
  return (int)result;
}

EMSCRIPTEN_KEEPALIVE
void liodasWasmFree()
{
  if (wasmVM != NULL)
  {
    liodasFreeVM(wasmVM);
    wasmVM = NULL;
  }
}
