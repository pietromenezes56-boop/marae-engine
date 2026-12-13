#include "liodas_opt_scene.h"

#if LIODAS_OPT_SCENE

#include <string.h>

#include "liodas_vm.h"
#include "liodas_opt_scene.liodas.inc"

const char* liodasSceneSource()
{
  return sceneModuleSource;
}

// The scene module is written entirely in Liodas — it defines no foreign
// classes, so both binders report "no foreign methods here".
LiodasForeignClassMethods liodasSceneBindForeignClass(LiodasVM* vm,
                                                    const char* module,
                                                    const char* className)
{
  LiodasForeignClassMethods methods;
  methods.allocate = NULL;
  methods.finalize = NULL;
  return methods;
}

LiodasForeignMethodFn liodasSceneBindForeignMethod(LiodasVM* vm,
                                                 const char* className,
                                                 bool isStatic,
                                                 const char* signature)
{
  return NULL;
}

#endif
