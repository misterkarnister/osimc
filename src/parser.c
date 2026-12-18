#define _XOPEN_SOURCE 700
#include "parser.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Parser {
    Lexer lx;
    Token cur;
    Token nxt;
    const char *filename;
    char *dir;
    int depth;
    Expr **pending;
    int npending;
    int pending_cap;
} Parser;

static void die(const char *filename, int line, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "%s:%d: error: ", filename, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static void *xcalloc(size_t n, size_t s) {
    void *p = calloc(n ? n : 1, s ? s : 1);
    if (!p) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    return p;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = xmalloc(n + 1);
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static char *xstrdup(const char *s) {
    return xstrndup(s, strlen(s));
}

static TypeKind type_keyword_kind(const char *s);

static char **g_type_names;
static int g_ntypes;
static int g_captypes;
static char **g_included_paths;
static int g_nincluded_paths;
static int g_capincluded_paths;

static char *normalize_path(const char *path) {
    char resolved[4096];
    if (realpath(path, resolved)) return xstrdup(resolved);
    return xstrdup(path);
}

static int include_was_seen(const char *path) {
    for (int i = 0; i < g_nincluded_paths; i++) {
        if (!strcmp(g_included_paths[i], path)) return 1;
    }
    if (g_nincluded_paths == g_capincluded_paths) {
        g_capincluded_paths = g_capincluded_paths ? g_capincluded_paths * 2 : 8;
        g_included_paths = realloc(g_included_paths, sizeof(char *) * (size_t)g_capincluded_paths);
        if (!g_included_paths) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    g_included_paths[g_nincluded_paths++] = xstrdup(path);
    return 0;
}

static void register_type_name(const char *name) {
    for (int i = 0; i < g_ntypes; i++) {
        if (!strcmp(g_type_names[i], name)) return;
    }
    if (g_ntypes == g_captypes) {
        g_captypes = g_captypes ? g_captypes * 2 : 8;
        g_type_names = realloc(g_type_names, sizeof(char *) * (size_t)g_captypes);
        if (!g_type_names) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    g_type_names[g_ntypes++] = xstrdup(name);
}

static char *strip_zone_suffix(const char *name, int *zone2) {
    size_t n = strlen(name);
    char *r = xstrdup(name);
    *zone2 = 0;
    if (n > 0 && r[n - 1] == '$') {
        r[n - 1] = '\0';
        *zone2 = 1;
    }
    return r;
}

static int name_is_type_name(const char *name) {
    int z2 = 0;
    char *base = strip_zone_suffix(name, &z2);
    (void)z2;
    int ok = type_keyword_kind(base) != TY_UNKNOWN;
    for (int i = 0; !ok && i < g_ntypes; i++) {
        if (!strcmp(g_type_names[i], base)) ok = 1;
    }
    free(base);
    return ok;
}

static int token_is_type_name(Token t) {
    if (t.kind != TK_IDENT) return 0;
    char *name = xstrndup(t.start, t.len);
    int ok = name_is_type_name(name);
    free(name);
    return ok;
}

void block_add(Block *b, Stmt *s) {
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 8;
        b->stmts = realloc(b->stmts, sizeof(Stmt *) * (size_t)b->cap);
        if (!b->stmts) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    b->stmts[b->n++] = s;
}

Stmt *stmt_new(StmtKind kind, int line) {
    Stmt *s = xcalloc(1, sizeof(Stmt));
    s->kind = kind;
    s->line = line;
    return s;
}

Expr *expr_new(ExprKind kind, int line) {
    Expr *e = xcalloc(1, sizeof(Expr));
    e->kind = kind;
    e->line = line;
    e->type.kind = TY_UNKNOWN;
    e->aux.kind = TY_UNKNOWN;
    return e;
}

static Block *block_new(void) {
    return xcalloc(1, sizeof(Block));
}

void block_free(Block *b) {
    if (!b) return;
    free(b->stmts);
    free(b);
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open '%s': %s\n", path, strerror(errno));
        exit(1);
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        fprintf(stderr, "cannot seek '%s'\n", path);
        exit(1);
    }
    long n = ftell(f);
    if (n < 0) n = 0;
    rewind(f);
    char *buf = xmalloc((size_t)n + 1);
    size_t got = fread(buf, 1, (size_t)n, f);
    buf[got] = '\0';
    fclose(f);
    return buf;
}

static char *dir_of(const char *path) {
    const char *slash = strrchr(path, '/');
    if (!slash) return xstrdup(".");
    if (slash == path) return xstrdup("/");
    return xstrndup(path, (size_t)(slash - path));
}

static char *join_path(const char *dir, const char *path) {
    if (path[0] == '/') return xstrdup(path);
    size_t a = strlen(dir);
    size_t b = strlen(path);
    char *r = xmalloc(a + b + 2);
    memcpy(r, dir, a);
    r[a] = '/';
    memcpy(r + a + 1, path, b);
    r[a + b + 1] = '\0';
    return r;
}

static void padvance(Parser *p) {
    p->cur = p->nxt;
    p->nxt = lexer_next(&p->lx);
}

static void pinit(Parser *p, const char *source, const char *filename, int depth) {
    memset(p, 0, sizeof(*p));
    lexer_init(&p->lx, source);
    p->filename = filename;
    p->dir = dir_of(filename);
    p->depth = depth;
    p->cur = lexer_next(&p->lx);
    p->nxt = lexer_next(&p->lx);
}

static void pskip_nl(Parser *p) {
    while (p->cur.kind == TK_NEWLINE || p->cur.kind == TK_SEMICOLON) padvance(p);
}

static int pcheck(Parser *p, TokenKind k) {
    return p->cur.kind == k;
}

static Token pexpect(Parser *p, TokenKind k, const char *what) {
    if (p->cur.kind != k) {
        die(p->filename, p->cur.line, "expected %s", what);
    }
    Token t = p->cur;
    padvance(p);
    return t;
}

static char *pexpect_ident(Parser *p) {
    Token t = pexpect(p, TK_IDENT, "identifier");
    return xstrndup(t.start, t.len);
}

static int paccept(Parser *p, TokenKind k) {
    if (p->cur.kind == k) {
        padvance(p);
        return 1;
    }
    return 0;
}

static int is_type_keyword(Token t) {
    static const char *words[] = {
        "void", "byte", "short", "int", "long", "ultra", "float", "double",
        "char", "bool", "bits", "ptr", "string", "enum", NULL
    };
    for (int i = 0; words[i]; i++) {
        if (token_is(t, words[i])) return 1;
    }
    return 0;
}

static TypeKind type_keyword_kind(const char *s) {
    if (!strcmp(s, "void")) return TY_VOID;
    if (!strcmp(s, "byte")) return TY_BYTE;
    if (!strcmp(s, "short")) return TY_SHORT;
    if (!strcmp(s, "int")) return TY_INT;
    if (!strcmp(s, "long")) return TY_LONG;
    if (!strcmp(s, "ultra")) return TY_ULTRA;
    if (!strcmp(s, "float")) return TY_FLOAT;
    if (!strcmp(s, "double")) return TY_DOUBLE;
    if (!strcmp(s, "char")) return TY_CHAR;
    if (!strcmp(s, "bool")) return TY_BOOL;
    if (!strcmp(s, "bits")) return TY_BITS;
    if (!strcmp(s, "ptr")) return TY_PTR;
    if (!strcmp(s, "string")) return TY_STRING;
    if (!strcmp(s, "enum")) return TY_ENUM;
    return TY_UNKNOWN;
}

static Type parse_type(Parser *p) {
    Type t;
    memset(&t, 0, sizeof(t));
    if (p->cur.kind != TK_IDENT) {
        die(p->filename, p->cur.line, "expected type");
    }
    char *raw = xstrndup(p->cur.start, p->cur.len);
    int z2 = 0;
    char *name = strip_zone_suffix(raw, &z2);
    free(raw);
    TypeKind kw = type_keyword_kind(name);
    if (kw != TY_UNKNOWN) {
        t.kind = kw;
        if (t.kind == TY_PTR || t.kind == TY_STRING) t.is_zone2 = z2;
        free(name);
    } else {
        t.kind = TY_ENUM;
        t.name = name;
    }
    padvance(p);
    if (pcheck(p, TK_PLUS)) {
        t.is_unsigned = 1;
        padvance(p);
    }
    return t;
}

static Expr *parse_expr(Parser *p);
static Block *parse_group_body(Parser *p);

static void pending_push(Parser *p, Expr *e) {
    if (p->npending == p->pending_cap) {
        p->pending_cap = p->pending_cap ? p->pending_cap * 2 : 4;
        p->pending = realloc(p->pending, sizeof(Expr *) * (size_t)p->pending_cap);
        if (!p->pending) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
    }
    p->pending[p->npending++] = e;
}

static void pending_clear(Parser *p) {
    p->npending = 0;
}

static char *unescape(const char *s, size_t n) {
    char *out = xmalloc(n + 1);
    size_t j = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\\' && i + 1 < n) {
            i++;
            switch (s[i]) {
                case 'n': out[j++] = '\n'; break;
                case 'r': out[j++] = '\r'; break;
                case 't': out[j++] = '\t'; break;
                case '0': out[j++] = '\0'; break;
                case '\\': out[j++] = '\\'; break;
                case '"': out[j++] = '"'; break;
                case '\'': out[j++] = '\''; break;
                default: out[j++] = s[i]; break;
            }
        } else {
            out[j++] = c;
        }
    }
    out[j] = '\0';
    return out;
}

static char *concat_strings(const char *a, size_t an, const char *b, size_t bn, size_t *outn) {
    char *r = xmalloc(an + bn + 1);
    if (an) memcpy(r, a, an);
    if (bn) memcpy(r + an, b, bn);
    r[an + bn] = '\0';
    *outn = an + bn;
    return r;
}

static int is_lvalue_expr(Expr *e) {
    return e && (e->kind == EX_IDENT || e->kind == EX_INDEX ||
                 e->kind == EX_DEREF || e->kind == EX_FIELD);
}

static Stmt *parse_statement(Parser *p, Block *blk);

static int assign_op_of(TokenKind k) {
    switch (k) {
        case TK_ASSIGN:
        case TK_PLUSEQ:
        case TK_MINUSEQ:
        case TK_STAREQ:
        case TK_SLASHEQ:
        case TK_PERCENTEQ:
            return k;
        default:
            return 0;
    }
}

static Stmt *make_assign(int line, Expr *target, Expr *value, int op) {
    Stmt *s = stmt_new(ST_ASSIGN, line);
    s->target = target;
    s->value = value;
    s->assign_op = op ? op : TK_ASSIGN;
    return s;
}

static Stmt *parse_group_item(Parser *p) {
    pskip_nl(p);
    int line = p->cur.line;
    if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) return NULL;
    if (pcheck(p, TK_LBRACE)) {
        Block *nb = parse_group_body(p);
        Stmt *s = stmt_new(ST_TYPEBLOCK, line);
        s->items = nb;
        return s;
    }
    int is_ro = 0;
    if (token_is(p->cur, "ro")) {
        is_ro = 1;
        padvance(p);
    }
    if (is_type_keyword(p->cur) || (p->cur.kind == TK_IDENT && p->nxt.kind == TK_IDENT)) {
        Type t = parse_type(p);
        if (p->cur.kind == TK_IDENT) {
            char *name = pexpect_ident(p);
            Expr *arr = NULL;
            if (paccept(p, TK_LBRACKET)) {
                arr = parse_expr(p);
                pexpect(p, TK_RBRACKET, "]");
            }
            Expr *init = NULL;
            if (paccept(p, TK_ASSIGN)) init = parse_expr(p);
            Stmt *s = stmt_new(ST_VARDECL, line);
            s->type = t;
            s->name = name;
            s->array_size = arr;
            s->init = init;
            s->is_ro = is_ro;
            return s;
        }
        if (is_ro) die(p->filename, line, "ro requires a variable declaration");
        Stmt *s = stmt_new(ST_TYPE, line);
        s->type = t;
        return s;
    }
    if (is_ro) die(p->filename, line, "ro requires a type and name");
    Expr *e = parse_expr(p);
    int aop = assign_op_of(p->cur.kind);
    if (aop) {
        padvance(p);
        Expr *v = parse_expr(p);
        if (!is_lvalue_expr(e)) die(p->filename, line, "invalid assignment target");
        return make_assign(line, e, v, aop);
    }
    Stmt *s = stmt_new(ST_EXPR, line);
    s->expr = e;
    return s;
}

