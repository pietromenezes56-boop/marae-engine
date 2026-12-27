#include "liodas_opt_gamedev.h"

#if LIODAS_OPT_GAMEDEV

#include "liodas_vm.h"
#include "liodas_opt_gamedev.liodas.inc"

const char* liodasGamedevSource()
{
  return gamedevModuleSource;
}

// The gamedev module is written entirely in Liodas — it defines no foreign
// classes, so both binders report "no foreign methods here".
LiodasForeignClassMethods liodasGamedevBindForeignClass(LiodasVM* vm,
                                                       const char* module,
                                                       const char* className)
{
  LiodasForeignClassMethods methods;
  methods.allocate = NULL;
  methods.finalize = NULL;
  return methods;
}

LiodasForeignMethodFn liodasGamedevBindForeignMethod(LiodasVM* vm,
                                                     const char* className,
                                                     bool isStatic,
                                                     const char* signature)
{
  return NULL;
}

#endif
