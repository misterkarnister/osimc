#include "codegen.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct LoopCtx {
    char *break_label;
    char *cont_label;
    struct LoopCtx *prev;
} LoopCtx;

typedef struct CG {
    FILE *out;
    Symtab *s;
    int label_seq;
    int temp_count;
    Func *func;
    const char *end_label;
    LoopCtx *loops;
    Expr *it_expr;
    int it_addr_temp;
    Type it_type;
    int it_mem_active;
} CG;

static void fail(CG *cg, int line, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "codegen line %d: error: ", line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    (void)cg;
    exit(1);
}

static char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (!p) exit(1);
    memcpy(p, s, n + 1);
    return p;
}

static char *new_label(CG *cg) {
    char buf[64];
    snprintf(buf, sizeof(buf), "L_%d", cg->label_seq++);
    return xstrdup(buf);
}

static int new_temp(CG *cg) {
    return cg->temp_count++;
}

static void emit(CG *cg, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(cg->out, fmt, ap);
    va_end(ap);
    fputc('\n', cg->out);
}

static int is_float_type(Type t) {
    return t.kind == TY_FLOAT || t.kind == TY_DOUBLE;
}

static int is_signed_type(Type t) {
    if (t.is_unsigned) return 0;
    if (t.kind == TY_BOOL) return 0;
    return 1;
}

static void emit_load_mem(CG *cg, Type t, const char *mem) {
    if (t.kind == TY_FLOAT) {
        emit(cg, "    movss xmm0, dword %s", mem);
        return;
    }
    if (t.kind == TY_DOUBLE) {
        emit(cg, "    movsd xmm0, qword %s", mem);
        return;
    }
    int sz = type_size(t);
    if (t.array_len > 0) sz = type_size((Type){ .kind = t.kind, .is_unsigned = t.is_unsigned });
    if (sz == 1) {
        if (is_signed_type(t)) emit(cg, "    movsx rax, byte %s", mem);
        else emit(cg, "    movzx rax, byte %s", mem);
    } else if (sz == 2) {
        if (is_signed_type(t)) emit(cg, "    movsx rax, word %s", mem);
        else emit(cg, "    movzx rax, word %s", mem);
    } else if (sz == 4) {
        if (is_signed_type(t)) emit(cg, "    movsxd rax, dword %s", mem);
        else emit(cg, "    mov eax, dword %s", mem);
    } else {
        emit(cg, "    mov rax, qword %s", mem);
    }
}

static void emit_store_mem(CG *cg, Type t, const char *mem) {
    if (t.kind == TY_FLOAT) {
        emit(cg, "    movss dword %s, xmm0", mem);
        return;
    }
    if (t.kind == TY_DOUBLE) {
        emit(cg, "    movsd qword %s, xmm0", mem);
        return;
    }
    int sz = type_size(t);
    if (t.array_len > 0) sz = type_size((Type){ .kind = t.kind, .is_unsigned = t.is_unsigned });
    if (sz == 1) emit(cg, "    mov byte %s, al", mem);
    else if (sz == 2) emit(cg, "    mov word %s, ax", mem);
    else if (sz == 4) emit(cg, "    mov dword %s, eax", mem);
    else emit(cg, "    mov qword %s, rax", mem);
}

static void emit_asm_stmt(CG *cg, Stmt *st) {
    for (int i = 0; i < st->asm_n; i++) {
        AsmLine *ln = &st->asm_lines[i];
        for (int j = 0; j < ln->npieces; j++) {
            AsmPiece *p = &ln->pieces[j];
            if (p->kind == ASM_PIECE_STR) {
                fputs(p->text ? p->text : "", cg->out);
            } else {
                Var *v = sym_find_var(cg->s, p->name);
                if (!v) fail(cg, p->line, "unknown variable '%s' in asm", p->name);
                if (p->kind == ASM_PIECE_ADDR) {
                    if (!v->is_global) fail(cg, p->line, "@%s is only valid for global/static variables in asm", p->name);
                    fprintf(cg->out, "g_%d", v->id);
                } else {
                    if (v->is_global) fprintf(cg->out, "[g_%d]", v->id);
                    else fprintf(cg->out, "[rbp-%d]", v->offset);
                }
            }
        }
        fputc('\n', cg->out);
    }
}

static void emit_store_got(CG *cg, Type t) {
    emit_store_mem(cg, t, "[rel __got_val]");
}

static void emit_address_var_reg(CG *cg, Var *v, const char *reg) {
    if (v->is_global) emit(cg, "    lea %s, [rel g_%d]", reg, v->id);
    else emit(cg, "    lea %s, [rbp-%d]", reg, v->offset);
}

static void emit_address_var(CG *cg, Var *v) {
    emit_address_var_reg(cg, v, "rax");
}

static void convert_value(CG *cg, Type from, Type to) {
    int ff = is_float_type(from);
    int tf = is_float_type(to);
    if (!ff && !tf) return;
    if (tf && !ff) {
        if (to.kind == TY_DOUBLE) emit(cg, "    cvtsi2sd xmm0, rax");
        else emit(cg, "    cvtsi2ss xmm0, rax");
    } else if (!tf && ff) {
        if (from.kind == TY_DOUBLE) emit(cg, "    cvttsd2si rax, xmm0");
        else emit(cg, "    cvttss2si rax, xmm0");
    } else if (tf && ff && from.kind != to.kind) {
        if (to.kind == TY_DOUBLE) emit(cg, "    cvtss2sd xmm0, xmm0");
        else emit(cg, "    cvtsd2ss xmm0, xmm0");
    }
}

static void emit_const(CG *cg, ConstVal *c) {
    if (c->is_str) {
        emit(cg, "    lea rax, [rel str_%d]", c->str_id);
        return;
    }
    if (c->is_float) {
        if (c->type.kind == TY_DOUBLE) {
            uint64_t bits;
            memcpy(&bits, &c->d, sizeof(bits));
            emit(cg, "    mov rax, 0x%llx", (unsigned long long)bits);
            emit(cg, "    movq xmm0, rax");
        } else {
            float f = (float)c->d;
            uint32_t bits;
            memcpy(&bits, &f, sizeof(bits));
            emit(cg, "    mov eax, 0x%x", bits);
            emit(cg, "    movd xmm0, eax");
        }
        return;
    }
    emit(cg, "    mov rax, %lld", c->i);
}

static Type gen_expr(CG *cg, Expr *e);
static void gen_stmt(CG *cg, Stmt *st);
static void gen_block(CG *cg, Block *b);
static void gen_addr(CG *cg, Expr *e);

static void gen_index_addr(CG *cg, Expr *e) {
    Type bt = e->base->type;
    Type elem = e->type;
    int esize = type_size(elem);
    if (bt.array_len > 0) {
        elem = bt;
        elem.array_len = 0;
        esize = type_size(elem);
    }
    if (e->base->kind == EX_IDENT) {
        Var *v = sym_find_var(cg->s, e->base->name);
        if (v && v->array_len > 0) emit_address_var(cg, v);
        else gen_expr(cg, e->base);
    } else {
        gen_expr(cg, e->base);
    }
    emit(cg, "    push rax");
    gen_expr(cg, e->index);
    if (esize > 1) emit(cg, "    imul rax, %d", esize);
    emit(cg, "    pop rcx");
    emit(cg, "    add rax, rcx");
}