static Block *parse_group_body(Parser *p) {
    pexpect(p, TK_LBRACE, "{");
    Block *b = block_new();
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        Stmt *s = parse_group_item(p);
        if (!s) break;
        block_add(b, s);
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    return b;
}

static Type type_from_group_item(Stmt *s) {
    Type t;
    memset(&t, 0, sizeof(t));
    if (!s) return t;
    if (s->kind == ST_TYPE) return s->type;
    if (s->kind == ST_TYPEBLOCK) {
        t.kind = TY_TUPLE;
        t.nelem = s->items ? s->items->n : 0;
        t.elems = xcalloc((size_t)t.nelem, sizeof(Type *));
        for (int i = 0; i < t.nelem; i++) {
            Type *et = xmalloc(sizeof(Type));
            *et = type_from_group_item(s->items->stmts[i]);
            t.elems[i] = et;
        }
        return t;
    }
    if (s->kind == ST_EXPR && s->expr && s->expr->kind == EX_IDENT) {
        t.kind = TY_ENUM;
        t.name = xstrdup(s->expr->name);
        return t;
    }
    if (s->kind == ST_VARDECL) return s->type;
    return t;
}

static Expr *parse_primary(Parser *p) {
    int line = p->cur.line;
    if (pcheck(p, TK_INT)) {
        Token t = p->cur;
        char *tmp = xstrndup(t.start, t.len);
        Expr *e = expr_new(EX_INT, line);
        e->ival = strtoll(tmp, NULL, 0);
        free(tmp);
        padvance(p);
        return e;
    }
    if (pcheck(p, TK_FLOAT)) {
        Token t = p->cur;
        char *tmp = xstrndup(t.start, t.len);
        Expr *e = expr_new(EX_FLOAT, line);
        e->fval = strtod(tmp, NULL);
        free(tmp);
        padvance(p);
        return e;
    }
    if (pcheck(p, TK_CHAR)) {
        Token t = p->cur;
        char *u = unescape(t.start, t.len);
        Expr *e = expr_new(EX_CHAR, line);
        e->ival = (unsigned char)u[0];
        free(u);
        padvance(p);
        return e;
    }
    if (pcheck(p, TK_STRING)) {
        Token t = p->cur;
        Expr *e = expr_new(EX_STRING, line);
        e->sval = unescape(t.start, t.len);
        e->slen = strlen(e->sval);
        e->str_id = -1;
        padvance(p);
        return e;
    }
    if (pcheck(p, TK_BITS)) {
        Token t = p->cur;
        Expr *e = expr_new(EX_BITS, line);
        long long v = 0;
        for (size_t i = 0; i < t.len; i++) {
            if (t.start[i] == '0' || t.start[i] == '1') v = (v << 1) | (t.start[i] - '0');
        }
        e->ival = v;
        padvance(p);
        return e;
    }
    if (pcheck(p, TK_LPAREN)) {
        if (p->nxt.kind == TK_IDENT && token_is_type_name(p->nxt)) {
            Lexer save_lx = p->lx;
            Token save_cur = p->cur;
            Token save_nxt = p->nxt;
            padvance(p);
            Type t = parse_type(p);
            if (paccept(p, TK_RPAREN)) {
                Expr *inner = parse_expr(p);
                Expr *e = expr_new(EX_CAST, line);
                e->type = t;
                e->inner = inner;
                return e;
            }
            p->lx = save_lx;
            p->cur = save_cur;
            p->nxt = save_nxt;
        }
        padvance(p);
        Expr *e = parse_expr(p);
        pexpect(p, TK_RPAREN, ")");
        return e;
    }
    if (pcheck(p, TK_LBRACE)) {
        Block *b = parse_group_body(p);
        Expr *e = expr_new(EX_GROUP, line);
        e->items = b;
        e->group_id = -1;
        e->single = (b->n == 1 && b->stmts[0]->kind == ST_EXPR);
        return e;
    }
    if (pcheck(p, TK_IDENT)) {
        Token t = p->cur;
        char *name = xstrndup(t.start, t.len);
        padvance(p);
        if (token_is(t, "true") || token_is(t, "false")) {
            Expr *e = expr_new(EX_BOOL, line);
            e->ival = token_is(t, "true") ? 1 : 0;
            free(name);
            return e;
        }
        if (token_is(t, "got")) {
            free(name);
            return expr_new(EX_GOT, line);
        }
        Expr *e = expr_new(EX_IDENT, line);
        e->name = name;
        return e;
    }
    die(p->filename, line, "unexpected token in expression");
    return NULL;
}

