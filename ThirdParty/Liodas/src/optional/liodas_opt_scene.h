#ifndef liodas_opt_scene_h
#define liodas_opt_scene_h

#include "liodas_common.h"
#include "liodas.h"

#if LIODAS_OPT_SCENE

const char* liodasSceneSource();
LiodasForeignClassMethods liodasSceneBindForeignClass(LiodasVM* vm,
                                                    const char* module,
                                                    const char* className);
LiodasForeignMethodFn liodasSceneBindForeignMethod(LiodasVM* vm,
                                                 const char* className,
                                                 bool isStatic,
                                                 const char* signature);

#endif

#endif
