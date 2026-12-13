#ifndef OSIM_CODEGEN_H
#define OSIM_CODEGEN_H

#include "symtab.h"

int codegen_program(Symtab *s, Block *top, const char *asm_path);

#endif
