# Liodas

**Liodas is a small, fast, class-based concurrent scripting language with native
plugins** — a fork of [Wren](https://github.com/wren-lang/wren) evolved for
games, engines, and embeddable tooling.

```liodas
import "engine_cpp" for Particles   // C++ plugin, loaded on demand

System.print("Hello, Liodas!")

class Vec2 {
  construct new(x, y) { _x = x; _y = y }
  length() { (_x*_x + _y*_y).sqrt }
}

// Fibers: lightweight coroutines, core to the execution model.
var words = Fiber.new {
  ["fast", "small", "scriptable"].each {|w| Fiber.yield(w) }
}
while (!words.isDone) System.print(words.call())
```

## Why Liodas

* **Small.** The VM is a few thousand lines of clean, commented C. You can
  skim the whole interpreter in an afternoon.
* **Fast.** Single-pass compiler to tight bytecode, NaN-tagged values,
  computed-goto dispatch, inline subscript fast paths — competitive with
  Python and Lua on real benchmarks (see below).
* **Concurrent.** Fibers are coroutines; the `Worker` module gives real OS
  threads. The `io`, `os`, `timer`, and `scheduler` modules are built in.
* **Embeddable & extensible.** Tiny C API (`liodas.h`), plus a **native plugin
  system**: drop a `.dll`/`.so`/`.dylib` in `liodas_modules/` and scripts call
  C, C++, Rust, or Zig directly — the "battery" of the hybrid runtime.
* **Modern syntax.** Classes, closures, `=>` lambdas, type annotations,
  `const`, `elif`, `repeat...until`, default parameters, `in`, and Python-style
  aliases — without giving up Wren's small core.

## Syntax tour

```liodas
// Variables: var (mutable), let/const (immutable)
const PI = 3.14159
var score = 0
let name = "hero"

// Type annotations — runtime-checked
var pos: Vec2 = Vec2.new(3, 4)
fn hypot(a: Num, b: Num): Num { (a*a + b*b).sqrt }

// Lambdas
var double = (x) => x * 2
var triple = fn(x) { x * 3 }

// Control flow
if score > 10 {
  System.print("win")
} elif score > 5 {
  System.print("close")
} else {
  System.print("try again")
}

repeat {
  score = score - 1
} until score <= 0        // do-while

for i in 1..10 {          // ranges, `in` membership
  if i in [3, 5, 7] continue
}

while score < 100 {
  score = score + 1
} else {
  System.print("no break happened")
}

// Default parameters (evaluated per call)
fn greet(name, punct = "!") { "hi %(name)%(punct)" }

// Fast string building
var sb = StringBuilder.new()
for i in 0...1000 sb.add(i)
System.print(sb.join(","))

// Membership
if "bc" in "abcd" and 3 in 1..10 { System.print("yes") }
```

See [doc/language.md](doc/language.md) for the full syntax reference and
[doc/plugins.md](doc/plugins.md) for the native plugin system.

## Building

| Platform | Command | Output |
|---|---|---|
| Windows | `build_cli.bat` | `bin\liodas.exe`, `lib\liodas_host.lib` |
| Windows plugin (C) | `build_plugin.bat` | `liodas_modules\engine\engine.dll` |
| Windows plugin (C++) | `build_plugin_cpp.bat` | `liodas_modules\engine_cpp\engine_cpp.dll` |
| Linux / macOS | `./build_linux.sh` | `bin/liodas`, `engine.so`, `engine_cpp.so` |
| WebAssembly | `./build_wasm_wsl.sh` | `web/liodas.js` + playground |

Run a script: `bin\liodas.exe script.liodas` (or `bin/liodas script.liodas`).

## Performance

Benchmarks vs CPython 3.12 (same machine, Release build):

| Benchmark | Liodas | Python |
|---|---|---|
| Numeric loop (10M iters) | **0.46s** | 0.79s |
| fib recursion | **0.21s** | 0.45s |
| Method calls (5M) | **0.13s** | 0.42s |
| Map-heavy workload | 1.01s | 0.99s |
| String build (100k) | 0.15s | 0.10s |
| String compare (3M) | **0.20s** | 0.56s |

The string-concat case that was O(n²) is now O(n) via `List.join` /
`StringBuilder`. For truly hot kernels, drop to a native plugin — that's the
intended hybrid.

VM startup is also fast: after the first boot, the compiled core library is
cached as a snapshot and later VMs skip parsing/compiling it entirely
(~2.7x faster `liodasNewVM`). Disable with `LIODAS_SNAPSHOT=0`, or point
`LIODAS_SNAPSHOT` at an explicit cache file path.

## Native plugins (the "battery")

Scripts declare `foreign` classes; the host loads a matching shared library
and calls C-ABI exports:

```liodas
import "engine_cpp" for Particles
var ps = Particles.new_(10000)
for (i in 0...500) ps.step(0.016)   // physics in C++/std::vector
```

Works from **C, C++, Rust (`cdylib`), Zig** — anything with a C ABI. See
[doc/plugins.md](doc/plugins.md) and `src/include/liodas_plugin.h`.

## Project layout

```
src/vm/        interpreter, compiler, core library (liodas_core.liodas)
src/include/   public C API: liodas.h, liodas_plugin.h
cli/           liodas.exe CLI: modules, plugins, REPL, workers
module/        built-in modules: io, os, scheduler, timer, worker
plugin/        example plugins (engine.c, engine_cpp.cpp)
liodas_modules/  .liodas/.dll/.so plugin modules
test/          904-test suite (util/test.py)
bench/         micro-benchmarks
demo/          plugin + worker demos
doc/           language reference, plugins, site sources
web/           WASM playground
```

## License

BSD-3-Clause, inherited from Wren. See [LICENSE](LICENSE).

Liodas is a fork of [Wren](https://github.com/wren-lang/wren) by Bob Nystrom
and contributors — all credit for the original design and implementation.
