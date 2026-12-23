#!/bin/sh
# Builds lowering-code.c for the register VM, with and without 8-byte values, and runs it.
# Usage: tests/lowering-code.sh [directory for the binary]
set -e
S=$(cd "$(dirname "$0")/.." && pwd)
O=${1:-$(mktemp -d)}
for v in 0 1; do
    ${CLANG:-clang} -O1 -w -std=gnu11 -D_GNU_SOURCE -DQJS_REGVM=1 -DQJS_NAN_BOXING64=$v -I"$S" \
        "$S/tests/lowering-code.c" "$S/libregexp.c" "$S/libunicode.c" "$S/dtoa.c" -lm -ldl -lpthread -o "$O/lowering-code-$v"
    "$O/lowering-code-$v"
done
