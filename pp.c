//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdio.h>
#include <stdlib.h>
#include "ast.h"
#include "pp.h"
#include "pp_lua.h"
#include "pp_sexp.h"

static int print_lua(FILE *fl, lp_node *tree, lp_comments *cm) {
  opts ops = { .ind = 3, .width = 80, .cm = cm && (cm->n > 0 || cm->blanks) ? cm : NULL };
  pp_lua(fl, tree, &ops);
  pp_lua_end(fl, &ops);
  fprintf(fl, "\n");
  return ops.failed;
}

int pp(lp_node *tree, char out, lp_comments *cm) {
  if (out == 's') {
    int failed = pp_sexp(stdout, tree);
    printf("\n");
    return failed;
  }
  return print_lua(stdout, tree, cm);
}

char *pp_str(lp_node *tree, lp_comments *cm) {
  char *buf = NULL;
  size_t size;
  FILE *str = open_memstream(&buf, &size);
  if (str == NULL) {
    return NULL;
  }
  int bad = print_lua(str, tree, cm) || ferror(str);
  if (fclose(str) != 0 || bad) {
    free(buf);
    return NULL;
  }
  return buf;
}
