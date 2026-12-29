//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _AST_H_
#define _AST_H_

typedef enum lp_kind lp_kind;
typedef struct lp_node lp_node;
typedef struct lp_item lp_item;
typedef struct lp_var lp_var;

enum lp_kind { LP_ARG0 = 1, LP_ARG1, LP_ASSN, LP_BOOL, LP_ELLI, LP_NUM, LP_NAME, LP_STR, LP_BOP, LP_UOP, LP_ELST, LP_FLST,
            LP_IFLST, LP_SLST, LP_BRAK, LP_BRK, LP_DO, LP_ELIF, LP_FBOD1, LP_FBOD2, LP_FC1, LP_FC2, LP_FDEF, LP_FLD1, LP_FLD2,
            LP_FOR1, LP_FOR2, LP_FOR3, LP_FUNC, LP_GOTO, LP_IF1, LP_IF2, LP_IF3, LP_IF4, LP_KY1, LP_KY2, LP_LABL, LP_LFUNC,
            LP_LOCL, LP_LOCA, LP_MEMB, LP_REPEAT, LP_RETN0, LP_RETN1, LP_TBL0, LP_TBL1, LP_WHILE };

struct lp_node {
  lp_kind ntype;
  const char *op;
  const char *val;
  int len;       // Length of val for LP_NAME, LP_NUM and LP_STR, which may contain NULs
  int sz;
  lp_node **vec;
  lp_item *lnd;   // First and last items of a list node
  lp_item *last;
  int line, col;     // Of an operator, the arguments of a call, or else the start
  int endline;
  // Only used when compiling
  int isnum;         // Is it a constant number?
  double num;
  lp_var *sym;          // What a name refers to
};

// A local variable, only used when compiling
struct lp_var {
  const char *name;
  int hidden;            // Which hidden variable of a loop this is, or 0
  int level;             // How deeply nested the function which declares it is
  int captured;          // Is it used by an inner function?
  int assigned;          // Is it ever assigned to, after being initialized?
  int slot;              // Its register
  int startpc, endpc;    // The instructions for which it is active
};

struct lp_item {
  lp_node *nd;
  lp_item *next;
};

// Code like a + b + c + ... or a.b.c ... is nested in the first child of each node,
// deeply enough to overflow the stack if printed recursively.  Starting from an
// operator, call or index, this gives the nodes down to the last one of those, as
// an array to be freed by the caller, and returns how many there are.  The array is NULL
// if there is not enough memory
int left_chain(lp_node *tree, lp_node ***chain);

#endif // _AST_H_
