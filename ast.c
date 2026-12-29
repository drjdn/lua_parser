//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "tree.h"

static lp_node *new_node(lp_arena *mem, lp_kind ntype, int n) {
  lp_node *e = arena_alloc(mem, sizeof(lp_node));
  e->ntype = ntype;
  e->sz = n;
  if (n > 0) {
    e->vec = arena_alloc(mem, n * sizeof(lp_node *));
  }
  return e;
}

lp_node *add_Node(lp_arena *mem, lp_node *vnd, lp_node *nd) {
  lp_item *item = arena_alloc(mem, sizeof(lp_item));
  item->nd = nd;
  if (vnd->lnd == NULL) {
    vnd->lnd = item;
  } else {
    vnd->last->next = item;
  }
  vnd->last = item;
  return vnd;
}

lp_node *mk_Nlst(lp_arena *mem, lp_kind ntype, lp_node *nd) {
  lp_node *e = new_node(mem, ntype, 0);
  return nd ? add_Node(mem, e, nd) : e;
}

lp_node *mk_Node(lp_arena *mem, lp_kind ntype, int nvarg, ...) {
  lp_node *e = new_node(mem, ntype, nvarg);
  va_list varg;
  va_start(varg, nvarg);
  for (int i = 0; i < nvarg; i++) {
    e->vec[i] = va_arg(varg, lp_node *);
  }
  va_end(varg);
  return e;
}

lp_node *mk_Uop(lp_arena *mem, const char *op, lp_node *right) {
  lp_node *e = mk_Node(mem, LP_UOP, 1, right);
  e->op = op;
  return e;
}

lp_node *mk_Bop(lp_arena *mem, const char *op, lp_node *left, lp_node *right) {
  lp_node *e = mk_Node(mem, LP_BOP, 2, left, right);
  e->op = op;
  return e;
}

lp_node *mk_Word(lp_arena *mem, lp_kind ntype, const char *val) {
  lp_node *e = new_node(mem, ntype, 0);
  e->val = val;
  return e;
}

lp_node *mk_Atom(lp_arena *mem, lp_kind ntype, const char *val, int len) {
  lp_node *e = new_node(mem, ntype, 0);
  char *copy = arena_alloc(mem, (size_t) len + 1);
  memcpy(copy, val, len);
  e->val = copy;
  e->len = len;
  return e;
}

static int is_left(lp_node *nd) {
  return nd->ntype == LP_BOP || nd->ntype == LP_FC1 || nd->ntype == LP_FC2;
}

int left_chain(lp_node *tree, lp_node ***chain) {
  int n = 0;
  for (lp_node *nd = tree; is_left(nd); nd = nd->vec[0]) {
    n++;
  }
  *chain = malloc(n * sizeof(lp_node *));
  for (int i = 0; *chain != NULL && i < n; i++) {
    (*chain)[i] = tree;
    tree = tree->vec[0];
  }
  return n;
}
