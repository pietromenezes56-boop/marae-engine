#ifndef liodas_opt_random_h
#define liodas_opt_random_h

#include "liodas_common.h"
#include "liodas.h"

#if LIODAS_OPT_RANDOM

const char* liodasRandomSource();
LiodasForeignClassMethods liodasRandomBindForeignClass(LiodasVM* vm,
                                                   const char* module,
                                                   const char* className);
LiodasForeignMethodFn liodasRandomBindForeignMethod(LiodasVM* vm,
                                                const char* className,
                                                bool isStatic,
                                                const char* signature);

#endif

#endif
