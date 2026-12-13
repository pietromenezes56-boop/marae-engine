#!/bin/sh
# Builds liodas.exe (as `liodas`) and the example engine plugin for Linux/macOS.
#
# Usage:
#   ./build_linux.sh            # build everything
#   ./build_linux.sh plugin     # only (re)build the C plugin engine.so
#   ./build_linux.sh plugincpp  # only (re)build the C++ plugin engine_cpp.so
#
# Requires: gcc/clang, POSIX threads. On macOS use clang; -ldl may be absent.
set -e
cd "$(dirname "$0")"

CC=${CC:-cc}
CFLAGS="-O2 -DNDEBUG -D_GNU_SOURCE -Wall -Wno-unused-function"
# libuv and the module glue are I/O bound, not compute bound, so they are
# compiled with -Os to keep the binary small without slowing the interpreter.
CFLAGS_IO="-Os -DNDEBUG -D_GNU_SOURCE -Wall -Wno-unused-function"
INCS="-I src/include -I src/vm -I src/optional -I cli -I module -I deps/libuv/include -I deps/libuv/src"
OUT=bin
OBJ=obj/linux

build_vm() {
  mkdir -p "$OBJ/libuv" "$OBJ/vm" "$OBJ/cli" "$OBJ/module" "$OBJ/plugin"

  echo "== libuv =="
  for f in deps/libuv/src/*.c; do
    "$CC" $CFLAGS_IO $INCS -c "$f" -o "$OBJ/libuv/$(basename "$f" .c).o"
  done
  # Linux subset of src/unix (other platforms' files are not portable).
  for f in async core dl fs getaddrinfo getnameinfo linux-core \
           linux-inotify linux-syscalls loop loop-watcher pipe poll \
           process procfs-exepath pthread-fixes proctitle \
           random-devurandom random-getrandom random-sysctl-linux signal \
           stream sysinfo-loadavg tcp thread tty udp; do
    "$CC" $CFLAGS_IO $INCS -c "deps/libuv/src/unix/$f.c" -o "$OBJ/libuv/unix_$f.o"
  done

  echo "== liodas VM =="
  for f in src/vm/*.c src/optional/*.c; do
    "$CC" $CFLAGS $INCS -c "$f" -o "$OBJ/vm/$(basename "$f" .c).o"
  done

  echo "== cli + modules =="
  for f in cli/main.c cli/vm.c cli/modules.c cli/path.c cli/plugin.c \
           module/io.c module/json.c module/os.c module/scheduler.c module/timer.c \
           module/repl.c module/worker.c; do
    name=$(basename "$f" .c)
    case "$f" in cli/*) dir=cli; flags=$CFLAGS ;; *) dir=module; flags=$CFLAGS_IO ;; esac
    "$CC" $flags $INCS -c "$f" -o "$OBJ/$dir/$name.o"
  done

  echo "== link =="
  mkdir -p "$OUT"
  # -rdynamic exports the liodas* API symbols so plugin .so files can resolve
  # them at dlopen() time.
  "$CC" -o "$OUT/liodas" "$OBJ"/libuv/*.o "$OBJ"/vm/*.o "$OBJ"/cli/*.o "$OBJ"/module/*.o \
    -lpthread -ldl -lrt -lm -Wl,--export-dynamic
}

build_plugin() {
  mkdir -p "$OBJ/plugin" liodas_modules/engine
  echo "== engine plugin =="
  "$CC" $CFLAGS $INCS -fPIC -shared plugin/engine.c -o liodas_modules/engine/engine.so
}

build_plugin_cpp() {
  mkdir -p liodas_modules/engine_cpp
  echo "== engine_cpp plugin (C++) =="
  CXX=${CXX:-c++}
  "$CXX" -O2 -DNDEBUG -fPIC -shared -I src/include \
    plugin/engine_cpp.cpp -o liodas_modules/engine_cpp/engine_cpp.so
}

build_test() {
  mkdir -p "$OBJ/test"
  echo "== liodas_test =="
  for f in test/main.c test/test.c test/cli_stubs.c test/api/*.c; do
    "$CC" $CFLAGS $INCS -I test -DLIODAS_TEST_BUILTIN_MODULES -c "$f" -o "$OBJ/test/$(basename "$f" .c).o"
  done
  "$CC" -o "$OUT/liodas_test" "$OBJ"/libuv/*.o "$OBJ"/vm/*.o "$OBJ"/cli/modules.o "$OBJ"/module/*.o "$OBJ"/test/*.o \
    -lpthread -ldl -lrt -lm
}

case "${1:-all}" in
  all)       build_vm; build_plugin; build_plugin_cpp ;;
  vm)        build_vm ;;
  plugin)    build_plugin ;;
  plugincpp) build_plugin_cpp ;;
  test)      build_vm; build_test ;;
  *)      echo "usage: $0 [all|vm|plugin|plugincpp|test]" >&2; exit 64 ;;
esac

echo "Done. Run: $OUT/liodas demo/plugin.liodas"
