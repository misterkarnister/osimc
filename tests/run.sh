#!/bin/sh
set -e
cd "$(dirname "$0")/.."
for name in hello functions memory control_flow structs_and_ro heap_memory modules operators include_guard builtin_overload asm_operands; do
    ./osimc "tests/$name.osim" -o "tests/$name"
    "tests/$name" > "tests/$name.actual"
    if ! diff -u "tests/$name.out" "tests/$name.actual"; then
        echo "FAILED: $name" >&2
        exit 1
    fi
    rm -f "tests/$name.actual"
    echo "ok: $name"
done
for name in ro_reassign ro_compound ro_indirect free_zone1 it_assign it_field_assign duplicate_symbol duplicate_builtin_symbol asm_at_local asm_unknown_var; do
    if ./osimc "tests/negative/$name.osim" -o "tests/negative/$name" >/dev/null 2>&1; then
        echo "FAILED (expected compile error): $name" >&2
        exit 1
    fi
    echo "ok (rejected): $name"
done
