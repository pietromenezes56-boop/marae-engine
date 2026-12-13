#ifndef liodas_opt_meta_h
#define liodas_opt_meta_h

#include "liodas_common.h"
#include "liodas.h"

// This module defines the Meta class and its associated methods.
#if LIODAS_OPT_META

const char* liodasMetaSource();
LiodasForeignMethodFn liodasMetaBindForeignMethod(LiodasVM* vm,
                                              const char* className,
                                              bool isStatic,
                                              const char* signature);

#endif

#endif
