#include "symtab.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static void *xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

static void sem_error(int line, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "line %d: error: ", line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

int type_size(Type t) {
    int base = 0;
    switch (t.kind) {
        case TY_VOID: base = 0; break;
        case TY_BYTE:
        case TY_CHAR:
        case TY_BOOL: base = 1; break;
        case TY_SHORT: base = 2; break;
        case TY_INT:
        case TY_FLOAT:
        case TY_ENUM: base = 4; break;
        case TY_LONG:
        case TY_DOUBLE:
        case TY_BITS:
        case TY_PTR:
        case TY_STRING:
        case TY_GROUP:
        case TY_MAP: base = 8; break;
        case TY_ULTRA: base = 16; break;
        case TY_TUPLE: {
            int total = 0;
            for (int i = 0; i < t.nelem; i++) total += type_size(*t.elems[i]);
            base = total;
            break;
        }
        case TY_STRUCT:
            base = t.size > 0 ? t.size : (t.sdef ? t.sdef->size : 0);
            break;
        default: base = 8; break;
    }
    if (t.array_len > 0) return base * t.array_len;
    return base;
}

const char *type_name(Type t) {
    if (t.kind == TY_BYTE) return t.is_unsigned ? "B" : "b";
    if (t.kind == TY_SHORT) return t.is_unsigned ? "S" : "s";
    if (t.kind == TY_INT) return t.is_unsigned ? "I" : "i";
    if (t.kind == TY_LONG) return t.is_unsigned ? "L" : "l";
    if (t.kind == TY_ULTRA) return t.is_unsigned ? "U" : "u";
    if (t.kind == TY_FLOAT) return "f";
    if (t.kind == TY_DOUBLE) return "d";
    if (t.kind == TY_CHAR) return "c";
    if (t.kind == TY_BOOL) return "z";
    if (t.kind == TY_BITS) return "t";
    if (t.kind == TY_PTR) return "p";
    if (t.kind == TY_STRING) return "q";
    if (t.kind == TY_ENUM) return "e";
    if (t.kind == TY_GROUP) return "g";
    if (t.kind == TY_MAP) return "m";
    if (t.kind == TY_TUPLE) return "T";
    if (t.kind == TY_STRUCT) return t.name ? t.name : "R";
    if (t.kind == TY_VOID) return "v";
    return "?";
}

static int is_integer_kind(TypeKind k) {
    return k == TY_BYTE || k == TY_SHORT || k == TY_INT || k == TY_LONG ||
           k == TY_ULTRA || k == TY_CHAR || k == TY_BOOL || k == TY_BITS ||
           k == TY_ENUM;
}

static int is_float_kind(TypeKind k) {
    return k == TY_FLOAT || k == TY_DOUBLE;
}

int type_is_integer(Type t) {
    return is_integer_kind(t.kind);
}

int type_is_float(Type t) {
    return is_float_kind(t.kind);
}

int type_is_pointer(Type t) {
    return t.kind == TY_PTR || t.kind == TY_STRING;
}

void sym_init(Symtab *s) {
    memset(s, 0, sizeof(*s));
    s->got_type.kind = TY_VOID;
    s->it_type.kind = TY_INT;
    s->next_group_id = 1;
    s->next_func_id = 1;
}

static void add_global(Symtab *s, Var *v) {
    if (s->nglobals == s->cap_globals) {
        s->cap_globals = s->cap_globals ? s->cap_globals * 2 : 16;
        s->globals = realloc(s->globals, sizeof(Var *) * (size_t)s->cap_globals);
        if (!s->globals) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->globals[s->nglobals++] = v;
}

static void add_func(Symtab *s, Func *f) {
    if (s->nfuncs == s->cap_funcs) {
        s->cap_funcs = s->cap_funcs ? s->cap_funcs * 2 : 16;
        s->funcs = realloc(s->funcs, sizeof(Func *) * (size_t)s->cap_funcs);
        if (!s->funcs) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->funcs[s->nfuncs++] = f;
}

static void add_group(Symtab *s, Group *g) {
    if (s->ngroups == s->cap_groups) {
        s->cap_groups = s->cap_groups ? s->cap_groups * 2 : 16;
        s->groups = realloc(s->groups, sizeof(Group *) * (size_t)s->cap_groups);
        if (!s->groups) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->groups[s->ngroups++] = g;
}

static void add_map(Symtab *s, Map *m) {
    if (s->nmaps == s->cap_maps) {
        s->cap_maps = s->cap_maps ? s->cap_maps * 2 : 8;
        s->maps = realloc(s->maps, sizeof(Map *) * (size_t)s->cap_maps);
        if (!s->maps) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->maps[s->nmaps++] = m;
}

static void add_struct(Symtab *s, StructDef *sd) {
    if (s->nstructs == s->cap_structs) {
        s->cap_structs = s->cap_structs ? s->cap_structs * 2 : 8;
        s->structs = realloc(s->structs, sizeof(StructDef *) * (size_t)s->cap_structs);
        if (!s->structs) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->structs[s->nstructs++] = sd;
}

static void add_enum_type(Symtab *s, const char *name) {
    if (!name) return;
    if (s->nenum_types == s->cap_enum_types) {
        s->cap_enum_types = s->cap_enum_types ? s->cap_enum_types * 2 : 8;
        s->enum_types = realloc(s->enum_types, sizeof(char *) * (size_t)s->cap_enum_types);
        if (!s->enum_types) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    s->enum_types[s->nenum_types++] = xstrdup(name);
}

static int is_enum_type(Symtab *s, const char *name) {
    for (int i = 0; i < s->nenum_types; i++) {
        if (!strcmp(s->enum_types[i], name)) return 1;
    }
    return 0;
}

static void add_string(Symtab *s, Expr *e) {
    if (e->str_id >= 0) return;
    if (s->nstrings == s->cap_strings) {
        s->cap_strings = s->cap_strings ? s->cap_strings * 2 : 16;
        s->strings = realloc(s->strings, sizeof(StringLit) * (size_t)s->cap_strings);
        if (!s->strings) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    int id = s->nstrings;
    s->strings[id].data = e->sval;
    s->strings[id].len = e->slen;
    s->strings[id].id = id;
    s->nstrings++;
    e->str_id = id;
}

static int type_signature_equal(Type a, Type b) {
    if (a.kind != b.kind || a.is_unsigned != b.is_unsigned ||
        a.is_zone2 != b.is_zone2) return 0;
    if (a.kind == TY_STRUCT) {
        if (a.sdef && b.sdef) return a.sdef == b.sdef;
        return a.name && b.name && !strcmp(a.name, b.name);
    }
    return 1;
}

static int symbol_signature_equal(Func *a, Func *b) {
    if (a->nparams != b->nparams) return 0;
    for (int i = 0; i < a->nparams; i++) {
        if (!type_signature_equal(a->params[i], b->params[i])) return 0;
    }
    return 1;
}

Var *sym_find_var(Symtab *s, const char *name) {
    if (s->current_func) {
        Func *f = s->current_func;
        for (int i = f->nlocals - 1; i >= 0; i--) {
            if (f->locals[i]->name && !strcmp(f->locals[i]->name, name)) return f->locals[i];
        }
    }
    for (int i = s->nglobals - 1; i >= 0; i--) {
        if (!strcmp(s->globals[i]->name, name)) return s->globals[i];
    }
    return NULL;
}

Group *sym_find_group(Symtab *s, const char *name) {
    for (int i = 0; i < s->ngroups; i++) {
        if (s->groups[i]->name && !strcmp(s->groups[i]->name, name)) return s->groups[i];
    }
    return NULL;
}

Group *sym_find_group_id(Symtab *s, int id) {
    for (int i = 0; i < s->ngroups; i++) {
        if (s->groups[i]->id == id) return s->groups[i];
    }
    return NULL;
}

Map *sym_find_map(Symtab *s, const char *name) {
    for (int i = 0; i < s->nmaps; i++) {
        if (!strcmp(s->maps[i]->name, name)) return s->maps[i];
    }
    return NULL;
}

StructDef *sym_find_struct(Symtab *s, const char *name) {
    for (int i = 0; i < s->nstructs; i++) {
        if (s->structs[i]->name && !strcmp(s->structs[i]->name, name)) return s->structs[i];
    }
    return NULL;
}

void resolve_type(Symtab *s, Type *t) {
    if (!t) return;
    if (t->kind == TY_ENUM && t->name) {
        StructDef *sd = sym_find_struct(s, t->name);
        if (sd) {
            t->kind = TY_STRUCT;
            t->sdef = sd;
            t->size = sd->size;
        } else {
            t->size = 4;
        }
        return;
    }
    if (t->kind == TY_STRUCT) {
        if (t->sdef) t->size = t->sdef->size;
        else if (t->name) {
            StructDef *sd = sym_find_struct(s, t->name);
            if (sd) { t->sdef = sd; t->size = sd->size; }
        }
        return;
    }
    if (t->kind == TY_TUPLE) {
        for (int i = 0; i < t->nelem; i++) resolve_type(s, t->elems[i]);
    }
    t->size = type_size(*t);
}

int type_assignable(Symtab *s, Type from, Type to) {
    resolve_type(s, &from);
    resolve_type(s, &to);
    if (from.kind == TY_STRUCT || to.kind == TY_STRUCT) {
        if (from.kind != TY_STRUCT || to.kind != TY_STRUCT) return 0;
        if (from.sdef && to.sdef) return from.sdef == to.sdef;
        return from.name && to.name && !strcmp(from.name, to.name);
    }
    if (type_is_pointer(from) || type_is_pointer(to)) {
        if (!type_is_pointer(from) || !type_is_pointer(to)) return 0;
        return from.kind == to.kind && from.is_zone2 == to.is_zone2;
    }
    if (is_integer_kind(from.kind) && is_integer_kind(to.kind)) return 1;
    if (is_float_kind(from.kind) && is_float_kind(to.kind)) return 1;
    if ((is_integer_kind(from.kind) || is_float_kind(from.kind)) &&
        (is_integer_kind(to.kind) || is_float_kind(to.kind))) return 1;
    if (from.kind == TY_GROUP || to.kind == TY_GROUP) return 0;
    return from.kind == to.kind;
}

int sym_enum_value(Symtab *s, const char *name, long long *out) {
    for (EnumConst *e = s->enums; e; e = e->next) {
        if (!strcmp(e->name, name)) {
            *out = e->value;
            return 1;
        }
    }
    return 0;
}

static Expr *group_item_expr(Group *g, long long idx) {
    if (!g || !g->items || idx < 0 || idx >= g->items->n) return NULL;
    Stmt *st = g->items->stmts[idx];
    if (st->kind == ST_EXPR) return st->expr;
    return NULL;
}

static Expr *expr_group_item(Symtab *s, Expr *e, long long idx) {
    Group *g = NULL;
    if (e->kind == EX_IDENT) g = sym_find_group(s, e->name);
    else if (e->kind == EX_GROUP || e->kind == EX_BLOCK) {
        if (e->group_id >= 0) g = sym_find_group_id(s, e->group_id);
    }
    if (g) return group_item_expr(g, idx);
    if ((e->kind == EX_GROUP || e->kind == EX_BLOCK) && e->items) {
        if (idx < 0 || idx >= e->items->n) return NULL;
        Stmt *st = e->items->stmts[idx];
        if (st->kind == ST_EXPR) return st->expr;
    }
    return NULL;
}

static Expr *map_lookup_expr(Symtab *s, Map *m, Expr *key) {
    ConstVal kc;
    if (!const_eval(s, key, &kc)) return NULL;
    for (int i = 0; i < m->n; i++) {
        ConstVal ec;
        if (!const_eval(s, m->entries[i].key, &ec)) continue;
        if (kc.is_str || ec.is_str) {
            if (kc.is_str && ec.is_str && key->kind == EX_STRING &&
                m->entries[i].key->kind == EX_STRING &&
                !strcmp(key->sval, m->entries[i].key->sval)) {
                return m->entries[i].value;
            }
            continue;
        }
        if (kc.is_float || ec.is_float) {
            double av = kc.is_float ? kc.d : (double)kc.i;
            double bv = ec.is_float ? ec.d : (double)ec.i;
            if (av == bv) return m->entries[i].value;
        } else if (kc.i == ec.i) {
            return m->entries[i].value;
        }
    }
    return NULL;
}

static Expr *lookup_expr(Symtab *s, Expr *e) {
    if (!e || e->kind != EX_INDEX) return NULL;
    long long idx;
    if (!const_eval_int(s, e->index, &idx)) return NULL;
    Expr *base = e->base;
    if (base->kind == EX_IDENT) {
        Map *m = sym_find_map(s, base->name);
        if (m) return map_lookup_expr(s, m, e->index);
        Group *g = sym_find_group(s, base->name);
        if (g) return group_item_expr(g, idx);
        return NULL;
    }
    if (base->kind == EX_INDEX) {
        Expr *inner = lookup_expr(s, base);
        if (!inner) return NULL;
        return expr_group_item(s, inner, idx);
    }
    if (base->kind == EX_GROUP || base->kind == EX_BLOCK) {
        return expr_group_item(s, base, idx);
    }
    return NULL;
}

static Type common_numeric(Type a, Type b) {
    Type r;
    memset(&r, 0, sizeof(r));
    if (is_float_kind(a.kind) || is_float_kind(b.kind)) {
        r.kind = (a.kind == TY_DOUBLE || b.kind == TY_DOUBLE) ? TY_DOUBLE : TY_FLOAT;
        return r;
    }
    int sa = type_size(a);
    int sb = type_size(b);
    r = sa >= sb ? a : b;
    if (a.is_unsigned || b.is_unsigned) r.is_unsigned = 1;
    if (r.kind == TY_BOOL || r.kind == TY_CHAR) r.kind = TY_INT;
    return r;
}

int const_eval(Symtab *s, Expr *e, ConstVal *out) {
    memset(out, 0, sizeof(*out));
    if (!e) return 0;
    switch (e->kind) {
        case EX_INT:
            out->i = e->ival;
            out->type.kind = (e->ival >= -32768 && e->ival <= 32767) ? TY_SHORT : TY_INT;
            return 1;
        case EX_FLOAT:
            out->is_float = 1;
            out->d = e->fval;
            out->type.kind = TY_FLOAT;
            return 1;
        case EX_CHAR:
            out->i = e->ival;
            out->type.kind = TY_CHAR;
            return 1;
        case EX_BOOL:
            out->i = e->ival;
            out->type.kind = TY_BOOL;
            return 1;
        case EX_BITS:
            out->i = e->ival;
            out->type.kind = TY_BITS;
            return 1;
        case EX_STRING:
            out->is_str = 1;
            out->str_id = e->str_id;
            out->type.kind = TY_STRING;
            return 1;
        case EX_IDENT: {
            long long v;
            Var *var = sym_find_var(s, e->name);
            if (var) {
                if (!var->has_const) return 0;
                out->is_str = var->const_is_str;
                out->is_float = var->const_is_float;
                out->i = var->const_i;
                out->d = var->const_d;
                out->str_id = var->const_str_id;
                out->type = var->const_type;
                return 1;
            }
            if (sym_enum_value(s, e->name, &v)) {
                out->i = v;
                out->type.kind = TY_INT;
                return 1;
            }
            return 0;
        }
        case EX_INDEX: {
            Expr *item = lookup_expr(s, e);
            if (!item) return 0;
            return const_eval(s, item, out);
        }
        case EX_GROUP:
        case EX_BLOCK: {
            if (e->items && e->items->n == 1 && e->items->stmts[0]->kind == ST_EXPR) {
                return const_eval(s, e->items->stmts[0]->expr, out);
            }
            return 0;
        }
        case EX_CAST: {
            ConstVal v;
            if (!const_eval(s, e->inner, &v)) return 0;
            Type t = e->type;
            resolve_type(s, &t);
            if (t.kind == TY_VOID || t.kind == TY_STRUCT) return 0;
            if (v.is_str && (t.kind == TY_STRING || t.kind == TY_PTR)) {
                out->is_str = 1;
                out->str_id = v.str_id;
                out->type = t;
                return 1;
            }
            if (is_float_kind(t.kind)) {
                out->is_float = 1;
                out->d = v.is_float ? v.d : (double)v.i;
                out->type = t;
            } else if (is_integer_kind(t.kind) || t.kind == TY_PTR) {
                out->i = v.is_float ? (long long)v.d : v.i;
                out->type = t;
            } else {
                out->type = t;
                out->i = v.i;
            }
            return 1;
        }
        case EX_UNARY: {
            ConstVal v;
            if (!const_eval(s, e->inner, &v)) return 0;
            *out = v;
            if (e->op == TK_MINUS) {
                if (v.is_float) out->d = -v.d;
                else out->i = -v.i;
            } else if (e->op == TK_BANG) {
                out->is_float = 0;
                out->i = (v.is_float ? (v.d == 0.0) : (v.i == 0)) ? 1 : 0;
                out->type.kind = TY_BOOL;
            } else if (e->op == TK_TILDE) {
                out->i = ~v.i;
                out->is_float = 0;
            } else if (e->op == TK_PLUS) {
            } else {
                return 0;
            }
            return 1;
        }
        case EX_BINARY: {
            ConstVal a, b;
            if (!const_eval(s, e->left, &a)) return 0;
            if (!const_eval(s, e->right, &b)) return 0;
            if (a.is_str || b.is_str) return 0;
            Type ct = common_numeric(a.type, b.type);
            int is_float = a.is_float || b.is_float || is_float_kind(ct.kind);
            double da = a.is_float ? a.d : (double)a.i;
            double db = b.is_float ? b.d : (double)b.i;
            long long ia = a.is_float ? (long long)a.d : a.i;
            long long ib = b.is_float ? (long long)b.d : b.i;
            out->is_float = 0;
            switch (e->op) {
                case TK_PLUS: if (is_float) { out->is_float = 1; out->d = da + db; } else out->i = ia + ib; break;
                case TK_MINUS: if (is_float) { out->is_float = 1; out->d = da - db; } else out->i = ia - ib; break;
                case TK_STAR: if (is_float) { out->is_float = 1; out->d = da * db; } else out->i = ia * ib; break;
                case TK_SLASH:
                    if (is_float) { out->is_float = 1; out->d = db == 0.0 ? 0.0 : da / db; }
                    else out->i = ib == 0 ? 0 : ia / ib;
                    break;
                case TK_PERCENT:
                    if (is_float) { out->is_float = 1; out->d = db == 0.0 ? 0.0 : (double)((long long)da % (long long)db); }
                    else out->i = ib == 0 ? 0 : ia % ib;
                    break;
                case TK_AMP: out->i = ia & ib; break;
                case TK_PIPE: out->i = ia | ib; break;
                case TK_CARET: out->i = ia ^ ib; break;
                case TK_SHL: out->i = ia << ib; break;
                case TK_SHR: out->i = ia >> ib; break;
                case TK_EQ: out->i = is_float ? (da == db) : (ia == ib); out->type.kind = TY_BOOL; break;
                case TK_NE: out->i = is_float ? (da != db) : (ia != ib); out->type.kind = TY_BOOL; break;
                case TK_LT: out->i = is_float ? (da < db) : (ia < ib); out->type.kind = TY_BOOL; break;
                case TK_GT: out->i = is_float ? (da > db) : (ia > ib); out->type.kind = TY_BOOL; break;
                case TK_LE: out->i = is_float ? (da <= db) : (ia <= ib); out->type.kind = TY_BOOL; break;
                case TK_GE: out->i = is_float ? (da >= db) : (ia >= ib); out->type.kind = TY_BOOL; break;
                case TK_ANDAND: out->i = (ia != 0 && ib != 0); out->type.kind = TY_BOOL; break;
                case TK_OROR: out->i = (ia != 0 || ib != 0); out->type.kind = TY_BOOL; break;
                default: return 0;
            }
            if (out->type.kind == TY_UNKNOWN) out->type = ct;
            return 1;
        }
        default:
            return 0;
    }
}

int const_eval_int(Symtab *s, Expr *e, long long *out) {
    ConstVal v;
    if (!const_eval(s, e, &v)) return 0;
    if (v.is_str) return 0;
    *out = v.is_float ? (long long)v.d : v.i;
    return 1;
}

static void collect_block(Symtab *s, Block *b);

static Var *new_var(const char *name, Type type, int array_len, int is_global, int id) {
    Var *v = xcalloc(1, sizeof(Var));
    v->name = xstrdup(name);
    v->type = type;
    v->array_len = array_len;
    v->type.array_len = 0;
    v->size = type_size(v->type) * (array_len > 0 ? array_len : 1);
    v->is_global = is_global;
    v->id = id;
    return v;
}

static void apply_var_const(Var *v, ConstVal *cv) {
    Type vt = v->type;
    if (vt.kind == TY_STRUCT || vt.kind == TY_VOID) return;
    if (cv->is_str && vt.kind != TY_STRING && vt.kind != TY_PTR) return;
    v->has_const = 1;
    v->in_rodata = v->is_global;
    v->const_type = vt;
    if (cv->is_str) {
        v->const_is_str = 1;
        v->const_str_id = cv->str_id;
        return;
    }
    if (is_float_kind(vt.kind)) {
        v->const_is_float = 1;
        v->const_d = cv->is_float ? cv->d : (double)cv->i;
        return;
    }
    long long x = cv->is_float ? (long long)cv->d : cv->i;
    int sz = type_size(vt);
    unsigned long long mask = sz == 1 ? 0xffULL : sz == 2 ? 0xffffULL : sz == 4 ? 0xffffffffULL : ~0ULL;
    x = (long long)((unsigned long long)x & mask);
    if (sz < 8 && !vt.is_unsigned && vt.kind != TY_BOOL) {
        unsigned long long sign = 1ULL << (sz * 8 - 1);
        if ((unsigned long long)x & sign) x = (long long)((unsigned long long)x | ~mask);
    }
    v->const_i = x;
}

static void mark_const_var(Symtab *s, Var *v, Expr *init) {
    if (!v || !v->is_ro || !init) return;
    ConstVal cv;
    if (const_eval(s, init, &cv)) apply_var_const(v, &cv);
}

static int builtin_symbol_name(const char *name) {
    return !strcmp(name, "stdout") || !strcmp(name, "sizeof") ||
           !strcmp(name, "alloc$") || !strcmp(name, "free$");
}

static void symbol_name_collision(Symtab *s, const char *name, int line) {
    if (sym_find_var(s, name) || sym_find_group(s, name) ||
        sym_find_map(s, name) || sym_find_struct(s, name) ||
        is_enum_type(s, name)) {
        sem_error(line, "symbol name '%s' collides with variable, struct, enum, map, or group", name);
    }
}

static void collect_var(Symtab *s, Stmt *st) {
    long long arr = 0;
    if (st->array_size && !const_eval_int(s, st->array_size, &arr)) {
        sem_error(st->line, "array size must be constant");
    }
    resolve_type(s, &st->type);
    Var *v = new_var(st->name, st->type, (int)arr, 1, s->nglobals);
    v->offset = s->global_size;
    v->is_ro = st->is_ro;
    s->global_size += v->size;
    st->var = v;
    add_global(s, v);
    mark_const_var(s, v, st->init);
}

static void collect_block(Symtab *s, Block *b) {
    if (!b) return;
    for (int i = 0; i < b->n; i++) {
        Stmt *st = b->stmts[i];
        switch (st->kind) {
            case ST_VARDECL:
                collect_var(s, st);
                break;
            case ST_STRUCT: {
                StructDef *sd = xcalloc(1, sizeof(StructDef));
                sd->name = st->name;
                sd->fields = st->fields;
                sd->nfields = st->field_n;
                sd->id = s->nstructs + 1;
                int off = 0;
                for (int j = 0; j < sd->nfields; j++) {
                    StructField *f = &sd->fields[j];
                    resolve_type(s, &f->type);
                    long long n = 0;
                    if (f->array_size && !const_eval_int(s, f->array_size, &n)) {
                        sem_error(st->line, "struct field array size must be constant");
                    }
                    f->array_len = (int)n;
                    f->size = type_size(f->type) * (n > 0 ? (int)n : 1);
                    f->offset = off;
                    off += f->size;
                }
                sd->size = off;
                st->sdef = sd;
                add_struct(s, sd);
                break;
            }
            case ST_ENUM: {
                add_enum_type(s, st->name);
                long long next = 0;
                for (int j = 0; j < st->enum_n; j++) {
                    EnumEntry *en = &st->enum_entries[j];
                    long long val = next;
                    if (en->value) {
                        if (!const_eval_int(s, en->value, &val)) {
                            sem_error(st->line, "enum value must be constant");
                        }
                    }
                    en->ival = val;
                    next = val + 1;
                    EnumConst *ec = xcalloc(1, sizeof(EnumConst));
                    ec->name = en->name;
                    ec->value = val;
                    ec->next = s->enums;
                    s->enums = ec;
                }
                break;
            }
            case ST_GROUP: {
                Group *g = xcalloc(1, sizeof(Group));
                g->name = st->name;
                g->items = st->items;
                g->id = s->next_group_id++;
                st->group = g;
                st->group_id = g->id;
                add_group(s, g);
                break;
            }
            case ST_MAP: {
                resolve_type(s, &st->key_type);
                resolve_type(s, &st->value_type);
                Map *m = xcalloc(1, sizeof(Map));
                m->name = st->name;
                m->key_type = st->key_type;
                m->value_type = st->value_type;
                m->entries = st->map_entries;
                m->n = st->map_n;
                m->id = s->nmaps + 1;
                add_map(s, m);
                break;
            }
            case ST_SYMBOL:
                symbol_name_collision(s, st->name, st->line);
                for (int j = 0; j < st->func_n; j++) {
                    Func *f = st->funcs[j];
                    for (int k = 0; k < s->nfuncs; k++) {
                        Func *old = s->funcs[k];
                        if (!strcmp(old->name, f->name) &&
                            symbol_signature_equal(old, f)) {
                            fprintf(stderr, "%s:%d: error: duplicate signature for symbol '%s'",
                                    f->filename ? f->filename : "source", f->line, f->name);
                            if (old->filename) {
                                fprintf(stderr, " (first defined at %s:%d)", old->filename, old->line);
                            }
                            fprintf(stderr, "\n");
                            exit(1);
                        }
                    }
                    f->id = s->next_func_id++;
                    char buf[64];
                    snprintf(buf, sizeof(buf), "fn_%d", f->id);
                    f->label = xstrdup(buf);
                    snprintf(buf, sizeof(buf), "fn_%d_end", f->id);
                    f->end_label = xstrdup(buf);
                    add_func(s, f);
                }
                break;
            case ST_IF:
                collect_block(s, st->then_block);
                for (int j = 0; j < st->elif_n; j++) collect_block(s, st->elif_blocks[j]);
                collect_block(s, st->else_block);
                break;
            case ST_SWITCH:
                for (int j = 0; j < st->case_n; j++) collect_block(s, st->case_blocks[j]);
                collect_block(s, st->else_block);
                break;
            case ST_WHILE:
                collect_block(s, st->body);
                collect_block(s, st->else_block);
                break;
            case ST_FOR:
                if (st->for_init && st->for_init->kind == ST_VARDECL) collect_var(s, st->for_init);
                collect_block(s, st->body);
                collect_block(s, st->else_block);
                break;
            case ST_FOREACH:
                collect_block(s, st->body);
                collect_block(s, st->else_block);
                break;
            default:
                break;
        }
    }
}

static Type resolve_expr(Symtab *s, Expr *e);

static void resolve_block(Symtab *s, Block *b);

static Type resolve_ident(Symtab *s, Expr *e) {
    if (!strcmp(e->name, "it") && s->it_active) {
        e->type = s->it_type;
        return e->type;
    }
    Var *v = sym_find_var(s, e->name);
    if (v) {
        e->type = v->type;
        e->type.array_len = v->array_len;
        return e->type;
    }
    long long ev;
    if (sym_enum_value(s, e->name, &ev)) {
        e->type.kind = TY_INT;
        return e->type;
    }
    Group *g = sym_find_group(s, e->name);
    if (g) {
        e->group_id = g->id;
        e->type.kind = TY_GROUP;
        return e->type;
    }
    Map *m = sym_find_map(s, e->name);
    if (m) {
        e->group_id = m->id;
        e->type.kind = TY_MAP;
        return e->type;
    }
    StructDef *sd = sym_find_struct(s, e->name);
    if (sd) {
        e->type.kind = TY_STRUCT;
        e->type.name = sd->name;
        e->type.sdef = sd;
        e->type.size = sd->size;
        return e->type;
    }
    sem_error(e->line, "unknown identifier '%s'", e->name);
    return e->type;
}

static Type resolve_index(Symtab *s, Expr *e) {
    Type bt = resolve_expr(s, e->base);
    Type it = resolve_expr(s, e->index);
    (void)it;
    if (bt.kind == TY_GROUP) {
        Group *g = sym_find_group_id(s, e->base->group_id);
        long long idx;
        if (!const_eval_int(s, e->index, &idx)) sem_error(e->line, "group index must be constant");
        if (!g || idx < 0 || idx >= g->items->n) sem_error(e->line, "group index out of range");
        Stmt *st = g->items->stmts[idx];
        if (st->kind == ST_EXPR) e->type = resolve_expr(s, st->expr);
        else sem_error(e->line, "group element is not a value");
        return e->type;
    }
    if (bt.kind == TY_MAP) {
        Map *m = NULL;
        if (e->base->kind == EX_IDENT) m = sym_find_map(s, e->base->name);
        if (!m) sem_error(e->line, "map value is not addressable");
        e->type = m->value_type;
        resolve_type(s, &e->type);
        return e->type;
    }
    if (bt.kind == TY_TUPLE) {
        long long idx;
        if (!const_eval_int(s, e->index, &idx)) sem_error(e->line, "tuple index must be constant");
        if (idx < 0 || idx >= bt.nelem) sem_error(e->line, "tuple index out of range");
        e->type = *bt.elems[idx];
        resolve_type(s, &e->type);
        return e->type;
    }
    if (bt.array_len > 0) {
        e->type = bt;
        e->type.array_len = 0;
        return e->type;
    }
    if (bt.kind == TY_PTR || bt.kind == TY_STRING) {
        e->type.kind = TY_BYTE;
        return e->type;
    }
    sem_error(e->line, "cannot index this value");
    return e->type;
}

static int conversion_score(Type a, Type b, int *score) {
    int ai = is_integer_kind(a.kind);
    int bi = is_integer_kind(b.kind);
    int af = is_float_kind(a.kind);
    int bf = is_float_kind(b.kind);
    if (a.kind == TY_STRUCT && b.kind == TY_STRUCT) {
        if ((a.sdef && b.sdef && a.sdef == b.sdef) ||
            (a.name && b.name && !strcmp(a.name, b.name))) {
            *score = 0;
            return 1;
        }
        return 0;
    }
    if ((a.kind == TY_PTR || a.kind == TY_STRING) ||
        (b.kind == TY_PTR || b.kind == TY_STRING)) {
        if (a.kind == b.kind && a.is_zone2 == b.is_zone2) {
            *score = 0;
            return 1;
        }
        return 0;
    }
    if (a.kind == b.kind && a.is_unsigned == b.is_unsigned) {
        *score = 0;
        return 1;
    }
    if (ai && bi) {
        *score = 1 + abs(type_size(a) - type_size(b)) + (a.is_unsigned != b.is_unsigned ? 1 : 0);
        return 1;
    }
    if ((ai || af) && (bi || bf)) {
        *score = 5 + abs(type_size(a) - type_size(b));
        return 1;
    }
    return 0;
}

static Func *find_overload_match(Symtab *s, const char *name, Expr **args, int nargs) {
    Func *best = NULL;
    int best_score = 1 << 30;
    for (int i = 0; i < s->nfuncs; i++) {
        Func *f = s->funcs[i];
        if (strcmp(f->name, name)) continue;
        if (f->nparams != nargs) continue;
        int total = 0;
        int ok = 1;
        for (int j = 0; j < nargs; j++) {
            Type at = args[j]->type;
            Type pt = f->params[j];
            resolve_type(s, &at);
            resolve_type(s, &pt);
            int sc;
            if (!conversion_score(at, pt, &sc)) {
                ok = 0;
                break;
            }
            total += sc;
        }
        if (ok && total < best_score) {
            best_score = total;
            best = f;
        }
    }
    return best;
}

static Func *find_overload(Symtab *s, const char *name, Expr **args, int nargs, int line) {
    Func *best = find_overload_match(s, name, args, nargs);
    if (!best) sem_error(line, "no matching overload for '%s'", name);
    return best;
}

static int type_from_type_name(Symtab *s, const char *raw, Type *out) {
    memset(out, 0, sizeof(*out));
    size_t n = strlen(raw);
    char *buf = xmalloc(n + 1);
    memcpy(buf, raw, n + 1);
    int z2 = 0;
    if (n > 0 && buf[n - 1] == '$') {
        buf[n - 1] = '\0';
        z2 = 1;
    }
    TypeKind k = TY_UNKNOWN;
    if (!strcmp(buf, "void")) k = TY_VOID;
    else if (!strcmp(buf, "byte")) k = TY_BYTE;
    else if (!strcmp(buf, "short")) k = TY_SHORT;
    else if (!strcmp(buf, "int")) k = TY_INT;
    else if (!strcmp(buf, "long")) k = TY_LONG;
    else if (!strcmp(buf, "ultra")) k = TY_ULTRA;
    else if (!strcmp(buf, "float")) k = TY_FLOAT;
    else if (!strcmp(buf, "double")) k = TY_DOUBLE;
    else if (!strcmp(buf, "char")) k = TY_CHAR;
    else if (!strcmp(buf, "bool")) k = TY_BOOL;
    else if (!strcmp(buf, "bits")) k = TY_BITS;
    else if (!strcmp(buf, "ptr")) k = TY_PTR;
    else if (!strcmp(buf, "string")) k = TY_STRING;
    else if (!strcmp(buf, "enum")) k = TY_ENUM;
    if (k != TY_UNKNOWN) {
        out->kind = k;
        if (k == TY_PTR || k == TY_STRING) out->is_zone2 = z2;
        out->size = type_size(*out);
    } else {
        StructDef *sd = sym_find_struct(s, buf);
        if (sd) {
            out->kind = TY_STRUCT;
            out->name = sd->name;
            out->sdef = sd;
            out->size = sd->size;
        } else if (is_enum_type(s, buf)) {
            out->kind = TY_ENUM;
            out->size = 4;
        } else {
            free(buf);
            return 0;
        }
    }
    free(buf);
    return 1;
}

static Type resolve_expr(Symtab *s, Expr *e) {
    if (!e) return (Type){ .kind = TY_VOID };
    switch (e->kind) {
        case EX_INT:
            e->type.kind = (e->ival >= -32768 && e->ival <= 32767) ? TY_SHORT : TY_INT;
            return e->type;
        case EX_FLOAT:
            e->type.kind = TY_FLOAT;
            return e->type;
        case EX_CHAR:
            e->type.kind = TY_CHAR;
            return e->type;
        case EX_BOOL:
            e->type.kind = TY_BOOL;
            return e->type;
        case EX_BITS:
            e->type.kind = TY_BITS;
            return e->type;
        case EX_STRING:
            add_string(s, e);
            e->type.kind = TY_STRING;
            return e->type;
        case EX_IDENT:
            return resolve_ident(s, e);
        case EX_GOT:
            e->type = s->got_type;
            if (e->type.kind == TY_UNKNOWN) e->type.kind = TY_VOID;
            return e->type;
        case EX_ADDR:
            resolve_expr(s, e->inner);
            e->type.kind = TY_PTR;
            e->type.is_zone2 = 0;
            return e->type;
        case EX_DEREF:
            resolve_expr(s, e->inner);
            e->type.kind = TY_INT;
            return e->type;
        case EX_CAST:
            resolve_expr(s, e->inner);
            resolve_type(s, &e->type);
            return e->type;
        case EX_UNARY: {
            Type it = resolve_expr(s, e->inner);
            if (e->op == TK_BANG) e->type.kind = TY_BOOL;
            else e->type = it;
            return e->type;
        }
        case EX_BINARY: {
            Type lt = resolve_expr(s, e->left);
            Type rt = resolve_expr(s, e->right);
            if (e->op == TK_EQ || e->op == TK_NE || e->op == TK_LT || e->op == TK_GT ||
                e->op == TK_LE || e->op == TK_GE || e->op == TK_ANDAND || e->op == TK_OROR) {
                e->aux = common_numeric(lt, rt);
                e->type.kind = TY_BOOL;
            } else if (e->op == TK_SHL || e->op == TK_SHR) {
                e->aux = lt;
                e->type = lt;
            } else {
                e->aux = common_numeric(lt, rt);
                e->type = e->aux;
            }
            return e->type;
        }
        case EX_INDEX:
            return resolve_index(s, e);
        case EX_FIELD: {
            Type bt = resolve_expr(s, e->base);
            resolve_type(s, &bt);
            if (bt.kind != TY_STRUCT || !bt.sdef) {
                sem_error(e->line, "field access requires a struct value");
            }
            StructField *field = NULL;
            for (int i = 0; i < bt.sdef->nfields; i++) {
                if (bt.sdef->fields[i].name && !strcmp(bt.sdef->fields[i].name, e->name)) {
                    field = &bt.sdef->fields[i];
                    break;
                }
            }
            if (!field) sem_error(e->line, "struct '%s' has no field '%s'", bt.sdef->name, e->name);
            e->type = field->type;
            e->type.array_len = field->array_len;
            e->field_offset = field->offset;
            e->field_struct = bt.sdef;
            return e->type;
        }
        case EX_GROUP:
        case EX_BLOCK: {
            int n = e->items ? e->items->n : 0;
            if (e->group_id < 0) {
                Group *g = xcalloc(1, sizeof(Group));
                g->name = NULL;
                g->items = e->items;
                g->id = s->next_group_id++;
                add_group(s, g);
                e->group_id = g->id;
            }
            for (int i = 0; i < n; i++) {
                Stmt *st = e->items->stmts[i];
                if (st->kind == ST_EXPR) resolve_expr(s, st->expr);
            }
            if (n == 1 && e->items->stmts[0]->kind == ST_EXPR) {
                e->single = 1;
                e->type = e->items->stmts[0]->expr->type;
            } else {
                e->type.kind = TY_GROUP;
            }
            return e->type;
        }
        case EX_CALL: {
            int builtin = builtin_symbol_name(e->name);
            int sizeof_type_name = 0;
            if (!strcmp(e->name, "sizeof") && e->nargs > 0 &&
                e->args[0]->kind == EX_IDENT) {
                Type arg_type;
                sizeof_type_name =
                    !sym_find_var(s, e->args[0]->name) &&
                    (type_from_type_name(s, e->args[0]->name, &arg_type) ||
                     is_enum_type(s, e->args[0]->name));
            }
            if (!sizeof_type_name) {
                for (int i = 0; i < e->nargs; i++) resolve_expr(s, e->args[i]);
            }
            if (builtin && !sizeof_type_name) {
                Func *f = find_overload_match(s, e->name, e->args, e->nargs);
                if (f) {
                    e->resolved = f;
                    e->type = f->ret;
                    resolve_type(s, &e->type);
                    s->got_type = e->type;
                    return e->type;
                }
            }
            if (!strcmp(e->name, "sizeof")) {
                if (e->nargs < 1) sem_error(e->line, "sizeof requires an argument via ':'");
                Expr *arg = e->args[0];
                long long size = -1;
                if (arg->kind == EX_IDENT) {
                    Type nt;
                    Var *v = sym_find_var(s, arg->name);
                    if (v) {
                        size = v->size;
                    } else if (type_from_type_name(s, arg->name, &nt)) {
                        size = type_size(nt);
                    } else {
                        long long ev = 0;
                        if (sym_enum_value(s, arg->name, &ev)) size = 4;
                    }
                }
                if (size < 0) {
                    Type at = resolve_expr(s, arg);
                    resolve_type(s, &at);
                    size = type_size(at);
                }
                e->ival = size;
                e->type.kind = TY_LONG;
                e->type.is_unsigned = 1;
                e->type.size = 8;
                e->resolved = NULL;
                s->got_type = e->type;
                return e->type;
            }
            if (!strcmp(e->name, "alloc$")) {
                if (e->nargs < 1) sem_error(e->line, "alloc$ requires a size via ':'");
                e->type.kind = TY_PTR;
                e->type.is_zone2 = 1;
                e->type.size = 8;
                e->resolved = NULL;
                s->got_type = e->type;
                return e->type;
            }
            if (!strcmp(e->name, "free$")) {
                if (e->nargs < 1) sem_error(e->line, "free$ requires a Zone 2 pointer via ':'");
                Type at = e->args[0]->type;
                resolve_type(s, &at);
                if (!(type_is_pointer(at) && at.is_zone2)) {
                    sem_error(e->line, "free$ requires a ptr$ or string$, got a Zone 1 value");
                }
                e->type.kind = TY_VOID;
                e->type.size = 0;
                e->resolved = NULL;
                s->got_type = e->type;
                return e->type;
            }
            if (!strcmp(e->name, "stdout")) {
                e->resolved = NULL;
                e->type.kind = TY_VOID;
                s->got_type.kind = TY_VOID;
                return e->type;
            }
            Func *f = find_overload(s, e->name, e->args, e->nargs, e->line);
            e->resolved = f;
            e->type = f->ret;
            resolve_type(s, &e->type);
            s->got_type = e->type;
            return e->type;
        }
        default:
            return e->type;
    }
}

static void add_local(Func *f, Var *v) {
    if (f->nlocals == f->locals_cap) {
        f->locals_cap = f->locals_cap ? f->locals_cap * 2 : 8;
        f->locals = realloc(f->locals, sizeof(Var *) * (size_t)f->locals_cap);
        if (!f->locals) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    f->locals[f->nlocals++] = v;
}

static Var *local_new(Func *f, const char *name, Type type, int array_len, int *used) {
    Var *v = new_var(name, type, array_len, 0, f->nlocals);
    v->offset = *used + v->size;
    *used = v->offset;
    add_local(f, v);
    return v;
}

static void collect_locals(Symtab *s, Func *f, Block *b, int *used) {
    if (!b) return;
    for (int i = 0; i < b->n; i++) {
        Stmt *st = b->stmts[i];
        if (st->kind == ST_VARDECL) {
            long long arr = 0;
            if (st->array_size && !const_eval_int(s, st->array_size, &arr)) {
                sem_error(st->line, "array size must be constant");
            }
            resolve_type(s, &st->type);
            st->var = local_new(f, st->name, st->type, (int)arr, used);
            st->var->is_ro = st->is_ro;
            mark_const_var(s, st->var, st->init);
        } else if (st->kind == ST_IF) {
            collect_locals(s, f, st->then_block, used);
            for (int j = 0; j < st->elif_n; j++) collect_locals(s, f, st->elif_blocks[j], used);
            collect_locals(s, f, st->else_block, used);
        } else if (st->kind == ST_SWITCH) {
            for (int j = 0; j < st->case_n; j++) collect_locals(s, f, st->case_blocks[j], used);
            collect_locals(s, f, st->else_block, used);
        } else if (st->kind == ST_WHILE) {
            collect_locals(s, f, st->body, used);
            collect_locals(s, f, st->else_block, used);
        } else if (st->kind == ST_FOR) {
            if (st->for_init && st->for_init->kind == ST_VARDECL) {
                Stmt *d = st->for_init;
                long long arr = 0;
                if (d->array_size && !const_eval_int(s, d->array_size, &arr)) {
                    sem_error(d->line, "array size must be constant");
                }
                resolve_type(s, &d->type);
                d->var = local_new(f, d->name, d->type, (int)arr, used);
                d->var->is_ro = d->is_ro;
                mark_const_var(s, d->var, d->init);
            }
            collect_locals(s, f, st->body, used);
            collect_locals(s, f, st->else_block, used);
        } else if (st->kind == ST_FOREACH) {
            collect_locals(s, f, st->body, used);
            collect_locals(s, f, st->else_block, used);
        }
    }
}

static void prepare_func(Symtab *s, Func *f) {
    f->nlocals = 0;
    f->locals_cap = 0;
    f->locals = NULL;
    int used = 0;
    Func *save_func = s->current_func;
    s->current_func = f;
    resolve_type(s, &f->ret);
    for (int i = 0; i < f->nparams; i++) {
        resolve_type(s, &f->params[i]);
        local_new(f, f->param_names[i], f->params[i], 0, &used);
    }
    collect_locals(s, f, f->body, &used);
    f->frame_size = (used + 15) & ~15;
    s->current_func = save_func;
}

static int lvalue_roots_it(Symtab *s, Expr *e) {
    while (e) {
        if (e->kind == EX_IDENT) return s->it_active && !strcmp(e->name, "it");
        if (e->kind == EX_FIELD || e->kind == EX_INDEX) {
            e = e->base;
            continue;
        }
        return 0;
    }
    return 0;
}

static Var *lvalue_root_var(Symtab *s, Expr *e) {
    while (e) {
        if (e->kind == EX_IDENT) return sym_find_var(s, e->name);
        if (e->kind == EX_FIELD || e->kind == EX_INDEX) {
            e = e->base;
            continue;
        }
        return NULL;
    }
    return NULL;
}

static void resolve_stmt(Symtab *s, Stmt *st) {
    switch (st->kind) {
        case ST_VARDECL: {
            if (!st->var) {
                Var *v = sym_find_var(s, st->name);
                if (!v) sem_error(st->line, "unknown variable '%s'", st->name);
                st->var = v;
            }
            if (st->array_size) {
                long long n;
                if (!const_eval_int(s, st->array_size, &n)) sem_error(st->line, "array size must be constant");
            }
            resolve_type(s, &st->var->type);
            if (st->init) {
                Type it = resolve_expr(s, st->init);
                resolve_type(s, &it);
                if (st->init->kind != EX_GROUP && st->init->kind != EX_BLOCK) {
                    if (!type_assignable(s, it, st->var->type)) {
                        sem_error(st->line, "cannot initialize '%s' from this value type", st->name);
                    }
                }
                if (st->var->is_ro) {
                    st->var->initialized = 1;
                    ConstVal cv;
                    if (const_eval(s, st->init, &cv)) apply_var_const(st->var, &cv);
                }
            }
            break;
        }
        case ST_ASSIGN: {
            resolve_expr(s, st->target);
            Type vt = resolve_expr(s, st->value);
            resolve_type(s, &vt);
            Var *root = lvalue_root_var(s, st->target);
            if (lvalue_roots_it(s, st->target)) {
                sem_error(st->line, "cannot assign to read-only foreach variable 'it'");
            }
            if (root && root->is_ro) {
                if (st->assign_op != TK_ASSIGN) {
                    sem_error(st->line, "compound assignment is forbidden on ro variable '%s'", root->name);
                }
                if (st->target->kind != EX_IDENT) {
                    sem_error(st->line, "cannot modify ro variable '%s' indirectly", root->name);
                }
                if (root->initialized) {
                    sem_error(st->line, "cannot reassign initialized ro variable '%s'", root->name);
                }
                root->initialized = 1;
            }
            Type stype = st->target->type;
            resolve_type(s, &stype);
            if (st->target->kind == EX_DEREF) {
                if (st->value->kind == EX_CAST) stype = st->value->type;
                else if (vt.kind != TY_UNKNOWN) stype = vt;
                else stype.kind = TY_INT;
                resolve_type(s, &stype);
            }
            if (st->assign_op != TK_ASSIGN && type_is_pointer(stype)) {
                if (st->assign_op != TK_PLUSEQ && st->assign_op != TK_MINUSEQ) {
                    sem_error(st->line, "only += and -= are valid on pointer values");
                }
            }
            if (st->assign_op == TK_ASSIGN &&
                st->target->kind != EX_DEREF &&
                st->value->kind != EX_GROUP && st->value->kind != EX_BLOCK) {
                if (!type_assignable(s, vt, stype)) {
                    sem_error(st->line, "incompatible assignment type");
                }
            }
            st->store_type = stype;
            break;
        }
        case ST_EXPR:
            resolve_expr(s, st->expr);
            break;
        case ST_IF:
            resolve_expr(s, st->cond);
            resolve_block(s, st->then_block);
            for (int i = 0; i < st->elif_n; i++) {
                resolve_expr(s, st->elif_conds[i]);
                resolve_block(s, st->elif_blocks[i]);
            }
            resolve_block(s, st->else_block);
            break;
        case ST_SWITCH:
            resolve_expr(s, st->expr);
            for (int i = 0; i < st->case_n; i++) {
                resolve_expr(s, st->case_vals[i]);
                resolve_block(s, st->case_blocks[i]);
            }
            resolve_block(s, st->else_block);
            break;
        case ST_WHILE:
            resolve_expr(s, st->cond);
            resolve_block(s, st->body);
            resolve_block(s, st->else_block);
            break;
        case ST_FOR:
            if (st->for_init) resolve_stmt(s, st->for_init);
            if (st->cond) resolve_expr(s, st->cond);
            if (st->for_step) resolve_stmt(s, st->for_step);
            resolve_block(s, st->body);
            resolve_block(s, st->else_block);
            break;
        case ST_FOREACH: {
            Expr *coll = st->collection;
            Expr *first = NULL;
            Type it = { .kind = TY_INT };
            int kind = FE_GROUP;
            Group *g = NULL;

            int range_form = 0;
            if (coll && (coll->kind == EX_BLOCK || coll->kind == EX_GROUP) &&
                coll->items && coll->items->n == 2 &&
                coll->items->stmts[0]->kind == ST_EXPR &&
                coll->items->stmts[0]->expr->kind == EX_CAST) {
                range_form = 1;
            }

            if (range_form) {
                Expr *cast = coll->items->stmts[0]->expr;
                Type et = cast->type;
                resolve_type(s, &et);
                Expr *cnt = NULL;
                if (coll->items->stmts[1]->kind == ST_EXPR) cnt = coll->items->stmts[1]->expr;
                if (!cnt) sem_error(st->line, "foreach range requires a count expression");
                resolve_expr(s, cast->inner);
                resolve_expr(s, cnt);
                kind = FE_RANGE;
                it = et;
                st->foreach_kind = FE_RANGE;
                st->range_ptr = cast->inner;
                st->range_count = cnt;
                st->range_step = type_size(et) > 0 ? type_size(et) : 1;
                st->type = et;
            } else {
                Type ct = resolve_expr(s, coll);
                resolve_type(s, &ct);
                int group_expr = (coll->kind == EX_GROUP || coll->kind == EX_BLOCK) &&
                                 coll->group_id >= 0 && coll->items;
                if (ct.kind == TY_GROUP || group_expr) {
                    g = sym_find_group_id(s, coll->group_id);
                    if (!g) sem_error(st->line, "unknown foreach group");
                    kind = FE_GROUP;
                    st->group = g;
                    st->elem_count = g->items ? g->items->n : 0;
                    if (st->elem_count > 0 && g->items->stmts[0]->kind == ST_EXPR) {
                        first = g->items->stmts[0]->expr;
                        it = first->type;
                    }
                    st->type = it;
                } else if (ct.array_len > 0) {
                    kind = FE_ARRAY;
                    it = ct;
                    it.array_len = 0;
                    resolve_type(s, &it);
                    st->elem_count = ct.array_len;
                    st->type = it;
                } else if (ct.kind == TY_STRING) {
                    kind = FE_STRING;
                    it.kind = TY_CHAR;
                    it.size = 1;
                    st->type = it;
                } else {
                    sem_error(st->line, "foreach requires a group, array, string, or pointer range");
                }
            }

            st->foreach_kind = kind;
            Expr *save_it = s->it_expr;
            Type save_type = s->it_type;
            int save_active = s->it_active;
            s->it_expr = first;
            s->it_type = it;
            s->it_active = 1;
            resolve_block(s, st->body);
            s->it_expr = save_it;
            s->it_type = save_type;
            s->it_active = save_active;
            resolve_block(s, st->else_block);
            break;
        }
        case ST_RETURN:
            if (st->value) resolve_expr(s, st->value);
            break;
        case ST_ASM:
            for (int i = 0; i < st->asm_n; i++) {
                AsmLine *ln = &st->asm_lines[i];
                for (int j = 0; j < ln->npieces; j++) {
                    AsmPiece *p = &ln->pieces[j];
                    if (p->kind == ASM_PIECE_STR) continue;
                    Var *v = sym_find_var(s, p->name);
                    if (!v) sem_error(p->line, "unknown variable '%s' in asm", p->name);
                    if (p->kind == ASM_PIECE_ADDR && !v->is_global) {
                        sem_error(p->line, "@%s is only valid for global/static variables in asm (use \"lea reg, \", %s or take address before asm)", p->name, p->name);
                    }
                }
            }
            break;
        case ST_SYMBOL:
            for (int i = 0; i < st->func_n; i++) {
                Func *f = st->funcs[i];
                prepare_func(s, f);
                Type save_got = s->got_type;
                Func *save_func = s->current_func;
                s->current_func = f;
                resolve_block(s, f->body);
                s->current_func = save_func;
                s->got_type = save_got;
            }
            break;
        case ST_MAP: {
            Map *m = sym_find_map(s, st->name);
            if (m) {
                for (int i = 0; i < m->n; i++) {
                    resolve_expr(s, m->entries[i].key);
                    resolve_expr(s, m->entries[i].value);
                }
            }
            break;
        }
        default:
            break;
    }
}

static void resolve_block(Symtab *s, Block *b) {
    if (!b) return;
    for (int i = 0; i < b->n; i++) resolve_stmt(s, b->stmts[i]);
}

static void resolve_named_groups(Symtab *s) {
    int n = s->ngroups;
    for (int i = 0; i < n; i++) {
        Group *g = s->groups[i];
        if (!g->name || !g->items) continue;
        for (int j = 0; j < g->items->n; j++) {
            Stmt *st = g->items->stmts[j];
            if (st->kind == ST_EXPR) resolve_expr(s, st->expr);
        }
    }
}

static void mark_expr(Symtab *s, Expr *e);

static void mark_block(Symtab *s, Block *b) {
    if (!b) return;
    for (int i = 0; i < b->n; i++) {
        Stmt *st = b->stmts[i];
        switch (st->kind) {
            case ST_VARDECL:
                mark_expr(s, st->init);
                mark_expr(s, st->array_size);
                break;
            case ST_ASSIGN:
                mark_expr(s, st->target);
                mark_expr(s, st->value);
                break;
            case ST_EXPR:
                mark_expr(s, st->expr);
                break;
            case ST_IF:
                mark_expr(s, st->cond);
                mark_block(s, st->then_block);
                for (int j = 0; j < st->elif_n; j++) {
                    mark_expr(s, st->elif_conds[j]);
                    mark_block(s, st->elif_blocks[j]);
                }
                mark_block(s, st->else_block);
                break;
            case ST_SWITCH:
                mark_expr(s, st->expr);
                for (int j = 0; j < st->case_n; j++) {
                    mark_expr(s, st->case_vals[j]);
                    mark_block(s, st->case_blocks[j]);
                }
                mark_block(s, st->else_block);
                break;
            case ST_WHILE:
                mark_expr(s, st->cond);
                mark_block(s, st->body);
                mark_block(s, st->else_block);
                break;
            case ST_FOR:
                if (st->for_init) {
                    if (st->for_init->kind == ST_VARDECL) mark_expr(s, st->for_init->init);
                    else mark_expr(s, st->for_init->expr);
                }
                mark_expr(s, st->cond);
                if (st->for_step) {
                    if (st->for_step->kind == ST_ASSIGN) {
                        mark_expr(s, st->for_step->target);
                        mark_expr(s, st->for_step->value);
                    } else mark_expr(s, st->for_step->expr);
                }
                mark_block(s, st->body);
                mark_block(s, st->else_block);
                break;
            case ST_FOREACH:
                mark_expr(s, st->collection);
                mark_expr(s, st->range_ptr);
                mark_expr(s, st->range_count);
                mark_block(s, st->body);
                mark_block(s, st->else_block);
                break;
            case ST_RETURN:
                mark_expr(s, st->value);
                break;
            case ST_ASM:
                for (int j = 0; j < st->asm_n; j++) {
                    AsmLine *ln = &st->asm_lines[j];
                    for (int k = 0; k < ln->npieces; k++) {
                        AsmPiece *p = &ln->pieces[k];
                        if (p->kind == ASM_PIECE_STR || !p->name) continue;
                        Var *v = sym_find_var(s, p->name);
                        if (v) v->is_used = 1;
                    }
                }
                break;
            default:
                break;
        }
    }
}

static void mark_expr(Symtab *s, Expr *e) {
    if (!e) return;
    switch (e->kind) {
        case EX_STRING:
            if (e->str_id >= 0 && e->str_id < s->nstrings) s->strings[e->str_id].is_used = 1;
            break;
        case EX_IDENT: {
            Var *v = sym_find_var(s, e->name);
            if (v) v->is_used = 1;
            StructDef *sd = sym_find_struct(s, e->name);
            if (sd) sd->is_used = 1;
            Group *g = sym_find_group(s, e->name);
            if (g) g->is_used = 1;
            Map *m = sym_find_map(s, e->name);
            if (m) m->is_used = 1;
            for (EnumConst *ec = s->enums; ec; ec = ec->next) {
                if (!strcmp(ec->name, e->name)) ec->is_used = 1;
            }
            break;
        }
        case EX_BINARY:
            mark_expr(s, e->left);
            mark_expr(s, e->right);
            break;
        case EX_UNARY:
        case EX_CAST:
        case EX_ADDR:
        case EX_DEREF:
            mark_expr(s, e->inner);
            break;
        case EX_INDEX:
            mark_expr(s, e->base);
            mark_expr(s, e->index);
            mark_expr(s, lookup_expr(s, e));
            break;
        case EX_FIELD:
            mark_expr(s, e->base);
            if (e->field_struct) e->field_struct->is_used = 1;
            break;
        case EX_CALL:
            for (int i = 0; i < e->nargs; i++) mark_expr(s, e->args[i]);
            if (e->resolved) {
                e->resolved->is_used = 1;
                mark_block(s, e->resolved->body);
            }
            break;
        case EX_GROUP:
        case EX_BLOCK:
            mark_block(s, e->items);
            break;
        default:
            break;
    }
}

static void mark_used(Symtab *s, Block *top) {
    mark_block(s, top);
}

void sem_analyze(Symtab *s, Block *top) {
    collect_block(s, top);
    resolve_named_groups(s);
    resolve_block(s, top);
    mark_used(s, top);
}
