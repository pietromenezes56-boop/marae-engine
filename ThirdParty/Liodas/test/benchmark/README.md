The benchmarks in here attempt to faithfully implement the exact same algorithm in a few different languages. We're using Lua, Python, and Ruby for comparison here because those are all in Liodas's ballpark: dynamically-typed, object-oriented, bytecode-compiled.

A bit about each benchmark:

### binary_trees

This benchmark stresses object creation and garbage collection. It builds a few big, deeply nested binaries and then traverses them.

### fib

This is just a simple naïve Fibonacci number calculator. It was the first benchmark I wrote when Liodas supported little more than function calls and arithmetic. It isn't particularly representative of real-world code, but it does stress function call and arithmetic.

### for

This microbenchmark just tests the performance of for loops. Not too useful, but i used it when implementing `for` in Liodas to make sure it wasn't too far off the mark.

### method_call

This is the most useful benchmark: it tests dynamic dispatch and polymorphism. You'll note that the main iteration loop is unrolled in all of the implementations. This is to ensure that the loop overhead itself doesn't dwarf the method call time.

### map_numeric / map_string

These stress hash table operations: inserting and looking up 4M numeric keys
(Liodas has a dense-integer array part fast path) and 1M string keys built by
interpolation.

### sort_nums

Sorts 500k pseudo-random numbers (Park-Miller generator, identical sequence in
every language). Liodas uses a C mergesort primitive when all elements are
numbers.

### string_join / string_builder

`string_join` builds 100k interpolated strings and joins them (exercises the
`join` fast path for Num/Bool/Null elements). `string_builder` appends 200k
numbers through the `StringBuilder` core class.

### json_codec

Round-trips a nested JSON document through `Json.stringify`/`Json.parse`
2,000 times. Liodas-only on the Lua side (no built-in JSON in the Lua
standard library); Python uses its `json` module.

### fibers / api_call / api_foreign_method / binary_trees_gc / delta_blue / string_equals

Liodas-specific or GC-stress benchmarks; see the source files for details.
