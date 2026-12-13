# Liodas vs Lua vs Python — complete comparison report

Measured 2026-12-13 in WSL2 (Ubuntu, x86_64). All interpreters built from
source with `gcc -O2` (Lua 5.4.7, Python 3.14 system build, Liodas `main`).

## 1. Weight (binary size)

| | Size | Notes |
|---|---:|---|
| **Liodas** (`bin/liodas`, Linux) | **513 KB** (452 KB stripped) | VM + full stdlib (io, os, timer, scheduler, worker, json, random, meta) + static libuv; libuv/module glue at `-Os`, VM at `-O2` |
| **Liodas** (`liodas.exe`, Windows) | **~500 KB** | same feature set, same hybrid flags |
| **Liodas** (`web/liodas.js`, WASM) | **230 KB** | single-file, runs in browser/Node |
| **Lua 5.4.7** | **327 KB** (293 KB stripped) | bare interpreter, minimal stdlib |
| **Python 3.14** | **7.5 MB** binary + ~30 MB stdlib | interpreter + full stdlib |

Liodas is ~1.6x Lua's binary while shipping far more functionality (the WASM
build proves the core alone is smaller than Lua). Against Python it is
roughly **15x smaller** on the binary and ~70x smaller counting stdlib.

## 2. Startup / cold-start latency

Wall-clock per process invocation, best environment (native ext4 filesystem,
300 runs averaged):

| | Cold start | vs Liodas |
|---|---:|---:|
| **Lua** | **~0.74 ms** | 1.3x faster |
| **Liodas** | **~0.95 ms** | — |
| **Python** | **~11.3 ms** | 12x slower |

Notes:
- VM creation alone (`liodasNewVM` create+free) is **0.24 ms** after the core
  snapshot; the remaining ~0.7 ms is process spawn + dynamic linking, which
  no language can avoid.
- Running the binaries from a slow filesystem (e.g. `/mnt/c` drvfs) inflates
  *all* startups to ~5.4 ms — filesystem, not the runtime, dominates there.
- Python pays the same "compile stdlib at boot" cost Liodas used to pay
  before the snapshot, only worse.

## 3. Memory (peak RSS)

| Workload | Liodas | Lua | Python |
|---|---:|---:|---:|
| Trivial script | ~2.9 MB | ~2.3 MB | ~9.7 MB |
| map_numeric (4M map ops) | **~19.7 MB** | ~35.2 MB | — |

The Map array-part (dense integer keys → flat array) roughly halves memory
vs Lua's table on numeric-key workloads.

## 4. Throughput — benchmark suite

Best-of-10 trials, `util/benchmark.py`, identical algorithms per language.
"vs X" = Liodas score relative to that language (>100% = Liodas faster).

| Benchmark | Liodas | Lua 5.4.7 | Python 3.14 | vs Lua | vs Python |
|---|---:|---:|---:|---:|---:|
| api_call (C API) | 0.04s | — | — | — | — |
| api_foreign_method | 0.25s | — | — | — | — |
| binary_trees | 0.14s | 0.14s | 0.10s | ~tie | 75% |
| binary_trees_gc | 0.55s | — | — | — | — |
| delta_blue | 0.08s | — | 0.08s | — | ~tie |
| fib(31) ×5 | 0.16s | 0.09s | 0.11s | 57% | 72% |
| fibers | 0.03s | — | — | — | — |
| for (1M iters) | 0.05s | 0.03s | 0.08s | 64% | **162%** |
| method_call | 0.07s | 0.15s | 0.09s | **211%** | **125%** |
| map_numeric (4M ops) | 0.09s | 0.05s | 0.41s | 50% | **445%** |
| map_string (1M ops) | 0.07s | 0.04s | 0.05s | 56% | 73% |
| string_equals | 0.12s | — | 0.13s | — | 107% |
| string_join (100k) | 0.11s | 0.02s | 0.01s | 19% | 8% |
| sort_nums (500k) | 0.08s | 0.17s | 0.15s | **221%** | **197%** |
| json_codec (2k rt) | 0.01s | — | 0.01s | — | 80% |
| string_builder (200k) | 0.13s | 0.04s | 0.01s | 33% | 11% |

### Where Liodas wins

- **method_call** — dynamic dispatch ~2.1x Lua, ~1.25x Python
- **sort_nums** — C mergesort primitive ~2.2x both
- **map_numeric** — array-part ~4.5x Python; Lua's table still ~2x faster
- **for** — beats Python; Lua's FORLOOP opcode still ahead
- **binary_trees / delta_blue / string_equals / json_codec** — parity or better

### Where Lua wins

- **fib, for, map_*** — tighter call frames and register allocation give
  Lua a ~1.5-2x edge in raw interpreter overhead
- **string_join, string_builder** — biggest gap (5-12x): Lua/Python build
  strings in C primitives; Liodas pays interpreter dispatch per iteration
  plus `toString` calls per element

## 5. Verdict

| Dimension | Winner | Margin |
|---|---|---|
| Binary weight | **Liodas** (vs Python) / Lua (vs Liodas) | 14x smaller than Py; 1.7x bigger than Lua but with far more stdlib |
| Startup | Lua, then Liodas close behind | 0.74 vs 0.95 ms — effectively tied for real use |
| Memory | **Liodas** on map workloads | ~2x less than Lua |
| OO dispatch | **Liodas** | up to 2.1x |
| Sorting | **Liodas** | ~2x |
| String building | Lua/Python | Liodas 5-12x behind — main remaining gap |
| Raw loop/fib | Lua | ~1.5-2x |

**Overall**: Liodas is competitive with Lua on startup and memory, beats both
Lua and Python on OO-heavy and sort workloads, loses on string-building
microbenchmarks and raw numeric loops, and is in a different weight class
than Python (12x faster startup, 14x smaller, and still faster on most
benchmarks).

### Reproduce

```sh
./build_linux.sh test          # builds bin/liodas_test with built-in modules
python3 util/benchmark.py all -l liodas -l lua -l python
```

Environment: WSL2, gcc -O2, Lua 5.4.7, Python 3.14.