static Type gen_binary(CG *cg, Expr *e) {
    if (e->op == TK_ANDAND || e->op == TK_OROR) {
        char *end = new_label(cg);
        char *short_l = new_label(cg);
        gen_expr(cg, e->left);
        emit(cg, "    cmp rax, 0");
        if (e->op == TK_ANDAND) emit(cg, "    je %s", short_l);
        else emit(cg, "    jne %s", short_l);
        gen_expr(cg, e->right);
        emit(cg, "    cmp rax, 0");
        if (e->op == TK_ANDAND) emit(cg, "    je %s", short_l);
        else emit(cg, "    jne %s", short_l);
        emit(cg, "    mov rax, %d", e->op == TK_ANDAND ? 1 : 0);
        emit(cg, "    jmp %s", end);
        emit(cg, "%s:", short_l);
        emit(cg, "    mov rax, %d", e->op == TK_ANDAND ? 0 : 1);
        emit(cg, "%s:", end);
        free(end);
        free(short_l);
        return e->type;
    }

    Type ft = e->aux;
    int use_float = is_float_type(ft) || is_float_type(e->left->type) || is_float_type(e->right->type);
    if (use_float) {
        if (!is_float_type(ft)) {
            ft = (e->left->type.kind == TY_DOUBLE || e->right->type.kind == TY_DOUBLE) ? (Type){ .kind = TY_DOUBLE } : (Type){ .kind = TY_FLOAT };
        }
        int dbl = ft.kind == TY_DOUBLE;
        gen_expr(cg, e->left);
        convert_value(cg, e->left->type, ft);
        emit(cg, "    sub rsp, 8");
        if (dbl) emit(cg, "    movsd qword [rsp], xmm0");
        else emit(cg, "    movss dword [rsp], xmm0");
        gen_expr(cg, e->right);
        convert_value(cg, e->right->type, ft);
        if (dbl) emit(cg, "    movsd xmm1, xmm0");
        else emit(cg, "    movaps xmm1, xmm0");
        if (dbl) emit(cg, "    movsd xmm0, qword [rsp]");
        else emit(cg, "    movss xmm0, dword [rsp]");
        emit(cg, "    add rsp, 8");
        const char *suf = dbl ? "sd" : "ss";
        switch (e->op) {
            case TK_PLUS: emit(cg, "    add%s xmm0, xmm1", suf); break;
            case TK_MINUS: emit(cg, "    sub%s xmm0, xmm1", suf); break;
            case TK_STAR: emit(cg, "    mul%s xmm0, xmm1", suf); break;
            case TK_SLASH: emit(cg, "    div%s xmm0, xmm1", suf); break;
            case TK_EQ:
            case TK_NE:
            case TK_LT:
            case TK_GT:
            case TK_LE:
            case TK_GE: {
                emit(cg, "    ucomi%s xmm0, xmm1", suf);
                if (e->op == TK_EQ) emit(cg, "    sete al");
                else if (e->op == TK_NE) emit(cg, "    setne al");
                else if (e->op == TK_LT) emit(cg, "    setb al");
                else if (e->op == TK_LE) emit(cg, "    setbe al");
                else if (e->op == TK_GT) emit(cg, "    seta al");
                else emit(cg, "    setae al");
                emit(cg, "    movzx rax, al");
                return e->type;
            }
            default:
                fail(cg, e->line, "unsupported float operator");
        }
        return e->type;
    }

    gen_expr(cg, e->left);
    emit(cg, "    push rax");
    gen_expr(cg, e->right);
    emit(cg, "    mov rcx, rax");
    emit(cg, "    pop rax");
    int uns = ft.is_unsigned;
    switch (e->op) {
        case TK_PLUS: emit(cg, "    add rax, rcx"); break;
        case TK_MINUS: emit(cg, "    sub rax, rcx"); break;
        case TK_STAR: emit(cg, "    imul rax, rcx"); break;
        case TK_SLASH:
            if (uns) {
                emit(cg, "    xor edx, edx");
                emit(cg, "    div rcx");
            } else {
                emit(cg, "    cqo");
                emit(cg, "    idiv rcx");
            }
            break;
        case TK_PERCENT:
            if (uns) {
                emit(cg, "    xor edx, edx");
                emit(cg, "    div rcx");
            } else {
                emit(cg, "    cqo");
                emit(cg, "    idiv rcx");
            }
            emit(cg, "    mov rax, rdx");
            break;
        case TK_AMP: emit(cg, "    and rax, rcx"); break;
        case TK_PIPE: emit(cg, "    or rax, rcx"); break;
        case TK_CARET: emit(cg, "    xor rax, rcx"); break;
        case TK_SHL: emit(cg, "    shl rax, cl"); break;
        case TK_SHR:
            if (uns) emit(cg, "    shr rax, cl");
            else emit(cg, "    sar rax, cl");
            break;
        case TK_EQ: emit(cg, "    cmp rax, rcx"); emit(cg, "    sete al"); emit(cg, "    movzx rax, al"); break;
        case TK_NE: emit(cg, "    cmp rax, rcx"); emit(cg, "    setne al"); emit(cg, "    movzx rax, al"); break;
        case TK_LT: emit(cg, "    cmp rax, rcx"); emit(cg, uns ? "    setb al" : "    setl al"); emit(cg, "    movzx rax, al"); break;
        case TK_GT: emit(cg, "    cmp rax, rcx"); emit(cg, uns ? "    seta al" : "    setg al"); emit(cg, "    movzx rax, al"); break;
        case TK_LE: emit(cg, "    cmp rax, rcx"); emit(cg, uns ? "    setbe al" : "    setle al"); emit(cg, "    movzx rax, al"); break;
        case TK_GE: emit(cg, "    cmp rax, rcx"); emit(cg, uns ? "    setae al" : "    setge al"); emit(cg, "    movzx rax, al"); break;
        default: fail(cg, e->line, "unsupported integer operator");
    }
    return e->type;
}

static void gen_stdout(CG *cg, Expr *arg) {
    if (!arg) return;
    Type t = arg->type;
    gen_expr(cg, arg);
    if (t.kind == TY_STRING) {
        emit(cg, "    mov rdi, rax");
        emit(cg, "    call __print_str");
        return;
    }
    if (t.kind == TY_CHAR) {
        emit(cg, "    mov rdi, rax");
        emit(cg, "    call __print_char");
        return;
    }
    if (is_float_type(t)) {
        convert_value(cg, t, (Type){ .kind = TY_LONG });
        emit(cg, "    call __print_i64");
        return;
    }
    int sz = type_size(t);
    if (t.kind == TY_ULTRA) sz = 8;
    if (is_signed_type(t)) {
        if (sz == 1) emit(cg, "    movsx rax, al");
        else if (sz == 2) emit(cg, "    movsx rax, ax");
        else if (sz == 4) emit(cg, "    movsxd rax, eax");
        emit(cg, "    call __print_i64");
    } else {
        if (sz == 1) emit(cg, "    movzx rax, al");
        else if (sz == 2) emit(cg, "    movzx rax, ax");
        else if (sz == 4) emit(cg, "    mov eax, eax");
        emit(cg, "    call __print_u64");
    }
}

