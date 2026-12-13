// Example Liodas plugin: a native Vec3 class for the "engine" module.
//
// This file is compiled into engine.dll (or engine.so) and placed next to
// engine.liodas inside liodas_modules/engine/. The Liodas CLI loads it on demand
// when a foreign method of module "engine" cannot be found.
//
// Export naming convention (see cli/plugin.c):
//   liodasfc_<module>_<class>          -> foreign class allocator
//   liodasffd_<module>_<class>          -> foreign class finalizer
//   liodasf_<module>_<class>_<i|s>_<signature>
//                                     -> foreign method ('i' instance,
//                                        's' static); every non-alphanumeric
//                                        character in the signature becomes '_'

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "liodas.h"

// Every plugin entry point must be exported from the shared library.
#ifdef _WIN32
  #define PLUGIN_EXPORT __declspec(dllexport)
#else
  #define PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

typedef struct
{
  double x;
  double y;
  double z;
} Vec3;

static Vec3* vec3(LiodasVM* vm, int slot)
{
  return (Vec3*)liodasGetSlotForeign(vm, slot);
}

// <allocate>: creates the raw foreign object. Arguments are not available
// here; initialization happens in new_.
PLUGIN_EXPORT void liodasfc_engine_Vec3(LiodasVM* vm)
{
  Vec3* v = (Vec3*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(Vec3));
  v->x = v->y = v->z = 0.0;
}

// <finalize>: the foreign data itself is GC-managed, so there is nothing to
// release here. A real plugin would close handles, free native resources,
// etc.
PLUGIN_EXPORT void liodasffd_engine_Vec3(void* data)
{
  (void)data;
}

// static new_(x, y, z)
PLUGIN_EXPORT void liodasf_engine_Vec3_s_new________(LiodasVM* vm)
{
  Vec3* v = (Vec3*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(Vec3));
  v->x = liodasGetSlotDouble(vm, 1);
  v->y = liodasGetSlotDouble(vm, 2);
  v->z = liodasGetSlotDouble(vm, 3);
}

// foreign x / x=(_)
PLUGIN_EXPORT void liodasf_engine_Vec3_i_x(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, vec3(vm, 0)->x);
}

PLUGIN_EXPORT void liodasf_engine_Vec3_i_x____(LiodasVM* vm)
{
  vec3(vm, 0)->x = liodasGetSlotDouble(vm, 1);
}

PLUGIN_EXPORT void liodasf_engine_Vec3_i_y(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, vec3(vm, 0)->y);
}

PLUGIN_EXPORT void liodasf_engine_Vec3_i_y____(LiodasVM* vm)
{
  vec3(vm, 0)->y = liodasGetSlotDouble(vm, 1);
}

PLUGIN_EXPORT void liodasf_engine_Vec3_i_z(LiodasVM* vm)
{
  liodasSetSlotDouble(vm, 0, vec3(vm, 0)->z);
}

PLUGIN_EXPORT void liodasf_engine_Vec3_i_z____(LiodasVM* vm)
{
  vec3(vm, 0)->z = liodasGetSlotDouble(vm, 1);
}

// foreign dot(other)
PLUGIN_EXPORT void liodasf_engine_Vec3_i_dot___(LiodasVM* vm)
{
  Vec3* a = vec3(vm, 0);
  Vec3* b = vec3(vm, 1);
  liodasSetSlotDouble(vm, 0, a->x * b->x + a->y * b->y + a->z * b->z);
}

// foreign length()
PLUGIN_EXPORT void liodasf_engine_Vec3_i_length__(LiodasVM* vm)
{
  Vec3* a = vec3(vm, 0);
  liodasSetSlotDouble(vm, 0, sqrt(a->x * a->x + a->y * a->y + a->z * a->z));
}

// foreign toString()
PLUGIN_EXPORT void liodasf_engine_Vec3_i_toString(LiodasVM* vm)
{
  Vec3* a = vec3(vm, 0);
  char buf[128];
  snprintf(buf, sizeof(buf), "Vec3(%.2f, %.2f, %.2f)", a->x, a->y, a->z);
  liodasSetSlotString(vm, 0, buf);
}

// static distance_(a, b)
PLUGIN_EXPORT void liodasf_engine_Vec3_s_distance______(LiodasVM* vm)
{
  Vec3* a = vec3(vm, 1);
  Vec3* b = vec3(vm, 2);
  double dx = a->x - b->x;
  double dy = a->y - b->y;
  double dz = a->z - b->z;
  liodasSetSlotDouble(vm, 0, sqrt(dx * dx + dy * dy + dz * dz));
}
