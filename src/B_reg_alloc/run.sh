#!/usr/bin/env bash

set -e

if [ $# -ne 1 ]; then
    echo "usage: $0 file.s"
    exit 1
fi

ASM="$1"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
RUNTIME="$SCRIPT_DIR/runtime.c"
OBJ="${ASM%.s}.o"
EXE="${ASM%.s}.out"

nasm -f elf64 "$ASM" -o "$OBJ"
gcc -g -no-pie "$RUNTIME" "$OBJ" -o "$EXE"
"$(realpath "$EXE")"
