# Native Plugins

Liodas scripts can call into native code through **plugins**: shared libraries
(`.dll` / `.so` / `.dylib`) that implement the Liodas C API and are loaded on
demand at runtime. This is the same mechanism a C++ game engine uses to
expose its API to scripts, and it works for any language that can produce a
C-ABI shared library (C, C++, Rust `cdylib`, Zig, etc.).

## How it works

1. A Liodas module declares `foreign` classes/methods:

   ```liodas
   // liodas_modules/engine/engine.liodas
   foreign class Vec3 {
     foreign static new_(x, y, z)
     foreign x
     foreign x=(value)
     foreign dot(other)
     foreign length()
     foreign toString
   }
   ```

2. The native implementation lives in `engine.dll`, placed next to
   `engine.liodas` inside `liodas_modules/` (or anywhere on the library search
   path).

3. When the VM cannot find a foreign method, the CLI tries to load
   `<module>.dll` and resolves an exported symbol by convention (see below).
   If found, the function is called directly — no recompilation of `liodas.exe`.

Set `LIODAS_PLUGIN_DEBUG=1` to see which export names are being resolved.

## Export naming convention

| Export | Purpose |
|---|---|
| `liodasfc_<module>_<class>` | Foreign class allocator (`LiodasForeignMethodFn`) |
| `liodasffd_<module>_<class>` | Foreign class finalizer (`LiodasFinalizerFn`) |
| `liodasf_<module>_<class>_<i\|s>_<sig>` | Foreign method; `i` = instance, `s` = static |

`<sig>` is the method signature with every non-alphanumeric character
replaced by `_`:

| Liodas signature | Sanitized |
|---|---|
| `new_(x, y, z)` | `new________` |
| `x` (getter) | `x` |
| `x=(value)` (setter) | `x____` |
| `dot(other)` | `dot___` |
| `length()` | `length__` |
| `toString` | `toString` |

Note: `toString` is looked up as a getter (no parentheses) — declare it as
`foreign toString`, not `foreign toString()`.

## Writing a plugin

Plugins link against the Liodas C API (`src/include/liodas.h`, which has C
linkage so it works from C and C++). Two supported targets:

- **Inside `liodas.exe`**: compile with `lib/liodas_host.lib` (the import
  library generated when the CLI is linked). See `build_plugin.bat`.
- **Inside another host** (e.g. a game engine embedding `liodas.dll`): link
  against `lib/liodas.lib` — `liodas.dll` exports the full `liodas.h` API.

Example (see `plugin/engine.c`):

```c
#include "liodas.h"

typedef struct { double x, y, z; } Vec3;

PLUGIN_EXPORT void liodasfc_engine_Vec3(LiodasVM* vm)
{
  Vec3* v = (Vec3*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(Vec3));
  v->x = v->y = v->z = 0.0;
}

PLUGIN_EXPORT void liodasffd_engine_Vec3(void* data) { (void)data; }

PLUGIN_EXPORT void liodasf_engine_Vec3_s_new________(LiodasVM* vm)
{
  Vec3* v = (Vec3*)liodasSetSlotNewForeign(vm, 0, 0, sizeof(Vec3));
  v->x = liodasGetSlotDouble(vm, 1);
  v->y = liodasGetSlotDouble(vm, 2);
  v->z = liodasGetSlotDouble(vm, 3);
}
```

## C++ plugins

`src/include/liodas_plugin.h` is a convenience header for C and C++ plugin
authors. It provides:

- `LIODAS_PLUGIN_EXPORT` — the platform export macro.
- `LIODAS_PLUGIN_FN(name)` — declares an entry point with correct linkage
  (`extern "C"` is **required** in C++; this macro does it for you).
- Short slot helpers: `lpNum`, `lpBool`, `lpString`, `lpForeign`,
  `lpRetNum`, `lpRetBool`, `lpRetNull`, `lpRetString`.
- C++ helpers in `namespace liodas`: `liodas::Foreign<T>`,
  `liodas::NewForeign<T>`, `liodas::Num/Bool/String`, `liodas::Ret*`.

Example (see `plugin/engine_cpp.cpp` — a `Particles` class backed by
`std::vector`, built by `build_plugin_cpp.bat`, demoed by
`demo/plugin_cpp.liodas`):

```cpp
#include "liodas_plugin.h"
#include <vector>

class Particles {
public:
  explicit Particles(size_t capacity) : _v(capacity) {}
  void step(double dt) { /* ... */ }
  size_t count() const { return _v.size(); }
private:
  std::vector<double> _v;
};

LIODAS_PLUGIN_FN(liodasfc_engine_cpp_Particles)
{
  liodas::NewForeign<Particles>(vm);   // raw storage, ctor runs in new_
}

extern "C" LIODAS_PLUGIN_EXPORT void
liodasffd_engine_cpp_Particles(void* data)
{
  static_cast<Particles*>(data)->~Particles();  // let std::vector free
}

LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_s_new________)
{
  auto* p = liodas::NewForeign<Particles>(vm);
  new (p) Particles((size_t)lpNum(vm, 1));      // placement new
}

LIODAS_PLUGIN_FN(liodasf_engine_cpp_Particles_i_step__)
{
  liodas::Foreign<Particles>(vm, 0)->step(lpNum(vm, 1));
  lpRetNull(vm);
}
```

C++ objects with non-trivial constructors need the allocate/construct and
finalize/destroy split shown above: `<allocate>` only reserves raw memory,
`new_` placement-news the object, and `<finalize>` runs the destructor.

On Linux/macOS, `build_linux.sh plugincpp` builds `engine_cpp.so` with `c++`.

## Building

```bat
build_cli.bat         rem builds bin\liodas.exe + lib\liodas_host.lib
build_plugin.bat      rem builds liodas_modules\engine\engine.dll (C)
build_plugin_cpp.bat  rem builds liodas_modules\engine_cpp\engine_cpp.dll (C++)
```

## Limitations (v1)

- Plugin DLLs are process-wide: all VMs in the process share loaded plugins.
- Foreign data is GC-managed; the finalizer must not `free()` it.
- Method lookup is by exact signature string — overloads are distinct
  exports, which is what you want.