static Type gen_call(CG *cg, Expr *e) {
    if (e->resolved) {
        Func *f = e->resolved;
        if (e->nargs != f->nparams) fail(cg, e->line, "argument count mismatch for '%s'", e->name);
        for (int i = 0; i < e->nargs; i++) {
            gen_expr(cg, e->args[i]);
            convert_value(cg, e->args[i]->type, f->params[i]);
            if (is_float_type(f->params[i])) emit(cg, "    movq rax, xmm0");
            emit(cg, "    push rax");
        }
        emit(cg, "    call %s", f->label);
        if (e->nargs > 0) emit(cg, "    add rsp, %d", e->nargs * 8);
        if (f->ret.kind != TY_VOID) emit_store_got(cg, f->ret);
        return e->type;
    }
    if (!strcmp(e->name, "stdout")) {
        for (int i = 0; i < e->nargs; i++) gen_stdout(cg, e->args[i]);
        return e->type;
    }
    if (!strcmp(e->name, "sizeof")) {
        long long sz = e->ival;
        if (sz <= 0 && e->nargs > 0) sz = type_size(e->args[0]->type);
        emit(cg, "    mov rax, %lld", sz);
        emit_store_got(cg, (Type){ .kind = TY_LONG });
        return e->type;
    }
    if (!strcmp(e->name, "alloc$")) {
        if (e->nargs < 1) fail(cg, e->line, "alloc$ requires a size");
        gen_expr(cg, e->args[0]);
        emit(cg, "    mov rdi, rax");
        emit(cg, "    call __alloc");
        emit_store_got(cg, e->type);
        return e->type;
    }
    if (!strcmp(e->name, "free$")) {
        if (e->nargs < 1) fail(cg, e->line, "free$ requires a pointer");
        gen_expr(cg, e->args[0]);
        emit(cg, "    mov rdi, rax");
        emit(cg, "    call __free");
        return e->type;
    }
    fail(cg, e->line, "unresolved call '%s'", e->name);
    return e->type;
}

static Type gen_expr(CG *cg, Expr *e) {
    ConstVal c;
    if (const_eval(cg->s, e, &c)) {
        emit_const(cg, &c);
        return e->type;
    }
    switch (e->kind) {
        case EX_IDENT: {
            if (!strcmp(e->name, "it")) {
                if (cg->it_expr) return gen_expr(cg, cg->it_expr);
                if (cg->it_mem_active) {
                    emit(cg, "    mov rax, qword [rel __tmp%d]", cg->it_addr_temp);
                    if (cg->it_type.kind != TY_STRUCT)
                        emit_load_mem(cg, cg->it_type, "[rax]");
                    return cg->it_type;
                }
            }
            Var *v = sym_find_var(cg->s, e->name);
            if (!v) fail(cg, e->line, "unknown variable '%s'", e->name);
            if (v->array_len > 0 && e->type.array_len > 0) {
                emit_address_var(cg, v);
                return e->type;
            }
            if (v->type.kind == TY_STRUCT) {
                emit_address_var(cg, v);
                return e->type;
            }
            emit_address_var(cg, v);
            emit_load_mem(cg, e->type, "[rax]");
            return e->type;
        }
        case EX_GOT:
            emit_load_mem(cg, e->type, "[rel __got_val]");
            return e->type;
        case EX_BINARY:
            return gen_binary(cg, e);
        case EX_UNARY: {
            gen_expr(cg, e->inner);
            if (e->op == TK_MINUS) {
                if (is_float_type(e->type)) {
                    if (e->type.kind == TY_DOUBLE) {
                        emit(cg, "    movq rax, xmm0");
                        emit(cg, "    mov rcx, 0x8000000000000000");
                        emit(cg, "    xor rax, rcx");
                        emit(cg, "    movq xmm0, rax");
                    } else {
                        emit(cg, "    movd eax, xmm0");
                        emit(cg, "    xor eax, 0x80000000");
                        emit(cg, "    movd xmm0, eax");
                    }
                } else {
                    emit(cg, "    neg rax");
                }
            } else if (e->op == TK_BANG) {
                emit(cg, "    cmp rax, 0");
                emit(cg, "    sete al");
                emit(cg, "    movzx rax, al");
            } else if (e->op == TK_TILDE) {
                emit(cg, "    not rax");
            }
            return e->type;
        }
        case EX_CAST:
            gen_expr(cg, e->inner);
            convert_value(cg, e->inner->type, e->type);
            return e->type;
        case EX_ADDR:
            gen_addr(cg, e->inner);
            return e->type;
        case EX_DEREF:
            gen_expr(cg, e->inner);
            if (e->type.kind == TY_STRUCT || e->type.array_len > 0) return e->type;
            emit_load_mem(cg, e->type, "[rax]");
            return e->type;
        case EX_INDEX:
            gen_index_addr(cg, e);
            if (e->type.kind == TY_STRUCT || e->type.array_len > 0) return e->type;
            emit_load_mem(cg, e->type, "[rax]");
            return e->type;
        case EX_FIELD:
            gen_addr(cg, e);
            if (e->type.kind == TY_STRUCT || e->type.array_len > 0) return e->type;
            emit_load_mem(cg, e->type, "[rax]");
            return e->type;
        case EX_CALL:
            return gen_call(cg, e);
        default:
            fail(cg, e->line, "cannot generate expression");
    }
    return e->type;
}

static void gen_addr(CG *cg, Expr *e) {
    if (e->kind == EX_IDENT) {
        if (!strcmp(e->name, "it") && cg->it_mem_active) {
            emit(cg, "    mov rax, qword [rel __tmp%d]", cg->it_addr_temp);
            return;
        }
        Var *v = sym_find_var(cg->s, e->name);
        if (!v) fail(cg, e->line, "unknown variable '%s'", e->name);
        emit_address_var(cg, v);
        return;
    }
    if (e->kind == EX_INDEX) {
        gen_index_addr(cg, e);
        return;
    }
    if (e->kind == EX_DEREF) {
        if (e->inner->kind == EX_IDENT && !strcmp(e->inner->name, "it") && cg->it_mem_active) {
            emit(cg, "    mov rax, qword [rel __tmp%d]", cg->it_addr_temp);
            return;
        }
        gen_expr(cg, e->inner);
        return;
    }
    if (e->kind == EX_FIELD) {
        gen_addr(cg, e->base);
        if (e->field_offset) emit(cg, "    add rax, %d", e->field_offset);
        return;
    }
    fail(cg, e->line, "invalid address-of target");
}

static void gen_store_struct(CG *cg, Type st, Expr *value);
static void gen_struct_init_block(CG *cg, Type st, Block *b);
static void gen_array_init_block(CG *cg, Type at, Block *b);

static void gen_copy_bytes(CG *cg, int size) {
    emit(cg, "    mov r8, rcx");
    emit(cg, "    mov rsi, rax");
    emit(cg, "    mov rdi, r8");
    emit(cg, "    mov rcx, %d", size);
    emit(cg, "    rep movsb");
}

static void gen_struct_zero(CG *cg, int size) {
    emit(cg, "    mov rcx, qword [rsp]");
    for (int i = 0; i < size; i++) emit(cg, "    mov byte [rcx + %d], 0", i);
}

