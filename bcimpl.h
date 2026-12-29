//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// What bytecode.c shares with bcemit.c, which is generated from bytecode.spec.  This is
// not part of the interface of the library

#ifndef _BCIMPL_H_
#define _BCIMPL_H_

#include <math.h>
#include <setjmp.h>
#include <stdint.h>
#include <string.h>
#include "bytecode.h"
#include "bcdef.h"

// Binary operators
enum { ADD, SUB, MUL, DIV, MOD, POWER, CONCAT, EQ, NE, LT, GT, LE, GE, AND, OR };

#define NOWHERE    -1     // The target of a jump which is not known yet

typedef struct block block;
typedef struct buffer buffer;
typedef struct func func;
typedef struct instr instr;
typedef struct jump jump;
typedef struct konst konst;
typedef struct kset kset;
typedef struct label label;
typedef struct rfunc rfunc;
typedef struct scope scope;
typedef struct state state;
typedef struct value value;

struct block {
  block *prev, *next;
};

struct buffer {
  char *p;
  size_t n, max;
};

struct state {
  bc_error *err;
  jmp_buf fail;
  block mem;             // Everything allocated, to be freed at the end
  int depth;
  int strip;
  int ffi;               // Are there any FFI constants?
  buffer out;
  lp_var **stack;           // Variables in scope during the first pass
  int nstack, maxstack;
  rfunc *rfn;
};

struct instr {
  uint32_t ins;
  int line;
  int next;    // In a list of jumps, or -1
};

// What an instruction can use: a register, or one of the other kinds in bcdef.h
struct value {
  int kind, arg;
};

struct konst {
  int type;    // One of KGC_.  This is KGC_STR for a number
  const char *str;
  size_t len;
  double num;
};

// A set of constants.  hash gives the index plus 1
struct kset {
  konst *list;
  int n, max;
  int *hash;
  int nhash;
};

struct func {
  state *st;
  func *parent;
  int level;
  instr *code;
  int pc, maxcode;
  int nact, freereg, framesize;
  int nparams, vararg, has_child, ffi;
  int first, last;            // Lines
  kset gc, num;
  lp_var *act[MAX_LOCALS+1];
  lp_var **vars;                 // All variables, for the debug info
  int nvars, maxvars;
  lp_var *upval[MAX_UPVALS];
  uint16_t updata[MAX_UPVALS];
  int nup;
  struct {                    // The last call, in case it becomes a tail call
    int open, base, nargs, line;
  } call;
  scope *sc;
  jump *jumps;
  int njump, maxjump;
  label *labels;
  int nlabel, maxlabel;
};

// ---- For use by the generated code, in bytecode.c

// Add an instruction, returning its number
int bc_append(func *fn, int line, uint32_t ins);
// Returns v, or fails if it isn't from lo to hi
uint32_t bc_in_range(func *fn, int line, int v, int lo, int hi);
// The operand for a jump by the next instruction
uint32_t bc_jump_field(func *fn, int line, int to);
// Fail as no rule matches
int bc_no_rule(func *fn, int line, const char *name);

// The basic types of the file format
void bc_put_raw(state *st, buffer *b, const void *data, size_t len);
void bc_put_byte(state *st, buffer *b, int c);
void bc_put_uleb(state *st, buffer *b, uint32_t v);
void bc_put_uleb33(state *st, buffer *b, int bit, uint32_t v);
void bc_put_le(state *st, buffer *b, uint32_t v, int size);
void bc_put_cstr(state *st, buffer *b, const char *str);

static inline uint32_t low_word(double num) {
  uint64_t bits;
  memcpy(&bits, &num, sizeof(bits));
  return bits;
}

static inline uint32_t high_word(double num) {
  uint64_t bits;
  memcpy(&bits, &num, sizeof(bits));
  return bits >> 32;
}

// Is this stored as an integer in the file?
static inline int is_int(double num) {
  return num >= -2147483648.0 && num <= 2147483647.0 && num == (int32_t) num
         && !(num == 0 && signbit(num));
}

#endif // _BCIMPL_H_
