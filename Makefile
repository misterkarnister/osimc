CC = gcc
CFLAGS = -Wall -Wextra -std=c11 -O2
SRC = src/lexer.c src/parser.c src/symtab.c src/codegen.c src/main.c
HDR = src/lexer.h src/ast.h src/parser.h src/symtab.h src/codegen.h

.PHONY: all test clean

all: osimc

osimc: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -o $@ $(SRC)

test: osimc
	sh tests/run.sh

clean:
	rm -f osimc tests/*.asm tests/*.o tests/*.actual tests/hello tests/functions tests/memory tests/control_flow tests/structs_and_ro tests/heap_memory tests/modules tests/operators tests/include_guard tests/builtin_overload tests/asm_operands tests/negative/*.asm tests/negative/ro_reassign tests/negative/ro_compound tests/negative/ro_indirect tests/negative/free_zone1 tests/negative/it_assign tests/negative/it_field_assign tests/negative/duplicate_symbol tests/negative/duplicate_builtin_symbol tests/negative/asm_at_local tests/negative/asm_unknown_var