static void gen_array_init_block(CG *cg, Type at, Block *b) {
    int n = at.array_len;
    Type elem = at;
    elem.array_len = 0;
    int esz = type_size(elem);
    for (int i = 0; i < n; i++) {
        emit(cg, "    mov rax, qword [rsp]");
        if (i * esz != 0) emit(cg, "    add rax, %d", i * esz);
        emit(cg, "    push rax");
        Stmt *ist = (b && i < b->n) ? b->stmts[i] : NULL;
        if (ist && ist->kind == ST_EXPR) {
            gen_expr(cg, ist->expr);
            convert_value(cg, ist->expr->type, elem);
            emit(cg, "    mov rcx, qword [rsp]");
            emit_store_mem(cg, elem, "[rcx]");
        } else if (ist && ist->kind == ST_TYPEBLOCK) {
            if (elem.kind == TY_STRUCT) gen_struct_init_block(cg, elem, ist->items);
            else if (elem.array_len > 0) gen_array_init_block(cg, elem, ist->items);
            else gen_struct_zero(cg, esz);
        } else {
            gen_struct_zero(cg, esz);
        }
        emit(cg, "    add rsp, 8");
    }
}

static void gen_struct_init_block(CG *cg, Type st, Block *b) {
    StructDef *sd = st.sdef;
    if (!sd || !b) {
        gen_struct_zero(cg, type_size(st));
        return;
    }
    for (int i = 0; i < sd->nfields; i++) {
        StructField *f = &sd->fields[i];
        Expr *item = NULL;
        Block *nested = NULL;
        if (i < b->n) {
            Stmt *ist = b->stmts[i];
            if (ist->kind == ST_EXPR) item = ist->expr;
            else if (ist->kind == ST_TYPEBLOCK) nested = ist->items;
        }
        Type ft = f->type;
        ft.array_len = f->array_len;
        emit(cg, "    mov rax, qword [rsp]");
        if (f->offset) emit(cg, "    add rax, %d", f->offset);
        emit(cg, "    push rax");
        if (nested) {
            if (ft.array_len > 0) gen_array_init_block(cg, ft, nested);
            else if (ft.kind == TY_STRUCT) gen_struct_init_block(cg, ft, nested);
            else gen_struct_zero(cg, type_size(ft));
        } else if (!item) {
            gen_struct_zero(cg, type_size(ft));
        } else if (ft.kind == TY_STRUCT && ft.array_len == 0) {
            gen_store_struct(cg, ft, item);
        } else {
            gen_expr(cg, item);
            convert_value(cg, item->type, ft);
            emit(cg, "    mov rcx, qword [rsp]");
            emit_store_mem(cg, ft, "[rcx]");
        }
        emit(cg, "    add rsp, 8");
    }
}

static void gen_store_struct(CG *cg, Type st, Expr *value) {
    int size = type_size(st);
    if (!value) {
        gen_struct_zero(cg, size);
        return;
    }
    if (value->kind == EX_GROUP || value->kind == EX_BLOCK) {
        gen_struct_init_block(cg, st, value->items);
        return;
    }
    gen_expr(cg, value);
    emit(cg, "    mov rcx, qword [rsp]");
    gen_copy_bytes(cg, size);
}

static void gen_var_store(CG *cg, Var *v, Expr *value) {
    if (v->array_len > 0 && value && (value->kind == EX_GROUP || value->kind == EX_BLOCK)) {
        Type at = v->type;
        at.array_len = v->array_len;
        emit_address_var(cg, v);
        emit(cg, "    push rax");
        gen_array_init_block(cg, at, value->items);
        emit(cg, "    add rsp, 8");
        return;
    }
    if (v->type.kind == TY_STRUCT) {
        emit_address_var(cg, v);
        emit(cg, "    push rax");
        gen_store_struct(cg, v->type, value);
        emit(cg, "    add rsp, 8");
        return;
    }
    emit_address_var(cg, v);
    emit(cg, "    push rax");
    gen_expr(cg, value);
    convert_value(cg, value->type, v->type);
    emit(cg, "    pop rcx");
    emit_store_mem(cg, v->type, "[rcx]");
}

static void gen_compound(CG *cg, Stmt *st) {
    Expr *t = st->target;
    Type stype = st->store_type;
    gen_addr(cg, t);
    emit(cg, "    push rax");
    if (is_float_type(stype)) {
        int dbl = stype.kind == TY_DOUBLE;
        emit_load_mem(cg, stype, "[rax]");
        emit(cg, "    sub rsp, 8");
        if (dbl) emit(cg, "    movsd qword [rsp], xmm0");
        else emit(cg, "    movss dword [rsp], xmm0");
        gen_expr(cg, st->value);
        convert_value(cg, st->value->type, stype);
        if (dbl) emit(cg, "    movsd xmm1, xmm0");
        else emit(cg, "    movaps xmm1, xmm0");
        if (dbl) emit(cg, "    movsd xmm0, qword [rsp]");
        else emit(cg, "    movss xmm0, dword [rsp]");
        emit(cg, "    add rsp, 8");
        const char *suf = dbl ? "sd" : "ss";
        switch (st->assign_op) {
            case TK_PLUSEQ: emit(cg, "    add%s xmm0, xmm1", suf); break;
            case TK_MINUSEQ: emit(cg, "    sub%s xmm0, xmm1", suf); break;
            case TK_STAREQ: emit(cg, "    mul%s xmm0, xmm1", suf); break;
            case TK_SLASHEQ: emit(cg, "    div%s xmm0, xmm1", suf); break;
            default: fail(cg, st->line, "unsupported compound float assignment");
        }
        emit(cg, "    pop rcx");
        emit_store_mem(cg, stype, "[rcx]");
        return;
    }
    emit_load_mem(cg, stype, "[rax]");
    emit(cg, "    push rax");
    gen_expr(cg, st->value);
    convert_value(cg, st->value->type, stype);
    emit(cg, "    mov rcx, rax");
    emit(cg, "    pop rax");
    int uns = stype.is_unsigned;
    int op = st->assign_op;
    if (op == TK_PLUSEQ) emit(cg, "    add rax, rcx");
    else if (op == TK_MINUSEQ) emit(cg, "    sub rax, rcx");
    else if (op == TK_STAREQ) emit(cg, "    imul rax, rcx");
    else if (op == TK_SLASHEQ) {
        if (uns) emit(cg, "    xor edx, edx\n    div rcx");
        else emit(cg, "    cqo\n    idiv rcx");
    } else if (op == TK_PERCENTEQ) {
        if (uns) emit(cg, "    xor edx, edx\n    div rcx");
        else emit(cg, "    cqo\n    idiv rcx");
        emit(cg, "    mov rax, rdx");
    } else {
        fail(cg, st->line, "unsupported compound assignment");
    }
    emit(cg, "    pop rcx");
    emit_store_mem(cg, stype, "[rcx]");
}

static void gen_assign(CG *cg, Stmt *st) {
    Expr *t = st->target;
    if (st->assign_op != TK_ASSIGN) {
        gen_compound(cg, st);
        return;
    }
    if (t->kind == EX_IDENT) {
        Var *v = sym_find_var(cg->s, t->name);
        if (!v) fail(cg, st->line, "unknown variable '%s'", t->name);
        if (v->type.kind == TY_STRUCT) {
            emit_address_var(cg, v);
            emit(cg, "    push rax");
            gen_store_struct(cg, v->type, st->value);
            emit(cg, "    add rsp, 8");
            return;
        }
        emit_address_var(cg, v);
        emit(cg, "    push rax");
        gen_expr(cg, st->value);
        convert_value(cg, st->value->type, v->type);
        emit(cg, "    pop rcx");
        emit_store_mem(cg, v->type, "[rcx]");
    } else {
        if (t->type.kind == TY_STRUCT) {
            gen_addr(cg, t);
            emit(cg, "    push rax");
            gen_store_struct(cg, t->type, st->value);
            emit(cg, "    add rsp, 8");
            return;
        }
        gen_addr(cg, t);
        emit(cg, "    push rax");
        gen_expr(cg, st->value);
        convert_value(cg, st->value->type, st->store_type);
        emit(cg, "    pop rcx");
        emit_store_mem(cg, st->store_type, "[rcx]");
    }
}

