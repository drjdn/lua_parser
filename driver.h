//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _MODULE_H_
#define _MODULE_H_

#include <stdio.h>
#include "ast.h"
#include "comments.h"

typedef struct lp_module lp_module;
struct lp_arena;

// What the source is.  The last two are for code typed in at a prompt
enum { MOD_FILE, MOD_STAT, MOD_EXP };

struct lp_module {
  int quiet;    // Don't print errors
  int type;     // MOD_FILE, MOD_STAT or MOD_EXP
  FILE  *src;
  long  start;  // Where the code starts in src, or -1 if it can't be reread
  lp_node  *root;
  char  *name;  // Used in error messages
  char  *err;   // Error message if parsing failed, otherwise NULL
  int err_line, err_col;
  int incomplete;  // Did parsing fail only because the source ends too soon?
  lp_comments *comments;
  struct lp_arena *mem;  // Holds the tree
};

lp_module *new_mod_from_stdin(void);
// These return NULL, with errno set, if the file can't be opened or memory runs out
lp_module *new_mod_from_file(const char *filename);
lp_module *new_mod_from_string(const char *src);
// For len bytes of code from a prompt, which should end with a newline.  If type is
// MOD_STAT these are statements, and if it is MOD_EXP a list of expressions to return
lp_module *new_mod_from_input(const char *src, size_t len, int type);
void delete_mod(lp_module *mod);

// Each module can only be parsed once, by one of these.

// Prints code if out is 'l', s-expressions if 's', and LuaJIT bytecode if 'b', or 'B'
// to leave out line numbers and the names of variables
int parse_mod(lp_module *mod, char out);
// Only parses, after which mod->root is the tree.  Returns 0 on success
int parse_mod_tree(lp_module *mod);
// Returns the pretty printed code, to be freed by the caller, or NULL if it
// can't be parsed or there is not enough memory.  *err is set to 0 on success and is otherwise non-zero,
// in which case mod->err describes the error.  Any NUL bytes inside of strings
// in the source are kept, so the result may contain them too.
char *parse_mod_str(lp_module *mod, int *err);
// As above but returns LuaJIT bytecode, which contains NULs, and sets *len
char *parse_mod_bytecode(lp_module *mod, int strip, size_t *len, int *err);

#endif // _MODULE_H_
