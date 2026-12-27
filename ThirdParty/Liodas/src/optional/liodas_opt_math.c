#include "liodas_opt_math.h"

#if LIODAS_OPT_MATH

#include "liodas_vm.h"
#include "liodas_opt_math.liodas.inc"

const char* liodasMathSource()
{
  return mathModuleSource;
}

// The math module is written entirely in Liodas — it defines no foreign
// classes, so both binders report "no foreign methods here".
LiodasForeignClassMethods liodasMathBindForeignClass(LiodasVM* vm,
                                                    const char* module,
                                                    const char* className)
{
  LiodasForeignClassMethods methods;
  methods.allocate = NULL;
  methods.finalize = NULL;
  return methods;
}

LiodasForeignMethodFn liodasMathBindForeignMethod(LiodasVM* vm,
                                                  const char* className,
                                                  bool isStatic,
                                                  const char* signature)
{
  return NULL;
}

#endif
