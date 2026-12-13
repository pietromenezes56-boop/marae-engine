#include "liodas.h"

LiodasForeignMethodFn foreignClassBindMethod(const char* signature);
void foreignClassBindClass(
    const char* className, LiodasForeignClassMethods* methods);
