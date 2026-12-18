#ifndef OSIM_AST_H
#define OSIM_AST_H

#include "lexer.h"

typedef enum {
    TY_UNKNOWN,
    TY_VOID,
    TY_BYTE,
    TY_SHORT,
    TY_INT,
    TY_LONG,
    TY_ULTRA,
    TY_FLOAT,
    TY_DOUBLE,
    TY_CHAR,
    TY_BOOL,
    TY_BITS,
    TY_PTR,
    TY_STRING,
    TY_ENUM,
    TY_GROUP,
    TY_MAP,
    TY_TUPLE,
    TY_STRUCT
} TypeKind;

typedef struct StructDef StructDef;

typedef struct Type {
    TypeKind kind;
    int is_unsigned;
    int is_zone2;
    int array_len;
    int size;
    char *name;
    struct Type **elems;
    int nelem;
    StructDef *sdef;
} Type;

typedef struct Expr Expr;
typedef struct Stmt Stmt;
typedef struct Func Func;
typedef struct Var Var;
typedef struct Group Group;
typedef struct Map Map;
typedef struct Symtab Symtab;

enum {
    FE_GROUP = 0,
    FE_ARRAY = 1,
    FE_STRING = 2,
    FE_RANGE = 3
};

typedef struct Block {
    Stmt **stmts;
    int n;
    int cap;
} Block;

typedef enum {
    ASM_PIECE_STR,
    ASM_PIECE_VAR,
    ASM_PIECE_ADDR
} AsmPieceKind;

typedef struct AsmPiece {
    AsmPieceKind kind;
    char *text;
    char *name;
    int line;
} AsmPiece;

typedef struct AsmLine {
    AsmPiece *pieces;
    int npieces;
} AsmLine;

typedef enum {
    EX_INT,
    EX_FLOAT,
    EX_CHAR,
    EX_STRING,
    EX_BOOL,
    EX_BITS,
    EX_IDENT,
    EX_GOT,
    EX_BINARY,
    EX_UNARY,
    EX_CAST,
    EX_ADDR,
    EX_DEREF,
    EX_INDEX,
    EX_CALL,
    EX_GROUP,
    EX_BLOCK,
    EX_FIELD
} ExprKind;

struct Expr {
    ExprKind kind;
    int line;
    Type type;
    Type aux;
    int op;
    long long ival;
    double fval;
    char *sval;
    size_t slen;
    int str_id;
    Expr *left;
    Expr *right;
    Expr *inner;
    Expr *base;
    Expr *index;
    char *name;
    Expr **args;
    int nargs;
    int nargs_cap;
    Func *resolved;
    Block *items;
    int group_id;
    int single;
    int field_offset;
    StructDef *field_struct;
};

typedef enum {
    ST_EMPTY,
    ST_VARDECL,
    ST_ASSIGN,
    ST_EXPR,
    ST_ENUM,
    ST_MAP,
    ST_GROUP,
    ST_SYMBOL,
    ST_ASM,
    ST_IF,
    ST_SWITCH,
    ST_WHILE,
    ST_FOR,
    ST_FOREACH,
    ST_BREAK,
    ST_CONTINUE,
    ST_RETURN,
    ST_TYPE,
    ST_TYPEBLOCK,
    ST_STRUCT
} StmtKind;

typedef struct EnumEntry {
    char *name;
    Expr *value;
    long long ival;
} EnumEntry;

typedef struct MapEntry {
    Expr *key;
    Expr *value;
} MapEntry;

typedef struct StructField {
    char *name;
    Type type;
    Expr *array_size;
    int array_len;
    int offset;
    int size;
} StructField;

struct StructDef {
    char *name;
    StructField *fields;
    int nfields;
    int size;
    int id;
    int is_used;
    StructDef *next;
};

struct Stmt {
    StmtKind kind;
    int line;
    Type type;
    char *name;
    Expr *array_size;
    Expr *init;
    Expr *expr;
    Expr *target;
    Expr *value;
    Type store_type;
    Var *var;
    EnumEntry *enum_entries;
    int enum_n;
    Type key_type;
    Type value_type;
    MapEntry *map_entries;
    int map_n;
    Block *items;
    int group_id;
    Group *group;
    Func **funcs;
    int func_n;
    AsmLine *asm_lines;
    int asm_n;
    Expr *cond;
    Block *then_block;
    Expr **elif_conds;
    Block **elif_blocks;
    int elif_n;
    Block *else_block;
    Expr **case_vals;
    Block **case_blocks;
    int case_n;
    Stmt *for_init;
    Stmt *for_step;
    Block *body;
    Expr *collection;
    int elem_count;
    int assign_op;
    StructField *fields;
    int field_n;
    StructDef *sdef;
    int foreach_kind;
    Expr *range_ptr;
    Expr *range_count;
    int range_step;
    int is_ro;
};

struct Var {
    char *name;
    Type type;
    int array_len;
    int size;
    int offset;
    int is_global;
    int id;
    int is_used;
    Expr *init;
    int is_ro;
    int initialized;
    int in_rodata;
    int has_const;
    int const_is_str;
    int const_is_float;
    long long const_i;
    double const_d;
    int const_str_id;
    Type const_type;
    Var *next;
};

struct Func {
    char *name;
    Type ret;
    Type *params;
    char **param_names;
    int nparams;
    Block *body;
    char *label;
    char *end_label;
    int frame_size;
    Var **locals;
    int nlocals;
    int locals_cap;
    int id;
    int line;
    char *filename;
    int is_used;
    Func *next;
};

struct Group {
    char *name;
    Block *items;
    int id;
    int is_used;
    Group *next;
};

struct Map {
    char *name;
    Type key_type;
    Type value_type;
    MapEntry *entries;
    int n;
    int id;
    int is_used;
    Map *next;
};

#endif
