//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _BYTECODE_H_
#define _BYTECODE_H_

#include <stdio.h>
#include "ast.h"

typedef struct bc_error bc_error;

// Why some code can't be compiled, and where
struct bc_error {
  int line, col;
  char msg[256];
};

// Compile a program to LuaJIT 2.1 bytecode, for 64 bit little endian machines, and
// write it to fl.  name is where it is from, and last the number of its last line.
// If strip is set then line numbers and the names of variables are left out.
// Returns 0 on success, otherwise *err is set
int write_bytecode(FILE *fl, lp_node *tree, const char *name, int last, int strip,
                   bc_error *err);

#endif // _BYTECODE_H_