static void gen_if(CG *cg, Stmt *st) {
    char *end = new_label(cg);
    char *next = new_label(cg);
    gen_expr(cg, st->cond);
    emit(cg, "    cmp rax, 0");
    emit(cg, "    je %s", next);
    gen_block(cg, st->then_block);
    emit(cg, "    jmp %s", end);
    emit(cg, "%s:", next);
    free(next);
    for (int i = 0; i < st->elif_n; i++) {
        char *n2 = new_label(cg);
        gen_expr(cg, st->elif_conds[i]);
        emit(cg, "    cmp rax, 0");
        emit(cg, "    je %s", n2);
        gen_block(cg, st->elif_blocks[i]);
        emit(cg, "    jmp %s", end);
        emit(cg, "%s:", n2);
        free(n2);
    }
    if (st->else_block) gen_block(cg, st->else_block);
    emit(cg, "%s:", end);
    free(end);
}

static void gen_switch(CG *cg, Stmt *st) {
    int tmp = new_temp(cg);
    gen_expr(cg, st->expr);
    emit(cg, "    mov qword [rel __tmp%d], rax", tmp);
    char *end = new_label(cg);
    for (int i = 0; i < st->case_n; i++) {
        char *next = new_label(cg);
        gen_expr(cg, st->case_vals[i]);
        emit(cg, "    mov rcx, qword [rel __tmp%d]", tmp);
        emit(cg, "    cmp rax, rcx");
        emit(cg, "    jne %s", next);
        gen_block(cg, st->case_blocks[i]);
        emit(cg, "    jmp %s", end);
        emit(cg, "%s:", next);
        free(next);
    }
    if (st->else_block) gen_block(cg, st->else_block);
    emit(cg, "%s:", end);
    free(end);
}

static void gen_while(CG *cg, Stmt *st) {
    int tmp = new_temp(cg);
    emit(cg, "    mov qword [rel __tmp%d], 0", tmp);
    char *cond = new_label(cg);
    char *body = new_label(cg);
    char *end = new_label(cg);
    emit(cg, "    jmp %s", cond);
    emit(cg, "%s:", body);
    emit(cg, "    mov qword [rel __tmp%d], 1", tmp);
    LoopCtx lc = { .break_label = end, .cont_label = cond, .prev = cg->loops };
    cg->loops = &lc;
    gen_block(cg, st->body);
    cg->loops = lc.prev;
    emit(cg, "%s:", cond);
    gen_expr(cg, st->cond);
    emit(cg, "    cmp rax, 0");
    emit(cg, "    jne %s", body);
    emit(cg, "    cmp qword [rel __tmp%d], 0", tmp);
    emit(cg, "    jne %s", end);
    if (st->else_block) gen_block(cg, st->else_block);
    emit(cg, "%s:", end);
    free(cond);
    free(body);
    free(end);
}

static void gen_for(CG *cg, Stmt *st) {
    if (st->for_init) gen_stmt(cg, st->for_init);
    int tmp = new_temp(cg);
    emit(cg, "    mov qword [rel __tmp%d], 0", tmp);
    char *cond = new_label(cg);
    char *body = new_label(cg);
    char *cont = new_label(cg);
    char *end = new_label(cg);
    emit(cg, "    jmp %s", cond);
    emit(cg, "%s:", body);
    emit(cg, "    mov qword [rel __tmp%d], 1", tmp);
    LoopCtx lc = { .break_label = end, .cont_label = cont, .prev = cg->loops };
    cg->loops = &lc;
    gen_block(cg, st->body);
    cg->loops = lc.prev;
    emit(cg, "%s:", cont);
    if (st->for_step) gen_stmt(cg, st->for_step);
    emit(cg, "%s:", cond);
    if (st->cond) {
        gen_expr(cg, st->cond);
        emit(cg, "    cmp rax, 0");
        emit(cg, "    jne %s", body);
    } else {
        emit(cg, "    jmp %s", body);
    }
    emit(cg, "    cmp qword [rel __tmp%d], 0", tmp);
    emit(cg, "    jne %s", end);
    if (st->else_block) gen_block(cg, st->else_block);
    emit(cg, "%s:", end);
    free(cond);
    free(body);
    free(cont);
    free(end);
}

