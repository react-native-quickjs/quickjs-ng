#!/bin/bash
# build-refs.sh : the reference interpreters diff.sh compares, as qjs-run targets under $CK (default build-fuzz):
#   stack-rel, reg-rel   Release builds of the stack and register VMs
#   jit-rel              the register VM with its compiler, with the switches that force exits
#   stack-gcs, reg-gcs   the same with the GC stress mode (QJS_GC_STRESS=1, assertions on); diff.sh runs these when they exist
#   stack-dbg, reg-dbg   Debug builds, which also have qjs-pack for the bytecode arm of diff-vm.sh
# JOBS (default 2) sets the build parallelism.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CK=${CK:-$ROOT/build-fuzz}; mkdir -p "$CK"
for v in ${REFS:-stack-rel reg-rel jit-rel stack-gcs reg-gcs stack-dbg reg-dbg}; do
  cf=; op=()
  case $v in reg-*|jit-*) cf="-DQJS_REGVM=1 -DQJS_NAN_BOXING64=1" ;; esac
  case $v in jit-*) cf="$cf -DQJS_AOT=1 -DJS_ENABLE_DEBUGGER=0"; op=(-DQJS_JIT=ON -DQJS_JIT_DEBUG=ON) ;; esac
  case $v in *-gcs) ty=RelWithDebInfo; cf="$cf -DQJS_GC_STRESS=1 -UNDEBUG -O1" ;; *-dbg) ty=Debug ;; *) ty=Release ;; esac
  tg=(qjs-run); case $v in *-dbg) tg=(qjs-run qjs-pack) ;; esac
  cmake -S "$ROOT" -B "$CK/$v" -DCMAKE_C_COMPILER=${CC:-clang} -DCMAKE_BUILD_TYPE=$ty -DQJS_BUILD_TOOLS=ON "${op[@]}" -DCMAKE_C_FLAGS="$cf" > "$CK/$v.configure.log" 2>&1 || { echo "configure $v failed: $CK/$v.configure.log"; exit 1; }
  cmake --build "$CK/$v" --target "${tg[@]}" -j "${JOBS:-2}" > "$CK/$v.build.log" 2>&1 || { echo "build $v failed: $CK/$v.build.log"; exit 1; }
  echo "$v: $CK/$v/qjs-run"
done
