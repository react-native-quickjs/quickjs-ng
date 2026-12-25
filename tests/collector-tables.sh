#!/bin/sh
# Builds collector-tables.c for the register VM and the stack VM and runs it, also with the scan of the native stack for parked values.
# Usage: tests/collector-tables.sh [directory for the binary]
set -e
S=$(cd "$(dirname "$0")/.." && pwd)
O=${1:-$(mktemp -d)}
for v in "-DQJS_REGVM=1 -DQJS_NAN_BOXING64=1" "-DQJS_REGVM=0"; do
    ${CLANG:-clang} -O1 -w -std=gnu11 -D_GNU_SOURCE $v -I"$S" \
        "$S/tests/collector-tables.c" "$S/quickjs.c" "$S/libregexp.c" "$S/libunicode.c" "$S/dtoa.c" -lm -ldl -lpthread -o "$O/collector-tables"
    "$O/collector-tables"
    QJS_STACKSCAN=1 "$O/collector-tables"
done