static void gen_foreach(CG *cg, Stmt *st) {
    Expr *save_it = cg->it_expr;
    int save_mem = cg->it_mem_active;
    int save_temp = cg->it_addr_temp;
    Type save_type = cg->it_type;
    char *end = new_label(cg);

    if (st->foreach_kind == FE_GROUP) {
        Group *g = st->group;
        if (!g) fail(cg, st->line, "foreach has no group");
        cg->it_mem_active = 0;
        int count = g->items ? g->items->n : 0;
        if (count == 0) {
            if (st->else_block) gen_block(cg, st->else_block);
        } else {
            for (int i = 0; i < count; i++) {
                Stmt *ist = g->items->stmts[i];
                if (ist->kind != ST_EXPR) continue;
                cg->it_expr = ist->expr;
                char *next = new_label(cg);
                LoopCtx lc = { .break_label = end, .cont_label = next, .prev = cg->loops };
                cg->loops = &lc;
                gen_block(cg, st->body);
                cg->loops = lc.prev;
                emit(cg, "%s:", next);
                free(next);
            }
        }
        goto done;
    }

    if (st->foreach_kind == FE_ARRAY) {
        int base = new_temp(cg), idx = new_temp(cg), ita = new_temp(cg);
        int n = st->elem_count;
        int esize = type_size(st->type);
        if (esize <= 0) esize = 1;
        gen_expr(cg, st->collection);
        emit(cg, "    mov qword [rel __tmp%d], rax", base);
        emit(cg, "    mov qword [rel __tmp%d], 0", idx);
        if (n <= 0) {
            if (st->else_block) gen_block(cg, st->else_block);
            goto done;
        }
        char *cond = new_label(cg), *body = new_label(cg), *cont = new_label(cg);
        emit(cg, "%s:", cond);
        emit(cg, "    mov rax, qword [rel __tmp%d]", idx);
        emit(cg, "    cmp rax, %d", n);
        emit(cg, "    jge %s", end);
        emit(cg, "%s:", body);
        emit(cg, "    mov rax, qword [rel __tmp%d]", idx);
        if (esize > 1) emit(cg, "    imul rax, %d", esize);
        emit(cg, "    add rax, qword [rel __tmp%d]", base);
        emit(cg, "    mov qword [rel __tmp%d], rax", ita);
        cg->it_expr = NULL;
        cg->it_mem_active = 1;
        cg->it_addr_temp = ita;
        cg->it_type = st->type;
        LoopCtx lc = { .break_label = end, .cont_label = cont, .prev = cg->loops };
        cg->loops = &lc;
        gen_block(cg, st->body);
        cg->loops = lc.prev;
        emit(cg, "%s:", cont);
        emit(cg, "    inc qword [rel __tmp%d]", idx);
        emit(cg, "    jmp %s", cond);
        (void)body;
        free(cond); free(body); free(cont);
        goto done;
    }

    if (st->foreach_kind == FE_STRING) {
        int ptr = new_temp(cg), ita = new_temp(cg);
        gen_expr(cg, st->collection);
        emit(cg, "    mov qword [rel __tmp%d], rax", ptr);
        emit(cg, "    cmp byte [rax], 0");
        emit(cg, "    jne %s_body", end);
        if (st->else_block) gen_block(cg, st->else_block);
        emit(cg, "    jmp %s", end);
        emit(cg, "%s_body:", end);
        cg->it_expr = NULL;
        cg->it_mem_active = 1;
        cg->it_addr_temp = ita;
        cg->it_type = st->type;
        char *cont = new_label(cg);
        emit(cg, "    mov rax, qword [rel __tmp%d]", ptr);
        emit(cg, "    mov qword [rel __tmp%d], rax", ita);
        LoopCtx lc = { .break_label = end, .cont_label = cont, .prev = cg->loops };
        cg->loops = &lc;
        gen_block(cg, st->body);
        cg->loops = lc.prev;
        emit(cg, "%s:", cont);
        emit(cg, "    inc qword [rel __tmp%d]", ptr);
        emit(cg, "    mov rax, qword [rel __tmp%d]", ptr);
        emit(cg, "    cmp byte [rax], 0");
        emit(cg, "    jne %s_body", end);
        free(cont);
        goto done;
    }

    if (st->foreach_kind == FE_RANGE) {
        int ptr = new_temp(cg), cnt = new_temp(cg), ita = new_temp(cg);
        int step = st->range_step > 0 ? st->range_step : 1;
        gen_expr(cg, st->range_ptr);
        emit(cg, "    mov qword [rel __tmp%d], rax", ptr);
        gen_expr(cg, st->range_count);
        emit(cg, "    mov qword [rel __tmp%d], rax", cnt);
        emit(cg, "    cmp qword [rel __tmp%d], 0", cnt);
        emit(cg, "    jg %s_body", end);
        if (st->else_block) gen_block(cg, st->else_block);
        emit(cg, "    jmp %s", end);
        emit(cg, "%s_body:", end);
        cg->it_expr = NULL;
        cg->it_mem_active = 1;
        cg->it_addr_temp = ita;
        cg->it_type = st->type;
        char *cont = new_label(cg);
        emit(cg, "    mov rax, qword [rel __tmp%d]", ptr);
        emit(cg, "    mov qword [rel __tmp%d], rax", ita);
        LoopCtx lc = { .break_label = end, .cont_label = cont, .prev = cg->loops };
        cg->loops = &lc;
        gen_block(cg, st->body);
        cg->loops = lc.prev;
        emit(cg, "%s:", cont);
        emit(cg, "    add qword [rel __tmp%d], %d", ptr, step);
        emit(cg, "    dec qword [rel __tmp%d]", cnt);
        emit(cg, "    jg %s_body", end);
        free(cont);
        goto done;
    }

done:
    emit(cg, "%s:", end);
    free(end);
    cg->it_expr = save_it;
    cg->it_mem_active = save_mem;
    cg->it_addr_temp = save_temp;
    cg->it_type = save_type;
}

static void gen_stmt(CG *cg, Stmt *st) {
    switch (st->kind) {
        case ST_VARDECL:
            if (st->var && st->var->is_global && !st->var->is_used) break;
            if (st->var && st->init && !st->var->in_rodata) gen_var_store(cg, st->var, st->init);
            break;
        case ST_ASSIGN:
            gen_assign(cg, st);
            break;
        case ST_EXPR:
            gen_expr(cg, st->expr);
            break;
        case ST_ASM:
            emit_asm_stmt(cg, st);
            break;
        case ST_IF:
            gen_if(cg, st);
            break;
        case ST_SWITCH:
            gen_switch(cg, st);
            break;
        case ST_WHILE:
            gen_while(cg, st);
            break;
        case ST_FOR:
            gen_for(cg, st);
            break;
        case ST_FOREACH:
            gen_foreach(cg, st);
            break;
        case ST_BREAK:
            if (!cg->loops) fail(cg, st->line, "break outside loop");
            emit(cg, "    jmp %s", cg->loops->break_label);
            break;
        case ST_CONTINUE:
            if (!cg->loops) fail(cg, st->line, "continue outside loop");
            emit(cg, "    jmp %s", cg->loops->cont_label);
            break;
        case ST_RETURN:
            if (!cg->func) fail(cg, st->line, "return outside function");
            if (st->value) {
                gen_expr(cg, st->value);
                convert_value(cg, st->value->type, cg->func->ret);
                if (cg->func->ret.kind != TY_VOID) emit_store_got(cg, cg->func->ret);
            }
            emit(cg, "    jmp %s", cg->end_label);
            break;
        default:
            break;
    }
}

static void gen_block(CG *cg, Block *b) {
    if (!b) return;
    for (int i = 0; i < b->n; i++) gen_stmt(cg, b->stmts[i]);
}

static void emit_data(CG *cg, Symtab *s) {
    emit(cg, "bits 64");
    emit(cg, "default rel");
    emit(cg, "section .rodata");
    for (int i = 0; i < s->nstrings; i++) {
        if (!s->strings[i].is_used) continue;
        fprintf(cg->out, "str_%d: db ", i);
        for (size_t j = 0; j < s->strings[i].len; j++) {
            if (j) fputc(',', cg->out);
            fprintf(cg->out, "%u", (unsigned char)s->strings[i].data[j]);
        }
        if (s->strings[i].len) fputc(',', cg->out);
        fprintf(cg->out, "0\n");
    }
    for (int i = 0; i < s->nglobals; i++) {
        Var *v = s->globals[i];
        if (!v->is_used) continue;
        if (!v->in_rodata) continue;
        emit(cg, "align 8");
        if (v->const_is_str) {
            emit(cg, "g_%d: dq str_%d", v->id, v->const_str_id);
            continue;
        }
        if (v->const_is_float) {
            if (v->const_type.kind == TY_DOUBLE) {
                uint64_t bits;
                memcpy(&bits, &v->const_d, sizeof(bits));
                emit(cg, "g_%d: dq 0x%llx", v->id, (unsigned long long)bits);
            } else {
                float f = (float)v->const_d;
                uint32_t bits;
                memcpy(&bits, &f, sizeof(bits));
                emit(cg, "g_%d: dd 0x%x", v->id, bits);
            }
            continue;
        }
        int sz = type_size(v->type);
        if (v->type.kind == TY_ULTRA) {
            emit(cg, "g_%d: dq %lld", v->id, v->const_i);
            emit(cg, "    dq 0");
        } else if (sz == 1) {
            emit(cg, "g_%d: db %lld", v->id, v->const_i);
        } else if (sz == 2) {
            emit(cg, "g_%d: dw %lld", v->id, v->const_i);
        } else if (sz == 4) {
            emit(cg, "g_%d: dd %lld", v->id, v->const_i);
        } else {
            emit(cg, "g_%d: dq %lld", v->id, v->const_i);
        }
    }
    emit(cg, "section .bss");
    emit(cg, "__got_val: resb 16");
    emit(cg, "__heap_head: resq 1");
    for (int i = 0; i < s->nglobals; i++) {
        Var *v = s->globals[i];
        if (!v->is_used) continue;
        if (v->in_rodata) continue;
        emit(cg, "g_%d: resb %d", v->id, v->size > 0 ? v->size : 1);
    }
    emit(cg, "section .text");
}

