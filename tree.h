//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// How the parser builds the tree, which is described in ast.h.  All of it is in an arena,
// so that nothing has to be freed after a syntax error or if memory runs out

#ifndef _TREE_H_
#define _TREE_H_

#include "arena.h"
#include "ast.h"

lp_node *add_Node(lp_arena *mem, lp_node *vnd, lp_node *nd);
lp_node *mk_Node(lp_arena *mem, lp_kind ntype, int nvarg, ...);
lp_node *mk_Nlst(lp_arena *mem, lp_kind ntype, lp_node *nd);
lp_node *mk_Bop(lp_arena *mem, const char *op, lp_node *left, lp_node *right);
lp_node *mk_Uop(lp_arena *mem, const char *op, lp_node *right);
// For nodes with fixed text
lp_node *mk_Word(lp_arena *mem, lp_kind ntype, const char *val);
lp_node *mk_Atom(lp_arena *mem, lp_kind ntype, const char *val, int len);

#endif // _TREE_H_
