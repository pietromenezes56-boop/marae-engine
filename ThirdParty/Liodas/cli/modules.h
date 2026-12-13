#ifndef modules_h
#define modules_h

// This wires up all of the foreign classes and methods defined by the built-in
// modules bundled with the CLI.

#include "liodas.h"

// Returns the source for built-in module [name].
LiodasLoadModuleResult loadBuiltInModule(const char* module);
void loadModuleComplete(LiodasVM* vm, const char* name, struct LiodasLoadModuleResult result);

// Looks up a foreign method in a built-in module.
//
// Returns `NULL` if [moduleName] is not a built-in module.
LiodasForeignMethodFn bindBuiltInForeignMethod(
    LiodasVM* vm, const char* moduleName, const char* className, bool isStatic,
    const char* signature);

// Binds foreign classes declared in a built-in modules.
LiodasForeignClassMethods bindBuiltInForeignClass(
    LiodasVM* vm, const char* moduleName, const char* className);

#endif
