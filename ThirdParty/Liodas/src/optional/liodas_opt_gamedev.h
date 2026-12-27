#ifndef liodas_opt_gamedev_h
#define liodas_opt_gamedev_h

#include "liodas_common.h"
#include "liodas.h"

#if LIODAS_OPT_GAMEDEV

const char* liodasGamedevSource();
LiodasForeignClassMethods liodasGamedevBindForeignClass(LiodasVM* vm,
                                                      const char* module,
                                                      const char* className);
LiodasForeignMethodFn liodasGamedevBindForeignMethod(LiodasVM* vm,
                                                     const char* className,
                                                     bool isStatic,
                                                     const char* signature);

#endif

#endif
