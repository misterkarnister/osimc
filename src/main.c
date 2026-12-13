#include "codegen.h"
#include "parser.h"
#include "symtab.h"

#include <errno.h>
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

static char *shell_quote(const char *s) {
    size_t n = strlen(s);
    size_t cap = n * 4 + 3;
    char *r = xmalloc(cap);
    size_t j = 0;
    r[j++] = '\'';
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\'') {
            memcpy(r + j, "'\\''", 4);
            j += 4;
        } else {
            r[j++] = s[i];
        }
    }
    r[j++] = '\'';
    r[j] = '\0';
    return r;
}

static char *str_concat(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    char *r = xmalloc(na + nb + 1);
    memcpy(r, a, na);
    memcpy(r + na, b, nb + 1);
    return r;
}

int main(int argc, char **argv) {
    const char *input = NULL;
    const char *output = "a.out";
    int emit_asm = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--emit-asm")) {
            emit_asm = 1;
        } else if (!strcmp(argv[i], "-o")) {
            if (i + 1 >= argc) {
                fprintf(stderr, "-o requires a path\n");
                return 1;
            }
            output = argv[++i];
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf("usage: %s input.osim -o output [--emit-asm]\n", argv[0]);
            return 0;
        } else if (!input) {
            input = argv[i];
        } else {
            fprintf(stderr, "unexpected argument '%s'\n", argv[i]);
            return 1;
        }
    }

    if (!input) {
        fprintf(stderr, "usage: %s input.osim -o output [--emit-asm]\n", argv[0]);
        return 1;
    }

    char *source = read_file(input);
    Block *top = parse_source(source, input, 0);

    Symtab sym;
    sym_init(&sym);
    sem_analyze(&sym, top);

    char *asm_path = str_concat(output, ".asm");
    if (!codegen_program(&sym, top, asm_path)) {
        return 1;
    }

    char *obj_path = str_concat(output, ".o");
    char *q_asm = shell_quote(asm_path);
    char *q_obj = shell_quote(obj_path);
    char *q_out = shell_quote(output);

    size_t cmd_len = strlen(q_asm) + strlen(q_obj) + 64;
    char *cmd = xmalloc(cmd_len);
    snprintf(cmd, cmd_len, "nasm -f elf64 %s -o %s", q_asm, q_obj);
    int rc = system(cmd);
    if (rc != 0) {
        fprintf(stderr, "nasm failed\n");
        return 1;
    }

    cmd_len = strlen(q_obj) + strlen(q_out) + 64;
    cmd = xmalloc(cmd_len);
    snprintf(cmd, cmd_len, "ld -nostdlib %s -o %s", q_obj, q_out);
    rc = system(cmd);
    if (rc != 0) {
        fprintf(stderr, "ld failed\n");
        return 1;
    }

    remove(obj_path);
    if (!emit_asm) remove(asm_path);

    free(q_asm);
    free(q_obj);
    free(q_out);
    free(asm_path);
    free(obj_path);
    free(source);
    return 0;
}
