# Benchmark results

Best-of-10 trials via `python3 util/benchmark.py all`, run in WSL2 on
2026-12-13. Liodas and Lua 5.4.7 built with `gcc -O2`; Python 3.14.

The "% vs Liodas" column is Liodas's score relative to that language
(>100% = Liodas faster).

| Benchmark | Liodas | Lua 5.4.7 | Python 3.14 | vs Lua | vs Python |
|---|---:|---:|---:|---:|---:|
| api_call (C API) | 0.04s | — | — | — | — |
| api_foreign_method (C API) | 0.25s | — | — | — | — |
| binary_trees | 0.14s | 0.14s | 0.10s | ~tie | 75% |
| binary_trees_gc | 0.55s | — | — | — | — |
| delta_blue | 0.08s | — | 0.08s | — | ~tie |
| fib(31) x5 | 0.16s | 0.09s | 0.11s | 57% | 72% |
| fibers | 0.03s | — | — | — | — |
| for (1M iters) | 0.05s | 0.03s | 0.08s | 64% | **162%** |
| method_call | 0.07s | 0.15s | 0.09s | **211%** | **125%** |
| map_numeric (4M ops) | 0.09s | 0.05s | 0.41s | 50% | **445%** |
| map_string (1M ops) | 0.07s | 0.04s | 0.05s | 56% | 73% |
| string_equals | 0.12s | — | 0.13s | — | 107% |
| string_join (100k) | 0.11s | 0.02s | 0.01s | 19% | 8% |
| sort_nums (500k) | 0.08s | 0.17s | 0.15s | **221%** | **197%** |
| json_codec (2k round-trips) | 0.01s | — | 0.01s | — | 80% |
| string_builder (200k) | 0.13s | 0.04s | 0.01s | 33% | 11% |

## Reading the results

**Liodas wins clearly:**
- `method_call` — dynamic dispatch is ~2x faster than Lua, ~1.3x Python
- `sort_nums` — the C mergesort primitive is ~2x faster than both
- `map_numeric` — the dense-integer array part makes it ~4.5x faster than
  Python's dict; Lua's table is still ~2x faster
- `for` — beats Python; Lua's dedicated FORLOOP opcode is still faster

**Lua wins:**
- `fib`, `for`, `map_numeric`, `map_string` — Lua's tighter call frames and
  register-based loops still have an edge in pure interpreter overhead
- `string_join`, `string_builder` — Lua/Python do string building in C
  primitives; Liodas pays interpreter cost per loop iteration plus
  per-element `toString` calls. This is the biggest remaining gap.

**Notes:**
- `binary_trees_gc` stresses GC; Liodas's non-moving mark-sweep handles it
  but Lua/Python generational GCs have an advantage on this workload shape.
- `api_call`/`api_foreign_method`/`fibers`/`json_codec`(lua) have no
  cross-language implementation — they exercise Liodas-specific features.
- Startup time is not measured here (benchmarks time only the script body);
  see README for the snapshot-based boot improvement.

To reproduce:

```sh
# Build liodas_test (includes built-in modules for json/io benchmarks)
./build_linux.sh test

# Put lua and python3 on PATH, then:
python3 util/benchmark.py all -l liodas -l lua -l python
```
