//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _PP_SEXP_H_
#define _PP_SEXP_H_

#include "ast.h"

// Returns 0 on success, or 1 if there is not enough memory
int pp_sexp(FILE *fl, lp_node *tree);

#endif // _PP_SEXP_H_
