#include "lexer.h"

#include <ctype.h>
#include <string.h>

void lexer_init(Lexer *lx, const char *src) {
    lx->src = src;
    lx->len = strlen(src);
    lx->pos = 0;
    lx->line = 1;
}

static Token make_token(Lexer *lx, TokenKind kind, size_t start, int line) {
    Token t;
    t.kind = kind;
    t.start = lx->src + start;
    t.len = lx->pos - start;
    t.line = line;
    return t;
}

static int is_ident_start(int c) {
    return isalpha((unsigned char)c) || c == '_';
}

static int is_ident_char(int c) {
    return isalnum((unsigned char)c) || c == '_' || c == '$';
}

Token lexer_next(Lexer *lx) {
    while (lx->pos < lx->len) {
        char c = lx->src[lx->pos];
        if (c == ' ' || c == '\t' || c == '\r') {
            lx->pos++;
            continue;
        }
        if (c == '#') {
            while (lx->pos < lx->len && lx->src[lx->pos] != '\n') {
                lx->pos++;
            }
            continue;
        }
        break;
    }

    if (lx->pos >= lx->len) {
        Token t;
        t.kind = TK_EOF;
        t.start = lx->src + lx->len;
        t.len = 0;
        t.line = lx->line;
        return t;
    }

    size_t start = lx->pos;
    int line = lx->line;
    char c = lx->src[lx->pos];

    if (c == '\n') {
        lx->pos++;
        lx->line++;
        return make_token(lx, TK_NEWLINE, start, line);
    }

    if (is_ident_start((unsigned char)c)) {
        lx->pos++;
        while (lx->pos < lx->len && is_ident_char((unsigned char)lx->src[lx->pos])) {
            lx->pos++;
        }
        return make_token(lx, TK_IDENT, start, line);
    }

    if (isdigit((unsigned char)c)) {
        int is_float = 0;
        if (c == '0' && lx->pos + 1 < lx->len &&
            (lx->src[lx->pos + 1] == 'x' || lx->src[lx->pos + 1] == 'X')) {
            lx->pos += 2;
            while (lx->pos < lx->len && isxdigit((unsigned char)lx->src[lx->pos])) {
                lx->pos++;
            }
            return make_token(lx, TK_INT, start, line);
        }
        lx->pos++;
        while (lx->pos < lx->len && isdigit((unsigned char)lx->src[lx->pos])) {
            lx->pos++;
        }
        if (lx->pos < lx->len && lx->src[lx->pos] == '.') {
            is_float = 1;
            lx->pos++;
            while (lx->pos < lx->len && isdigit((unsigned char)lx->src[lx->pos])) {
                lx->pos++;
            }
        }
        if (lx->pos < lx->len && (lx->src[lx->pos] == 'e' || lx->src[lx->pos] == 'E')) {
            is_float = 1;
            lx->pos++;
            if (lx->pos < lx->len && (lx->src[lx->pos] == '+' || lx->src[lx->pos] == '-')) {
                lx->pos++;
            }
            while (lx->pos < lx->len && isdigit((unsigned char)lx->src[lx->pos])) {
                lx->pos++;
            }
        }
        return make_token(lx, is_float ? TK_FLOAT : TK_INT, start, line);
    }

    if (c == '"' || c == '\'') {
        char quote = c;
        lx->pos++;
        size_t inner = lx->pos;
        while (lx->pos < lx->len) {
            char d = lx->src[lx->pos];
            if (d == '\\' && lx->pos + 1 < lx->len) {
                lx->pos += 2;
                continue;
            }
            if (d == quote || d == '\n') {
                break;
            }
            lx->pos++;
        }
        size_t inner_end = lx->pos;
        if (lx->pos < lx->len && lx->src[lx->pos] == quote) {
            lx->pos++;
        }
        Token t;
        t.kind = quote == '"' ? TK_STRING : TK_CHAR;
        t.start = lx->src + inner;
        t.len = inner_end - inner;
        t.line = line;
        return t;
    }

    if (c == '`') {
        lx->pos++;
        size_t inner = lx->pos;
        while (lx->pos < lx->len && lx->src[lx->pos] != '`') {
            lx->pos++;
        }
        Token t;
        t.kind = TK_BITS;
        t.start = lx->src + inner;
        t.len = lx->pos - inner;
        t.line = line;
        if (lx->pos < lx->len && lx->src[lx->pos] == '`') {
            lx->pos++;
        }
        return t;
    }

    lx->pos++;
    switch (c) {
        case '+':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_PLUSEQ, start, line);
            }
            return make_token(lx, TK_PLUS, start, line);
        case '-':
            if (lx->pos < lx->len && lx->src[lx->pos] == '>') {
                lx->pos++;
                return make_token(lx, TK_ARROW, start, line);
            }
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_MINUSEQ, start, line);
            }
            return make_token(lx, TK_MINUS, start, line);
        case '*':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_STAREQ, start, line);
            }
            return make_token(lx, TK_STAR, start, line);
        case '/':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_SLASHEQ, start, line);
            }
            return make_token(lx, TK_SLASH, start, line);
        case '%':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_PERCENTEQ, start, line);
            }
            return make_token(lx, TK_PERCENT, start, line);
        case '=':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_EQ, start, line);
            }
            return make_token(lx, TK_ASSIGN, start, line);
        case '!':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_NE, start, line);
            }
            return make_token(lx, TK_BANG, start, line);
        case '<':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_LE, start, line);
            }
            if (lx->pos < lx->len && lx->src[lx->pos] == '<') {
                lx->pos++;
                return make_token(lx, TK_SHL, start, line);
            }
            return make_token(lx, TK_LT, start, line);
        case '>':
            if (lx->pos < lx->len && lx->src[lx->pos] == '=') {
                lx->pos++;
                return make_token(lx, TK_GE, start, line);
            }
            if (lx->pos < lx->len && lx->src[lx->pos] == '>') {
                lx->pos++;
                return make_token(lx, TK_SHR, start, line);
            }
            return make_token(lx, TK_GT, start, line);
        case '&':
            if (lx->pos < lx->len && lx->src[lx->pos] == '&') {
                lx->pos++;
                return make_token(lx, TK_ANDAND, start, line);
            }
            return make_token(lx, TK_AMP, start, line);
        case '|':
            if (lx->pos < lx->len && lx->src[lx->pos] == '|') {
                lx->pos++;
                return make_token(lx, TK_OROR, start, line);
            }
            return make_token(lx, TK_PIPE, start, line);
        case '^': return make_token(lx, TK_CARET, start, line);
        case '~': return make_token(lx, TK_TILDE, start, line);
        case '@': return make_token(lx, TK_AT, start, line);
        case '[': return make_token(lx, TK_LBRACKET, start, line);
        case ']': return make_token(lx, TK_RBRACKET, start, line);
        case '(': return make_token(lx, TK_LPAREN, start, line);
        case ')': return make_token(lx, TK_RPAREN, start, line);
        case '{': return make_token(lx, TK_LBRACE, start, line);
        case '}': return make_token(lx, TK_RBRACE, start, line);
        case '.': return make_token(lx, TK_DOT, start, line);
        case ',': return make_token(lx, TK_COMMA, start, line);
        case ':': return make_token(lx, TK_COLON, start, line);
        case ';': return make_token(lx, TK_SEMICOLON, start, line);
        default: return make_token(lx, TK_UNKNOWN, start, line);
    }
}

int token_is(Token tok, const char *word) {
    size_t n = strlen(word);
    return tok.kind == TK_IDENT && tok.len == n && strncmp(tok.start, word, n) == 0;
}
