This contains the automated validation suite for the VM and built-in libraries.

* `benchmark/` - Performance tests. These aren't strictly pass/fail, but let us
  compare performance both against other languages and against previous builds
  of Liodas itself.

* `core/` - Tests for the built in core library, mainly methods on the core
  classes. If a bug is in `liodas_core.c` or `liodas_value.c`, it will most likely
  break one of these tests.

* `language/` - Tests of the language itself, its grammar and runtime
  semantics. If a bug is in `liodas_compiler.c` or `liodas_vm.c`, it will most
  likely break one of these tests. This includes tests for the syntax for the
  literal forms of the core classes.

* `limit/` - Tests for various hardcoded limits. The language doesn't
  officially *specify* these limits, but the Liodas implementation has them.
  These tests ensure that limit behavior is well-defined and tested.