//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _ERRORS_H_
#define _ERRORS_H_

#include "driver.h"
#include "scan_utils.h"

// Record an error, and print it unless parsing a string.  Only the first is kept
void mod_error(lp_module *mod, int line, int col, const char *msg);

// Report an unexpected token.  expected holds the n tokens allowed in its place
void syntax_error(lp_module *mod, sdata *sd, int line, int col, int tok,
                  const char *text, const int *expected, int n);

// Keep track of which blocks and brackets are open
void track_open(sdata *sd, int tok, int line);

#endif // _ERRORS_H_
