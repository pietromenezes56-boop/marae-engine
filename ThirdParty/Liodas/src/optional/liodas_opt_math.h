#ifndef liodas_opt_math_h
#define liodas_opt_math_h

#include "liodas_common.h"
#include "liodas.h"

#if LIODAS_OPT_MATH

const char* liodasMathSource();
LiodasForeignClassMethods liodasMathBindForeignClass(LiodasVM* vm,
                                                   const char* module,
                                                   const char* className);
LiodasForeignMethodFn liodasMathBindForeignMethod(LiodasVM* vm,
                                                  const char* className,
                                                  bool isStatic,
                                                  const char* signature);

#endif

#endif
