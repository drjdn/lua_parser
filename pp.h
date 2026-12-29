//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _PP_H_
#define _PP_H_

#include "ast.h"
#include "comments.h"

// cm may be NULL, in which case no comments are printed
// Returns 0 on success, or 1 if there is not enough memory
int pp(lp_node *tree, char out, lp_comments *cm);
// Returns NULL if there is not enough memory
char *pp_str(lp_node *tree, lp_comments *cm);

#endif // _PP_H_