static Expr *parse_postfix(Parser *p) {
    Expr *e = parse_primary(p);
    for (;;) {
        if (paccept(p, TK_LBRACKET)) {
            Expr *idx = parse_expr(p);
            pexpect(p, TK_RBRACKET, "]");
            Expr *n = expr_new(EX_INDEX, e->line);
            n->base = e;
            n->index = idx;
            e = n;
        } else if (paccept(p, TK_LPAREN)) {
            pexpect(p, TK_RPAREN, ")");
            if (e->kind != EX_IDENT) {
                die(p->filename, e->line, "only named functions can be called");
            }
            Expr *n = expr_new(EX_CALL, e->line);
            n->name = e->name;
            e->name = NULL;
            e = n;
        } else if (paccept(p, TK_DOT)) {
            char *field = pexpect_ident(p);
            Expr *n = expr_new(EX_FIELD, e->line);
            n->base = e;
            n->name = field;
            e = n;
        } else {
            break;
        }
    }
    return e;
}

static int unary_op(TokenKind k) {
    switch (k) {
        case TK_MINUS:
        case TK_PLUS:
        case TK_BANG:
        case TK_TILDE:
        case TK_AT:
        case TK_ARROW:
            return 1;
        default:
            return 0;
    }
}

static Expr *parse_unary(Parser *p) {
    if (unary_op(p->cur.kind)) {
        TokenKind op = p->cur.kind;
        int line = p->cur.line;
        padvance(p);
        Expr *inner = parse_unary(p);
        ExprKind k = EX_UNARY;
        if (op == TK_AT) k = EX_ADDR;
        else if (op == TK_ARROW) k = EX_DEREF;
        Expr *e = expr_new(k, line);
        e->op = op;
        e->inner = inner;
        return e;
    }
    return parse_postfix(p);
}