static void emit_helpers(CG *cg) {
    emit(cg, "__print_str:");
    emit(cg, "    mov rsi, rdi");
    emit(cg, "    xor rdx, rdx");
    emit(cg, "__ps_loop:");
    emit(cg, "    cmp byte [rsi+rdx], 0");
    emit(cg, "    je __ps_done");
    emit(cg, "    inc rdx");
    emit(cg, "    jmp __ps_loop");
    emit(cg, "__ps_done:");
    emit(cg, "    mov rax, 1");
    emit(cg, "    mov rdi, 1");
    emit(cg, "    syscall");
    emit(cg, "    ret");
    emit(cg, "");
    emit(cg, "__print_char:");
    emit(cg, "    sub rsp, 16");
    emit(cg, "    mov byte [rsp], dil");
    emit(cg, "    mov rax, 1");
    emit(cg, "    mov rdi, 1");
    emit(cg, "    mov rsi, rsp");
    emit(cg, "    mov rdx, 1");
    emit(cg, "    syscall");
    emit(cg, "    add rsp, 16");
    emit(cg, "    ret");
    emit(cg, "");
    emit(cg, "__print_u64:");
    emit(cg, "    push rbp");
    emit(cg, "    mov rbp, rsp");
    emit(cg, "    sub rsp, 40");
    emit(cg, "    lea rsi, [rbp-1]");
    emit(cg, "    xor rcx, rcx");
    emit(cg, "    mov r8, 10");
    emit(cg, "__pu_loop:");
    emit(cg, "    xor rdx, rdx");
    emit(cg, "    div r8");
    emit(cg, "    add dl, 48");
    emit(cg, "    dec rsi");
    emit(cg, "    mov byte [rsi], dl");
    emit(cg, "    inc rcx");
    emit(cg, "    test rax, rax");
    emit(cg, "    jnz __pu_loop");
    emit(cg, "    mov rdx, rcx");
    emit(cg, "    mov rax, 1");
    emit(cg, "    mov rdi, 1");
    emit(cg, "    syscall");
    emit(cg, "    leave");
    emit(cg, "    ret");
    emit(cg, "");
    emit(cg, "__print_i64:");
    emit(cg, "    test rax, rax");
    emit(cg, "    jns __print_u64");
    emit(cg, "    push rax");
    emit(cg, "    sub rsp, 8");
    emit(cg, "    mov byte [rsp], 45");
    emit(cg, "    mov rax, 1");
    emit(cg, "    mov rdi, 1");
    emit(cg, "    mov rsi, rsp");
    emit(cg, "    mov rdx, 1");
    emit(cg, "    syscall");
    emit(cg, "    add rsp, 8");
    emit(cg, "    pop rax");
    emit(cg, "    neg rax");
    emit(cg, "    jmp __print_u64");
    emit(cg, "");
    emit(cg, "__alloc:");
    emit(cg, "    push rbp");
    emit(cg, "    mov rbp, rsp");
    emit(cg, "    push rbx");
    emit(cg, "    push r12");
    emit(cg, "    push r13");
    emit(cg, "    push r14");
    emit(cg, "    push r15");
    emit(cg, "    mov r12, rdi");
    emit(cg, "    add r12, 15");
    emit(cg, "    and r12, -16");
    emit(cg, "    add r12, 32");
    emit(cg, "__alloc_retry:");
    emit(cg, "    xor r13, r13");
    emit(cg, "    mov r14, qword [rel __heap_head]");
    emit(cg, "__alloc_scan:");
    emit(cg, "    test r14, r14");
    emit(cg, "    jz __alloc_extend");
    emit(cg, "    cmp qword [r14], r12");
    emit(cg, "    jae __alloc_found");
    emit(cg, "    mov r13, r14");
    emit(cg, "    mov r14, qword [r14+8]");
    emit(cg, "    jmp __alloc_scan");
    emit(cg, "__alloc_found:");
    emit(cg, "    mov r15, qword [r14]");
    emit(cg, "    mov rax, r15");
    emit(cg, "    sub rax, r12");
    emit(cg, "    cmp rax, 48");
    emit(cg, "    jb __alloc_whole");
    emit(cg, "    lea rbx, [r14+r12]");
    emit(cg, "    mov qword [rbx], rax");
    emit(cg, "    mov rcx, qword [r14+8]");
    emit(cg, "    mov qword [rbx+8], rcx");
    emit(cg, "    mov qword [rbx+16], r13");
    emit(cg, "    test r13, r13");
    emit(cg, "    jnz __alloc_split_prev");
    emit(cg, "    mov qword [rel __heap_head], rbx");
    emit(cg, "    jmp __alloc_split_links");
    emit(cg, "__alloc_split_prev:");
    emit(cg, "    mov qword [r13+8], rbx");
    emit(cg, "__alloc_split_links:");
    emit(cg, "    test rcx, rcx");
    emit(cg, "    jz __alloc_split_nonext");
    emit(cg, "    mov qword [rcx+16], rbx");
    emit(cg, "__alloc_split_nonext:");
    emit(cg, "    mov qword [r14], r12");
    emit(cg, "    jmp __alloc_use_done");
    emit(cg, "__alloc_whole:");
    emit(cg, "    mov rcx, qword [r14+8]");
    emit(cg, "    test r13, r13");
    emit(cg, "    jnz __alloc_whole_prev");
    emit(cg, "    mov qword [rel __heap_head], rcx");
    emit(cg, "    jmp __alloc_whole_next");
    emit(cg, "__alloc_whole_prev:");
    emit(cg, "    mov qword [r13+8], rcx");
    emit(cg, "__alloc_whole_next:");
    emit(cg, "    test rcx, rcx");
    emit(cg, "    jz __alloc_use_done");
    emit(cg, "    mov qword [rcx+16], r13");
    emit(cg, "__alloc_use_done:");
    emit(cg, "    lea rax, [r14+32]");
    emit(cg, "    jmp __alloc_done");
    emit(cg, "__alloc_extend:");
    emit(cg, "    mov rsi, r12");
    emit(cg, "    add rsi, 4095");
    emit(cg, "    and rsi, -4096");
    emit(cg, "    cmp rsi, 1048576");
    emit(cg, "    jae __alloc_ext_size");
    emit(cg, "    mov rsi, 1048576");
    emit(cg, "__alloc_ext_size:");
    emit(cg, "    push rsi");
    emit(cg, "    xor rdi, rdi");
    emit(cg, "    mov rdx, 3");
    emit(cg, "    mov r10, 0x22");
    emit(cg, "    mov r8, -1");
    emit(cg, "    xor r9, r9");
    emit(cg, "    mov rax, 9");
    emit(cg, "    syscall");
    emit(cg, "    pop rsi");
    emit(cg, "    cmp rax, -4096");
    emit(cg, "    ja __alloc_fail");
    emit(cg, "    mov qword [rax], rsi");
    emit(cg, "    mov qword [rax+8], 0");
    emit(cg, "    mov qword [rax+16], 0");
    emit(cg, "    xor r13, r13");
    emit(cg, "    mov r14, qword [rel __heap_head]");
    emit(cg, "__alloc_ins_scan:");
    emit(cg, "    test r14, r14");
    emit(cg, "    jz __alloc_ins_here");
    emit(cg, "    cmp r14, rax");
    emit(cg, "    ja __alloc_ins_here");
    emit(cg, "    mov r13, r14");
    emit(cg, "    mov r14, qword [r14+8]");
    emit(cg, "    jmp __alloc_ins_scan");
    emit(cg, "__alloc_ins_here:");
    emit(cg, "    mov qword [rax+8], r14");
    emit(cg, "    mov qword [rax+16], r13");
    emit(cg, "    test r13, r13");
    emit(cg, "    jnz __alloc_ins_prev");
    emit(cg, "    mov qword [rel __heap_head], rax");
    emit(cg, "    jmp __alloc_ins_next");
    emit(cg, "__alloc_ins_prev:");
    emit(cg, "    mov qword [r13+8], rax");
    emit(cg, "__alloc_ins_next:");
    emit(cg, "    test r14, r14");
    emit(cg, "    jz __alloc_retry");
    emit(cg, "    mov qword [r14+16], rax");
    emit(cg, "    jmp __alloc_retry");
    emit(cg, "__alloc_fail:");
    emit(cg, "    xor eax, eax");
    emit(cg, "__alloc_done:");
    emit(cg, "    pop r15");
    emit(cg, "    pop r14");
    emit(cg, "    pop r13");
    emit(cg, "    pop r12");
    emit(cg, "    pop rbx");
    emit(cg, "    leave");
    emit(cg, "    ret");
    emit(cg, "");
    emit(cg, "__free:");
    emit(cg, "    push rbp");
    emit(cg, "    mov rbp, rsp");
    emit(cg, "    push rbx");
    emit(cg, "    push r12");
    emit(cg, "    push r13");
    emit(cg, "    push r14");
    emit(cg, "    push r15");
    emit(cg, "    test rdi, rdi");
    emit(cg, "    jz __free_done");
    emit(cg, "    lea rbx, [rdi-32]");
    emit(cg, "    xor r13, r13");
    emit(cg, "    mov r14, qword [rel __heap_head]");
    emit(cg, "__free_scan:");
    emit(cg, "    test r14, r14");
    emit(cg, "    jz __free_insert");
    emit(cg, "    cmp r14, rbx");
    emit(cg, "    jae __free_insert");
    emit(cg, "    mov r13, r14");
    emit(cg, "    mov r14, qword [r14+8]");
    emit(cg, "    jmp __free_scan");
    emit(cg, "__free_insert:");
    emit(cg, "    mov qword [rbx+8], r14");
    emit(cg, "    mov qword [rbx+16], r13");
    emit(cg, "    test r13, r13");
    emit(cg, "    jz __free_head");
    emit(cg, "    mov qword [r13+8], rbx");
    emit(cg, "    jmp __free_next");
    emit(cg, "__free_head:");
    emit(cg, "    mov qword [rel __heap_head], rbx");
    emit(cg, "__free_next:");
    emit(cg, "    test r14, r14");
    emit(cg, "    jz __free_coalesce");
    emit(cg, "    mov qword [r14+16], rbx");
    emit(cg, "__free_coalesce:");
    emit(cg, "    mov rax, qword [rbx]");
    emit(cg, "    lea rcx, [rbx+rax]");
    emit(cg, "    cmp rcx, r14");
    emit(cg, "    jne __free_try_prev");
    emit(cg, "    mov rdx, qword [r14]");
    emit(cg, "    add qword [rbx], rdx");
    emit(cg, "    mov rdx, qword [r14+8]");
    emit(cg, "    mov qword [rbx+8], rdx");
    emit(cg, "    test rdx, rdx");
    emit(cg, "    jz __free_try_prev");
    emit(cg, "    mov qword [rdx+16], rbx");
    emit(cg, "__free_try_prev:");
    emit(cg, "    test r13, r13");
    emit(cg, "    jz __free_done");
    emit(cg, "    mov rax, qword [r13]");
    emit(cg, "    lea rcx, [r13+rax]");
    emit(cg, "    cmp rcx, rbx");
    emit(cg, "    jne __free_done");
    emit(cg, "    mov rdx, qword [rbx]");
    emit(cg, "    add qword [r13], rdx");
    emit(cg, "    mov rdx, qword [rbx+8]");
    emit(cg, "    mov qword [r13+8], rdx");
    emit(cg, "    test rdx, rdx");
    emit(cg, "    jz __free_done");
    emit(cg, "    mov qword [rdx+16], r13");
    emit(cg, "__free_done:");
    emit(cg, "    pop r15");
    emit(cg, "    pop r14");
    emit(cg, "    pop r13");
    emit(cg, "    pop r12");
    emit(cg, "    pop rbx");
    emit(cg, "    leave");
    emit(cg, "    ret");
}

