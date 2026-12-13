#ifndef OSIM_PARSER_H
#define OSIM_PARSER_H

#include "ast.h"

Block *parse_source(const char *source, const char *filename, int depth);
void block_add(Block *b, Stmt *s);
Stmt *stmt_new(StmtKind kind, int line);
Expr *expr_new(ExprKind kind, int line);
void block_free(Block *b);

#endif
