//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _PP_LUA_H_
#define _PP_LUA_H_

#include <stdio.h>
#include "ast.h"
#include "comments.h"

typedef struct opts opts;

struct opts {
  int ind;
  int width;          // Tables which would go past this column are split
  int lev;
  int col;            // Characters on this line so far
  int failed;         // Did memory run out?
  int measuring;      // Don't print, only take the width from left
  int left;           // This is negative if it doesn't fit
  // The rest is only used if there are comments or blank lines to print
  lp_comments *cm;
  int tok, com;       // Next token and comment
  int started;        // Has anything been printed?
  int opening;        // Is the next token the first of an indented block?
  int closing;        // Is the next token the end of an indented block?
  char *ws;           // White space to go before the next token
  int nws, maxws;
};

void pp_lua(FILE *fl, lp_node *tree, opts *op);
// Print any comments after the last token, and clean up
void pp_lua_end(FILE *fl, opts *op);

#endif // _PP_LUA_H_
