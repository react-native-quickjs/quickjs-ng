#!/bin/sh
# Builds aot-two-runtimes.c for the register VM with the AOT runtime, and runs it.
# Usage: tests/aot-two-runtimes.sh [directory for the binary]
set -e
S=$(cd "$(dirname "$0")/.." && pwd)
O=${1:-$(mktemp -d)}
${CLANG:-clang} -O1 -w -std=gnu11 -D_GNU_SOURCE -DQJS_REGVM=1 -DQJS_AOT=1 -DJS_ENABLE_DEBUGGER=0 -I"$S" \
    "$S/tests/aot-two-runtimes.c" "$S/libregexp.c" "$S/libunicode.c" "$S/dtoa.c" -lm -ldl -lpthread -o "$O/aot-two-runtimes"
"$O/aot-two-runtimes"