static int binary_prec(TokenKind k) {
    switch (k) {
        case TK_OROR: return 1;
        case TK_ANDAND: return 2;
        case TK_PIPE: return 3;
        case TK_CARET: return 4;
        case TK_AMP: return 5;
        case TK_EQ:
        case TK_NE: return 6;
        case TK_LT:
        case TK_GT:
        case TK_LE:
        case TK_GE: return 7;
        case TK_SHL:
        case TK_SHR: return 8;
        case TK_PLUS:
        case TK_MINUS: return 9;
        case TK_STAR:
        case TK_SLASH:
        case TK_PERCENT: return 10;
        default: return 0;
    }
}

static Expr *parse_binary(Parser *p, int min_prec) {
    Expr *left = parse_unary(p);
    for (;;) {
        int prec = binary_prec(p->cur.kind);
        if (prec == 0 || prec < min_prec) break;
        TokenKind op = p->cur.kind;
        int line = p->cur.line;
        padvance(p);
        Expr *right = parse_binary(p, prec + 1);
        Expr *e = expr_new(EX_BINARY, line);
        e->op = op;
        e->left = left;
        e->right = right;
        left = e;
    }
    return left;
}

static Expr *parse_expr(Parser *p) {
    return parse_binary(p, 1);
}

static void parse_colon(Parser *p) {
    int line = p->cur.line;
    pexpect(p, TK_COLON, ":");
    Expr *e;
    if (pcheck(p, TK_LBRACE)) {
        Block *b = parse_group_body(p);
        e = expr_new(EX_BLOCK, line);
        e->items = b;
        e->group_id = -1;
    } else {
        e = parse_expr(p);
    }
    if (e->kind == EX_STRING) {
        for (;;) {
            pskip_nl(p);
            if (!pcheck(p, TK_STRING)) break;
            Token t = p->cur;
            char *u = unescape(t.start, t.len);
            size_t un = strlen(u);
            size_t nn = 0;
            char *joined = concat_strings(e->sval, e->slen, u, un, &nn);
            free(u);
            free(e->sval);
            e->sval = joined;
            e->slen = nn;
            padvance(p);
        }
    }
    pending_push(p, e);
}

