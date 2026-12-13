// Convenience header for writing Liodas native plugins in C and C++.
//
// A plugin is a shared library (engine.dll / engine.so / engine.dylib) that
// the Liodas host loads on demand when it cannot find a foreign method. The
// host resolves exports by naming convention; see doc/plugins.md.
//
// In C++, every entry point MUST be wrapped in `extern "C"` or the linker
// name gets mangled and the host cannot find the symbol. LIODAS_PLUGIN_FN
// does that for you.
//
// Example (C++):
//
//   #include "liodas_plugin.h"
//
//   struct Particle { double x, y, vx, vy; };
//
//   LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_step__) {
//     auto* p = liodas::Foreign<Particles>(vm, 0);
//     p->step(lpNum(vm, 1));
//     lpRetNull(vm);
//   }
//
// The raw API (liodasGetSlotDouble, liodasSetSlotDouble, ...) is always
// available; the helpers below are just shorter aliases.

#ifndef LIODAS_PLUGIN_H
#define LIODAS_PLUGIN_H

#include "liodas.h"

#ifdef __cplusplus
  extern "C" {
#endif

// Export macro for plugin entry points.
#ifdef _WIN32
  #define LIODAS_PLUGIN_EXPORT __declspec(dllexport)
#else
  #define LIODAS_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

// Declares a plugin entry point. Expands to a full function definition head;
// follow it with a `{ ... }` body.
//
//   LIODAS_PLUGIN_FN(liodasf_mymod_MyClass_i_doIt__)
//   {
//     ...
//   }
#ifdef __cplusplus
  #define LIODAS_PLUGIN_FN(name) \
    extern "C" LIODAS_PLUGIN_EXPORT void name(LiodasVM* vm)
#else
  #define LIODAS_PLUGIN_FN(name) \
    LIODAS_PLUGIN_EXPORT void name(LiodasVM* vm)
#endif

// --- Argument readers (slot indices include the receiver at slot 0) ---

static inline double lpNum(LiodasVM* vm, int slot)
{
  return liodasGetSlotDouble(vm, slot);
}

static inline bool lpBool(LiodasVM* vm, int slot)
{
  return liodasGetSlotBool(vm, slot);
}

static inline const char* lpString(LiodasVM* vm, int slot)
{
  return liodasGetSlotString(vm, slot);
}

static inline void* lpForeign(LiodasVM* vm, int slot)
{
  return liodasGetSlotForeign(vm, slot);
}

// --- Return value writers (always write to slot 0) ---

static inline void lpRetNum(LiodasVM* vm, double value)
{
  liodasSetSlotDouble(vm, 0, value);
}

static inline void lpRetBool(LiodasVM* vm, bool value)
{
  liodasSetSlotBool(vm, 0, value);
}

static inline void lpRetNull(LiodasVM* vm)
{
  liodasSetSlotNull(vm, 0);
}

static inline void lpRetString(LiodasVM* vm, const char* text)
{
  liodasSetSlotString(vm, 0, text);
}

static inline void lpRetForeign(LiodasVM* vm, int classSlot, void* data,
                                size_t size)
{
  // Only valid inside <allocate>: creates the foreign storage.
  (void)vm; (void)classSlot; (void)data; (void)size;
}

#ifdef __cplusplus
} // extern "C"

// --- C++ conveniences ---

namespace liodas
{
  // Typed foreign pointer access.
  template <typename T>
  inline T* Foreign(LiodasVM* vm, int slot)
  {
    return static_cast<T*>(liodasGetSlotForeign(vm, slot));
  }

  // Allocates foreign storage for a new instance (use in <allocate>).
  template <typename T>
  inline T* NewForeign(LiodasVM* vm, int classSlot = 0)
  {
    return static_cast<T*>(
        liodasSetSlotNewForeign(vm, 0, classSlot, sizeof(T)));
  }

  inline double Num(LiodasVM* vm, int slot) { return lpNum(vm, slot); }
  inline bool  Bool(LiodasVM* vm, int slot) { return lpBool(vm, slot); }
  inline const char* String(LiodasVM* vm, int slot) { return lpString(vm, slot); }

  inline void RetNum(LiodasVM* vm, double v) { lpRetNum(vm, v); }
  inline void RetBool(LiodasVM* vm, bool v) { lpRetBool(vm, v); }
  inline void RetNull(LiodasVM* vm) { lpRetNull(vm); }
  inline void RetString(LiodasVM* vm, const char* s) { lpRetString(vm, s); }
}
#endif // __cplusplus

#endif // LIODAS_PLUGIN_H
