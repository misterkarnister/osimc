#ifndef OSIM_SYMTAB_H
#define OSIM_SYMTAB_H

#include "ast.h"

typedef struct EnumConst {
    char *name;
    long long value;
    int is_used;
    struct EnumConst *next;
} EnumConst;

typedef struct StringLit {
    char *data;
    size_t len;
    int id;
    int is_used;
} StringLit;

typedef struct ConstVal {
    int is_float;
    int is_str;
    long long i;
    double d;
    int str_id;
    Type type;
} ConstVal;

typedef struct Symtab {
    Var **globals;
    int nglobals;
    int cap_globals;
    Func **funcs;
    int nfuncs;
    int cap_funcs;
    Group **groups;
    int ngroups;
    int cap_groups;
    Map **maps;
    int nmaps;
    int cap_maps;
    StructDef **structs;
    int nstructs;
    int cap_structs;
    char **enum_types;
    int nenum_types;
    int cap_enum_types;
    EnumConst *enums;
    StringLit *strings;
    int nstrings;
    int cap_strings;
    int global_size;
    int next_group_id;
    int next_func_id;
    Type got_type;
    Func *current_func;
    Expr *it_expr;
    Type it_type;
    int it_active;
} Symtab;

void sym_init(Symtab *s);
void sem_analyze(Symtab *s, Block *top);
Var *sym_find_var(Symtab *s, const char *name);
Group *sym_find_group(Symtab *s, const char *name);
Group *sym_find_group_id(Symtab *s, int id);
Map *sym_find_map(Symtab *s, const char *name);
StructDef *sym_find_struct(Symtab *s, const char *name);
int sym_enum_value(Symtab *s, const char *name, long long *out);
void resolve_type(Symtab *s, Type *t);
int type_is_pointer(Type t);
int type_is_integer(Type t);
int type_is_float(Type t);
int type_assignable(Symtab *s, Type from, Type to);
int type_size(Type t);
const char *type_name(Type t);
int const_eval(Symtab *s, Expr *e, ConstVal *out);
int const_eval_int(Symtab *s, Expr *e, long long *out);

#endif