static Stmt *parse_block(Parser *p) {
    pexpect(p, TK_LBRACE, "{");
    Block *b = block_new();
    for (;;) {
        pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        Stmt *s = parse_statement(p, b);
        if (s) block_add(b, s);
    }
    pexpect(p, TK_RBRACE, "}");
    Stmt *s = stmt_new(ST_EMPTY, p->cur.line);
    s->items = b;
    return s;
}

static Stmt *parse_vardecl(Parser *p) {
    int line = p->cur.line;
    int is_ro = 0;
    if (token_is(p->cur, "ro")) {
        is_ro = 1;
        padvance(p);
    }
    Type t = parse_type(p);
    char *name = pexpect_ident(p);
    Expr *arr = NULL;
    if (paccept(p, TK_LBRACKET)) {
        arr = parse_expr(p);
        pexpect(p, TK_RBRACKET, "]");
    }
    Expr *init = NULL;
    if (paccept(p, TK_ASSIGN)) init = parse_expr(p);
    Stmt *s = stmt_new(ST_VARDECL, line);
    s->type = t;
    s->name = name;
    s->array_size = arr;
    s->init = init;
    s->is_ro = is_ro;
    return s;
}

static Stmt *parse_struct(Parser *p) {
    int line = p->cur.line;
    padvance(p);
    char *name = pexpect_ident(p);
    pexpect(p, TK_LBRACE, "{");
    StructField *fields = NULL;
    int n = 0, cap = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        Type ft = parse_type(p);
        char *fn = pexpect_ident(p);
        Expr *arr = NULL;
        if (paccept(p, TK_LBRACKET)) {
            arr = parse_expr(p);
            pexpect(p, TK_RBRACKET, "]");
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            fields = realloc(fields, sizeof(StructField) * (size_t)cap);
            if (!fields) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        memset(&fields[n], 0, sizeof(fields[n]));
        fields[n].name = fn;
        fields[n].type = ft;
        fields[n].array_size = arr;
        n++;
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    register_type_name(name);
    Stmt *s = stmt_new(ST_STRUCT, line);
    s->name = name;
    s->fields = fields;
    s->field_n = n;
    return s;
}

static Stmt *parse_named_group(Parser *p) {
    int line = p->cur.line;
    char *name = pexpect_ident(p);
    Block *items = parse_group_body(p);
    Stmt *s = stmt_new(ST_GROUP, line);
    s->name = name;
    s->items = items;
    return s;
}

static Stmt *parse_enum(Parser *p) {
    int line = p->cur.line;
    padvance(p);
    char *name = pexpect_ident(p);
    pexpect(p, TK_LBRACE, "{");
    EnumEntry *entries = NULL;
    int n = 0, cap = 0;
    long long next = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        char *en = pexpect_ident(p);
        Expr *val = NULL;
        long long iv = next;
        if (paccept(p, TK_ARROW)) {
            val = parse_expr(p);
            if (val->kind == EX_INT) iv = val->ival;
            else if (val->kind == EX_CHAR) iv = val->ival;
            else { /* resolved later if it is an enum name */ }
        }
        next = iv + 1;
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            entries = realloc(entries, sizeof(EnumEntry) * (size_t)cap);
            if (!entries) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        entries[n].name = en;
        entries[n].value = val;
        entries[n].ival = iv;
        n++;
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    register_type_name(name);
    Stmt *s = stmt_new(ST_ENUM, line);
    s->name = name;
    s->enum_entries = entries;
    s->enum_n = n;
    return s;
}

static Stmt *parse_map(Parser *p) {
    int line = p->cur.line;
    Type key_type;
    Type value_type;
    memset(&key_type, 0, sizeof(key_type));
    memset(&value_type, 0, sizeof(value_type));
    if (p->npending != 1 || p->pending[0]->kind != EX_BLOCK || !p->pending[0]->items ||
        p->pending[0]->items->n < 2) {
        die(p->filename, line, "map requires a preceding ': {key, value}' type declaration");
    }
    Block *tb = p->pending[0]->items;
    key_type = type_from_group_item(tb->stmts[0]);
    value_type = type_from_group_item(tb->stmts[1]);
    pending_clear(p);
    padvance(p);
    char *name = pexpect_ident(p);
    pexpect(p, TK_LBRACE, "{");
    MapEntry *entries = NULL;
    int n = 0, cap = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        Expr *key = parse_expr(p);
        pexpect(p, TK_ARROW, "->");
        Expr *value = parse_expr(p);
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            entries = realloc(entries, sizeof(MapEntry) * (size_t)cap);
            if (!entries) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        entries[n].key = key;
        entries[n].value = value;
        n++;
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    Stmt *s = stmt_new(ST_MAP, line);
    s->name = name;
    s->key_type = key_type;
    s->value_type = value_type;
    s->map_entries = entries;
    s->map_n = n;
    return s;
}

static Stmt *parse_symbol(Parser *p) {
    int line = p->cur.line;
    padvance(p);
    char *group_name = pexpect_ident(p);
    pexpect(p, TK_LBRACE, "{");
    Func **funcs = NULL;
    int n = 0, cap = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        int variant_line = p->cur.line;
        Type *params = NULL;
        char **param_names = NULL;
        int nparams = 0, pcap = 0;
        while (pcheck(p, TK_COLON)) {
            padvance(p);
            Type pt = parse_type(p);
            char *pn = pexpect_ident(p);
            if (nparams == pcap) {
                pcap = pcap ? pcap * 2 : 4;
                params = realloc(params, sizeof(Type) * (size_t)pcap);
                param_names = realloc(param_names, sizeof(char *) * (size_t)pcap);
                if (!params || !param_names) {
                    fprintf(stderr, "out of memory\n");
                    exit(1);
                }
            }
            params[nparams] = pt;
            param_names[nparams] = pn;
            nparams++;
            pskip_nl(p);
        }
        Type ret = parse_type(p);
        char *fname = pexpect_ident(p);
        pexpect(p, TK_LPAREN, "(");
        pexpect(p, TK_RPAREN, ")");
        Stmt *body_stmt = parse_block(p);
        Func *f = xcalloc(1, sizeof(Func));
        f->name = fname;
        f->line = variant_line;
        f->filename = xstrdup(p->filename);
        f->ret = ret;
        f->params = params;
        f->param_names = param_names;
        f->nparams = nparams;
        f->body = body_stmt->items;
        free(body_stmt);
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            funcs = realloc(funcs, sizeof(Func *) * (size_t)cap);
            if (!funcs) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        funcs[n++] = f;
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    Stmt *s = stmt_new(ST_SYMBOL, line);
    s->name = group_name;
    s->funcs = funcs;
    s->func_n = n;
    return s;
}

static Stmt *parse_asm(Parser *p) {
    int line = p->cur.line;
    padvance(p);
    pexpect(p, TK_LBRACE, "{");
    AsmLine *lines = NULL;
    int n = 0, cap = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        AsmPiece *pieces = NULL;
        int np = 0, pcap = 0;
        for (;;) {
            AsmPiece piece;
            memset(&piece, 0, sizeof(piece));
            piece.line = p->cur.line;
            if (pcheck(p, TK_STRING)) {
                Token t = p->cur;
                piece.kind = ASM_PIECE_STR;
                piece.text = unescape(t.start, t.len);
                padvance(p);
            } else if (pcheck(p, TK_AT)) {
                padvance(p);
                if (p->cur.kind != TK_IDENT) die(p->filename, p->cur.line, "expected identifier after @ in asm");
                piece.kind = ASM_PIECE_ADDR;
                piece.name = xstrndup(p->cur.start, p->cur.len);
                padvance(p);
            } else if (p->cur.kind == TK_IDENT) {
                piece.kind = ASM_PIECE_VAR;
                piece.name = xstrndup(p->cur.start, p->cur.len);
                padvance(p);
            } else {
                die(p->filename, p->cur.line, "expected asm string or identifier");
            }
            if (np == pcap) {
                pcap = pcap ? pcap * 2 : 4;
                pieces = realloc(pieces, sizeof(AsmPiece) * (size_t)pcap);
                if (!pieces) {
                    fprintf(stderr, "out of memory\n");
                    exit(1);
                }
            }
            pieces[np++] = piece;
            if (!paccept(p, TK_COMMA)) break;
            if (pcheck(p, TK_NEWLINE) || pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            lines = realloc(lines, sizeof(AsmLine) * (size_t)cap);
            if (!lines) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        lines[n].pieces = pieces;
        lines[n].npieces = np;
        n++;
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    Stmt *s = stmt_new(ST_ASM, line);
    s->asm_lines = lines;
    s->asm_n = n;
    return s;
}

static Expr *take_pending_one(Parser *p, const char *what) {
    if (p->npending < 1) {
        die(p->filename, p->cur.line, "%s requires a preceding ':' expression", what);
    }
    Expr *e = p->pending[0];
    pending_clear(p);
    return e;
}

static Stmt *parse_if(Parser *p) {
    int line = p->cur.line;
    Expr *cond = take_pending_one(p, "if");
    padvance(p);
    Stmt *s = stmt_new(ST_IF, line);
    s->cond = cond;
    Stmt *body = parse_block(p);
    s->then_block = body->items;
    free(body);
    return s;
}

static void parse_elif(Parser *p, Block *blk) {
    int line = p->cur.line;
    if (!blk->n || blk->stmts[blk->n - 1]->kind != ST_IF) {
        die(p->filename, line, "elif without if");
    }
    Stmt *s = blk->stmts[blk->n - 1];
    Expr *cond = take_pending_one(p, "elif");
    padvance(p);
    Stmt *body = parse_block(p);
    int n = s->elif_n;
    s->elif_conds = realloc(s->elif_conds, sizeof(Expr *) * (size_t)(n + 1));
    s->elif_blocks = realloc(s->elif_blocks, sizeof(Block *) * (size_t)(n + 1));
    if (!s->elif_conds || !s->elif_blocks) {
        fprintf(stderr, "out of memory\n");
        exit(1);
    }
    s->elif_conds[n] = cond;
    s->elif_blocks[n] = body->items;
    s->elif_n = n + 1;
    free(body);
}

static void parse_else(Parser *p, Block *blk) {
    int line = p->cur.line;
    if (!blk->n) die(p->filename, line, "else without matching construct");
    Stmt *s = blk->stmts[blk->n - 1];
    if (s->kind != ST_IF && s->kind != ST_SWITCH && s->kind != ST_WHILE &&
        s->kind != ST_FOR && s->kind != ST_FOREACH) {
        die(p->filename, line, "else without matching construct");
    }
    if (s->else_block) die(p->filename, line, "duplicate else block");
    padvance(p);
    Stmt *body = parse_block(p);
    s->else_block = body->items;
    free(body);
}

static Stmt *parse_switch(Parser *p) {
    int line = p->cur.line;
    Expr *expr = take_pending_one(p, "switch");
    padvance(p);
    pexpect(p, TK_LBRACE, "{");
    Expr **vals = NULL;
    Block **blocks = NULL;
    int n = 0, cap = 0;
    for (;;) {
        pskip_nl(p);
        while (paccept(p, TK_COMMA)) pskip_nl(p);
        if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) break;
        Expr *v = parse_expr(p);
        pexpect(p, TK_ARROW, "->");
        Stmt *body = parse_block(p);
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            vals = realloc(vals, sizeof(Expr *) * (size_t)cap);
            blocks = realloc(blocks, sizeof(Block *) * (size_t)cap);
            if (!vals || !blocks) {
                fprintf(stderr, "out of memory\n");
                exit(1);
            }
        }
        vals[n] = v;
        blocks[n] = body->items;
        n++;
        free(body);
        pskip_nl(p);
        if (paccept(p, TK_COMMA)) continue;
    }
    pexpect(p, TK_RBRACE, "}");
    Stmt *s = stmt_new(ST_SWITCH, line);
    s->expr = expr;
    s->case_vals = vals;
    s->case_blocks = blocks;
    s->case_n = n;
    return s;
}

static Stmt *parse_while(Parser *p) {
    int line = p->cur.line;
    Expr *cond = take_pending_one(p, "while");
    padvance(p);
    Stmt *s = stmt_new(ST_WHILE, line);
    s->cond = cond;
    Stmt *body = parse_block(p);
    s->body = body->items;
    free(body);
    return s;
}

static Stmt *parse_for(Parser *p) {
    int line = p->cur.line;
    if (p->npending != 1 || p->pending[0]->kind != EX_BLOCK || !p->pending[0]->items ||
        p->pending[0]->items->n < 2) {
        die(p->filename, line, "for requires ': {init, condition, step}'");
    }
    Block *clause = p->pending[0]->items;
    pending_clear(p);
    padvance(p);
    Stmt *s = stmt_new(ST_FOR, line);
    s->for_init = clause->stmts[0];
    if (clause->stmts[1]->kind == ST_EXPR) s->cond = clause->stmts[1]->expr;
    else s->cond = clause->stmts[1]->value;
    if (clause->n >= 3) s->for_step = clause->stmts[2];
    Stmt *body = parse_block(p);
    s->body = body->items;
    free(body);
    return s;
}

static Stmt *parse_foreach(Parser *p) {
    int line = p->cur.line;
    Expr *coll = take_pending_one(p, "foreach");
    padvance(p);
    Stmt *s = stmt_new(ST_FOREACH, line);
    s->collection = coll;
    Stmt *body = parse_block(p);
    s->body = body->items;
    free(body);
    return s;
}

static Stmt *parse_return(Parser *p) {
    int line = p->cur.line;
    padvance(p);
    Stmt *s = stmt_new(ST_RETURN, line);
    if (p->npending > 0) {
        s->value = p->pending[p->npending - 1];
        pending_clear(p);
    }
    return s;
}

static void parse_include(Parser *p, Block *blk) {
    int line = p->cur.line;
    if (p->npending == 0) {
        die(p->filename, line, "include requires a preceding ':' path");
    }
    if (p->depth > 32) die(p->filename, line, "include depth limit exceeded");
    for (int i = 0; i < p->npending; i++) {
        Expr *e = p->pending[i];
        if (e->kind != EX_STRING) die(p->filename, line, "include path must be a string");
        char *joined = join_path(p->dir, e->sval);
        char *path = normalize_path(joined);
        free(joined);
        if (include_was_seen(path)) {
            free(path);
            continue;
        }
        char *src = read_file(path);
        Block *sub = parse_source(src, path, p->depth + 1);
        for (int j = 0; j < sub->n; j++) block_add(blk, sub->stmts[j]);
        free(sub->stmts);
        free(sub);
        free(src);
        free(path);
    }
    pending_clear(p);
    padvance(p);
}

static int is_vardecl_start(Parser *p) {
    if (is_type_keyword(p->cur)) return 1;
    if (p->cur.kind == TK_IDENT && p->nxt.kind == TK_IDENT) return 1;
    return 0;
}

static void attach_pending_to_call(Parser *p, Expr *e) {
    if (p->npending > 0) {
        e->args = xcalloc((size_t)p->npending, sizeof(Expr *));
        for (int i = 0; i < p->npending; i++) e->args[i] = p->pending[i];
        e->nargs = p->npending;
        e->nargs_cap = p->npending;
        pending_clear(p);
    }
}

static Stmt *parse_statement(Parser *p, Block *blk) {
    pskip_nl(p);
    int line = p->cur.line;
    if (pcheck(p, TK_RBRACE) || pcheck(p, TK_EOF)) return NULL;
    if (pcheck(p, TK_COLON)) {
        parse_colon(p);
        return NULL;
    }
    if (p->cur.kind == TK_IDENT) {
        Token t = p->cur;
        if (token_is(t, "include")) {
            parse_include(p, blk);
            return NULL;
        }
        if (token_is(t, "elif")) {
            parse_elif(p, blk);
            return NULL;
        }
        if (token_is(t, "else")) {
            parse_else(p, blk);
            return NULL;
        }
        if (token_is(t, "struct")) return parse_struct(p);
        if (token_is(t, "enum")) return parse_enum(p);
        if (token_is(t, "map")) return parse_map(p);
        if (token_is(t, "symbol")) return parse_symbol(p);
        if (token_is(t, "asm")) return parse_asm(p);
        if (token_is(t, "if")) return parse_if(p);
        if (token_is(t, "switch")) return parse_switch(p);
        if (token_is(t, "while")) return parse_while(p);
        if (token_is(t, "for")) return parse_for(p);
        if (token_is(t, "foreach")) return parse_foreach(p);
        if (token_is(t, "break")) {
            padvance(p);
            return stmt_new(ST_BREAK, line);
        }
        if (token_is(t, "continue")) {
            padvance(p);
            return stmt_new(ST_CONTINUE, line);
        }
        if (token_is(t, "return")) return parse_return(p);
        if (is_vardecl_start(p)) return parse_vardecl(p);
        if (p->nxt.kind == TK_LBRACE) return parse_named_group(p);
    }
    Expr *e = parse_expr(p);
    int aop = assign_op_of(p->cur.kind);
    if (aop) {
        padvance(p);
        Expr *v = parse_expr(p);
        if (!is_lvalue_expr(e)) die(p->filename, line, "invalid assignment target");
        return make_assign(line, e, v, aop);
    }
    Stmt *s = stmt_new(ST_EXPR, line);
    s->expr = e;
    if (e->kind == EX_CALL) attach_pending_to_call(p, e);
    return s;
}

Block *parse_source(const char *source, const char *filename, int depth) {
    Parser p;
    if (depth == 0) {
        char *root = normalize_path(filename);
        include_was_seen(root);
        free(root);
    }
    pinit(&p, source, filename, depth);
    Block *b = block_new();
    for (;;) {
        pskip_nl(&p);
        if (pcheck(&p, TK_EOF)) break;
        Stmt *s = parse_statement(&p, b);
        if (s) block_add(b, s);
    }
    free(p.pending);
    free(p.dir);
    return b;
}