static void emit_function(CG *cg, Symtab *s, Func *f) {
    emit(cg, "%s:", f->label);
    emit(cg, "    push rbp");
    emit(cg, "    mov rbp, rsp");
    if (f->frame_size > 0) emit(cg, "    sub rsp, %d", f->frame_size);
    for (int i = 0; i < f->nparams; i++) {
        int slot = 16 + (f->nparams - 1 - i) * 8;
        Var *lv = f->locals[i];
        if (f->params[i].kind == TY_STRUCT) {
            emit(cg, "    mov rsi, qword [rbp+%d]", slot);
            emit(cg, "    lea rdi, [rbp-%d]", lv->offset);
            emit(cg, "    mov rcx, %d", type_size(f->params[i]));
            emit(cg, "    rep movsb");
        } else {
            emit(cg, "    mov rax, qword [rbp+%d]", slot);
            if (is_float_type(f->params[i])) emit(cg, "    movq xmm0, rax");
            char mem[64];
            snprintf(mem, sizeof(mem), "[rbp-%d]", lv->offset);
            emit_store_mem(cg, f->params[i], mem);
        }
    }
    Func *save_func = cg->func;
    const char *save_end = cg->end_label;
    Expr *save_it = cg->it_expr;
    int save_mem = cg->it_mem_active;
    Func *save_cur = s->current_func;
    cg->func = f;
    cg->end_label = f->end_label;
    cg->it_expr = NULL;
    cg->it_mem_active = 0;
    s->current_func = f;
    gen_block(cg, f->body);
    s->current_func = save_cur;
    cg->func = save_func;
    cg->end_label = save_end;
    cg->it_expr = save_it;
    cg->it_mem_active = save_mem;
    emit(cg, "%s:", f->end_label);
    emit(cg, "    leave");
    emit(cg, "    ret");
    emit(cg, "");
}

int codegen_program(Symtab *s, Block *top, const char *asm_path) {
    FILE *out = fopen(asm_path, "w");
    if (!out) {
        fprintf(stderr, "cannot write '%s'\n", asm_path);
        return 0;
    }
    CG cg;
    memset(&cg, 0, sizeof(cg));
    cg.out = out;
    cg.s = s;
    cg.label_seq = 1;

    emit_data(&cg, s);
    emit(&cg, "global _start");
    emit(&cg, "_start:");
    emit(&cg, "    push rbp");
    emit(&cg, "    mov rbp, rsp");
    s->current_func = NULL;
    gen_block(&cg, top);
    emit(&cg, "    mov rax, 60");
    emit(&cg, "    xor rdi, rdi");
    emit(&cg, "    syscall");
    emit(&cg, "");

    for (int i = 0; i < s->nfuncs; i++) {
        if (s->funcs[i]->is_used) emit_function(&cg, s, s->funcs[i]);
    }

    emit_helpers(&cg);

    emit(&cg, "section .bss");
    for (int i = 0; i < cg.temp_count; i++) emit(&cg, "__tmp%d: resq 1", i);

    fclose(out);
    return 1;
}
