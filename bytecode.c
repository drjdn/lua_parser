//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// Compiles the AST to LuaJIT 2.1 bytecode.  This takes two passes.  The first finds
// the variable each name refers to, which variables are captured by closures or
// assigned to, and folds constants.  The second generates the code.
//
// Everything which depends on LuaJIT's instructions and file format is generated from
// bytecode.spec: the constants in bcdef.h, and the functions in bcemit.c.  Those called
// bc_put_ write the file and the others starting with bc_ add an instruction.  See
// docs/bytecode.md for a description of the bytecode.
//
// Registers are used as a stack: active local variables, then temporaries.  When
// the destination of an expression is a local variable it is only written to by the
// last instruction, as the expression may still need its old value.
//
// Except for the gap in the frame of a call, a register must have a value before any
// after it are used.  The JIT compiler saves all of the registers which are in use,
// and can crash if one of them is left over from something else.

#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "bytecode.h"
#include "bcemit.h"
#include "number.h"

#define MAX_DEPTH  1000   // Of nested expressions and statements
#define MULTI      -1     // Keep all of the results of a call

typedef struct target target;

// A function during the first pass
struct rfunc {
  rfunc *parent;
  int level;             // As for var
  int vararg;
};

struct label {
  const char *name;
  int pc, nact;
};

// A goto or break (which has no name) whose target is not known yet
struct jump {
  const char *name;
  int pc, nact, close;
  lp_node *nd;
};

struct scope {
  scope *prev;
  int nact, njump, nlabel;
  int is_repeat;
};

static void expr(func *fn, lp_node *nd, int dst);
static void cond(func *fn, lp_node *nd, int sense, int *list);
static void function(func *fn, lp_node *nd, lp_node *body, int self, int dst);
static void statements(func *fn, lp_node *list);

// ---- Errors and memory

static void fail(state *st, lp_node *nd, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vsnprintf(st->err->msg, sizeof(st->err->msg), fmt, args);
  va_end(args);
  st->err->line = nd ? nd->line : 1;
  st->err->col = nd ? nd->col : 1;
  longjmp(st->fail, 1);
}

static void *resize(state *st, void *old, size_t size) {
  block *b = old ? (block *) old - 1 : NULL;
  block *prev = b ? b->prev : &st->mem, *next = b ? b->next : st->mem.next;
  block *res = realloc(b, sizeof(block) + size);
  if (res == NULL) {
    fail(st, NULL, "not enough memory");
  }
  res->prev = prev;
  res->next = next;
  prev->next = res;
  next->prev = res;
  return res + 1;
}

static void *zalloc(state *st, size_t size) {
  return memset(resize(st, NULL, size), 0, size);
}

static void release(void *ptr) {
  block *b = (block *) ptr - 1;
  b->prev->next = b->next;
  b->next->prev = b->prev;
  free(b);
}

// Make space for another item in an array
#define GROW(ST, ARR, N, MAX)                                      \
  if ((N) == (MAX)) {                                              \
    (MAX) = (MAX) ? 2*(MAX) : 16;                                  \
    (ARR) = resize(ST, ARR, (MAX) * sizeof(*(ARR)));               \
  }

// The basic types of bytecode.spec
void bc_put_raw(state *st, buffer *b, const void *data, size_t len) {
  if (b->n + len > b->max) {
    b->max = 2*(b->n + len) + 64;
    b->p = resize(st, b->p, b->max);
  }
  if (len > 0) {
    memcpy(b->p + b->n, data, len);
  }
  b->n += len;
}

void bc_put_byte(state *st, buffer *b, int c) {
  char ch = c;
  bc_put_raw(st, b, &ch, 1);
}

void bc_put_uleb(state *st, buffer *b, uint32_t v) {
  for (; v >= 0x80; v >>= 7) {
    bc_put_byte(st, b, (v & 0x7f) | 0x80);
  }
  bc_put_byte(st, b, v);
}

void bc_put_le(state *st, buffer *b, uint32_t v, int size) {
  for (int i = 0; i < size; i++) {
    bc_put_byte(st, b, v >> 8*i);
  }
}

void bc_put_uleb33(state *st, buffer *b, int bit, uint32_t v) {
  bc_put_byte(st, b, bit | (v & 0x3F) << 1 | (v > 0x3F ? 0x80 : 0));
  if (v > 0x3F) {
    bc_put_uleb(st, b, v >> 6);
  }
}

void bc_put_cstr(state *st, buffer *b, const char *str) {
  bc_put_raw(st, b, str, strlen(str)+1);
}

static void enter(state *st, lp_node *nd) {
  if (++st->depth > MAX_DEPTH) {
    fail(st, nd, "code is nested too deeply to compile");
  }
}

static void leave(state *st) {
  st->depth--;
}

// ---- Looking at the AST

static int operator(lp_node *nd) {
  switch(nd->op[0]) {
    case '+': return ADD;
    case '-': return SUB;
    case '*': return MUL;
    case '/': return DIV;
    case '%': return MOD;
    case '^': return POWER;
    case '.': return CONCAT;
    case '=': return EQ;
    case '~': return NE;
    case '<': return nd->op[1] ? LE : LT;
    case '>': return nd->op[1] ? GE : GT;
    case 'a': return AND;
    default:  return OR;
  }
}

static int is_op(lp_node *nd, int from, int to) {
  return nd->ntype == LP_BOP && operator(nd) >= from && operator(nd) <= to;
}

// Brackets only matter where more than one value is allowed
static lp_node *strip(lp_node *nd) {
  while (nd->ntype == LP_BRAK) {
    nd = nd->vec[0];
  }
  return nd;
}

static int is_index(lp_node *nd) {
  return nd->ntype == LP_FC1 && (nd->vec[1]->ntype == LP_KY1 || nd->vec[1]->ntype == LP_KY2);
}

static int is_call(lp_node *nd) {
  return nd->ntype == LP_FC2 || (nd->ntype == LP_FC1 && !is_index(nd));
}

static int is_multi(lp_node *nd) {
  return nd->ntype == LP_ELLI || is_call(nd);
}

static int is_const(lp_node *nd) {
  return nd->isnum || nd->ntype == LP_STR || nd->ntype == LP_BOOL;
}

static int primitive(lp_node *nd) {
  return nd->val[0] == 'n' ? NIL : nd->val[0] == 'f' ? FALSE : TRUE;
}

// ---- First pass

static void declare(state *st, lp_node *nd, const char *name) {
  lp_var *v = zalloc(st, sizeof(lp_var));
  v->name = name;
  v->level = st->rfn->level;
  GROW(st, st->stack, st->nstack, st->maxstack);
  st->stack[st->nstack++] = v;
  if (nd != NULL) {
    nd->sym = v;
  }
}

static void declare_list(state *st, lp_node *list) {
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    if (l->nd->ntype == LP_NAME) {
      declare(st, l->nd, l->nd->val);
    }
  }
}

static void lookup(state *st, lp_node *nd, int assign) {
  nd->sym = NULL;
  for (int i = st->nstack-1; i >= 0; i--) {
    lp_var *v = st->stack[i];
    if (strcmp(v->name, nd->val) == 0) {
      v->captured |= v->level != st->rfn->level;
      v->assigned |= assign;
      nd->sym = v;
      return;
    }
  }
}

static void resolve(state *st, lp_node *nd);

static void resolve_block(state *st, lp_node *nd) {
  int n = st->nstack;
  resolve(st, nd);
  st->nstack = n;
}

static void resolve_body(state *st, lp_node *nd, int self) {
  int n = st->nstack;
  rfunc rfn = { st->rfn, st->rfn->level+1, 0 };
  st->rfn = &rfn;
  if (self) {
    declare(st, NULL, "self");
    nd->sym = st->stack[st->nstack-1];
  }
  if (nd->ntype == LP_FBOD2) {
    lp_node *pars = nd->vec[0];
    if (pars->ntype == LP_ELLI) {
      rfn.vararg = 1;
    } else {
      declare_list(st, pars);
      rfn.vararg = pars->last->nd->ntype == LP_ELLI;
    }
  }
  resolve(st, nd->vec[nd->sz-1]);
  st->rfn = rfn.parent;
  st->nstack = n;
}

// Do some arithmetic now, unless the result might differ from LuaJIT's
static void fold(lp_node *nd) {
  lp_node *a = nd->vec[0], *b = nd->vec[nd->sz-1];
  double res;
  if (!a->isnum || !b->isnum) {
    return;
  }
  if (nd->ntype == LP_UOP) {
    if (nd->op[0] != '-') {
      return;
    }
    res = -a->num;
  } else {
    switch(operator(nd)) {
      case ADD: res = a->num + b->num; break;
      case SUB: res = a->num - b->num; break;
      case MUL: res = a->num * b->num; break;
      case DIV: res = a->num / b->num; break;
      default:  return;
    }
  }
  if (isnan(res) || (res == 0 && signbit(res))) {
    return;
  }
  nd->isnum = 1;
  nd->num = res;
}

static void resolve_number(state *st, lp_node *nd) {
  number n = parse_number(nd->val);
  if (n.type == NUM_NOMEM) {
    fail(st, NULL, "not enough memory");
  } else if (n.type == NUM_LARGE) {
    fail(st, nd, "integer doesn't fit in 64 bits");
  } else if (n.type == NUM_DOUBLE) {
    nd->isnum = 1;
    nd->num = n.num;
  } else {
    st->ffi = 1;
  }
}

static void resolve(state *st, lp_node *nd) {
  lp_node **list;
  int n;
  enter(st, nd);
  switch(nd->ntype) {
    case LP_NAME:
      lookup(st, nd, 0);
      break;
    case LP_NUM:
      resolve_number(st, nd);
      break;
    case LP_ELLI:
      if (!st->rfn->vararg) {
        fail(st, nd, "cannot use '...' outside of a vararg function");
      }
      break;
    case LP_BOP:
    case LP_FC1:
    case LP_FC2:
      // As for left_chain, but this is freed if there is an error
      n = 0;
      for (lp_node *p = nd; p->ntype == LP_BOP || p->ntype == LP_FC1 || p->ntype == LP_FC2;
           p = p->vec[0]) {
        n++;
      }
      list = resize(st, NULL, n * sizeof(lp_node *));
      for (int i = 0; i < n; i++, nd = nd->vec[0]) {
        list[i] = nd;
      }
      resolve(st, list[n-1]->vec[0]);
      for (int i = n-1; i >= 0; i--) {
        resolve(st, list[i]->vec[list[i]->sz-1]);
        if (list[i]->ntype == LP_BOP) {
          fold(list[i]);
        }
      }
      release(list);
      break;
    case LP_UOP:
    case LP_BRAK:
      resolve(st, nd->vec[0]);
      if (nd->ntype == LP_UOP) {
        fold(nd);
      } else {
        nd->isnum = nd->vec[0]->isnum;
        nd->num = nd->vec[0]->num;
      }
      break;
    case LP_ASSN:
      for (lp_item *l = nd->vec[0]->lnd; l != NULL; l = l->next) {
        if (l->nd->ntype == LP_NAME) {
          lookup(st, l->nd, 1);
        } else {
          resolve(st, l->nd);
        }
      }
      resolve(st, nd->vec[1]);
      break;
    case LP_ELST:
    case LP_SLST:
    case LP_IFLST:
      for (lp_item *l = nd->lnd; l != NULL; l = l->next) {
        resolve(st, l->nd);
      }
      break;
    case LP_FLD2:
      resolve(st, nd->vec[1]);
      break;
    case LP_KY2:
    case LP_GOTO:
    case LP_LABL:
      break;
    case LP_DO:
      resolve_block(st, nd->vec[0]);
      break;
    case LP_WHILE:
    case LP_ELIF:
    case LP_IF1:
    case LP_IF2:
    case LP_IF3:
    case LP_IF4:
      for (int i = 0; i < nd->sz; i++) {
        resolve_block(st, nd->vec[i]);
      }
      break;
    case LP_REPEAT:
      // The condition can use the variables of the block
      n = st->nstack;
      resolve(st, nd->vec[0]);
      resolve(st, nd->vec[1]);
      st->nstack = n;
      break;
    case LP_FOR1:
    case LP_FOR2:
    case LP_FOR3:
      n = st->nstack;
      for (int i = 1; i < nd->sz-1; i++) {
        resolve(st, nd->vec[i]);
      }
      if (nd->ntype == LP_FOR3) {
        declare_list(st, nd->vec[0]);
      } else {
        declare(st, nd->vec[0], nd->vec[0]->val);
      }
      resolve(st, nd->vec[nd->sz-1]);
      st->nstack = n;
      break;
    case LP_FDEF:
      resolve_body(st, nd->vec[0], 0);
      break;
    case LP_FUNC: {
      int memb = nd->vec[0]->ntype == LP_MEMB;
      lp_item *names = (memb ? nd->vec[0]->vec[0] : nd->vec[0])->lnd;
      lookup(st, names->nd, !memb && names->next == NULL);
      resolve_body(st, nd->vec[1], memb);
      break;
    }
    case LP_LFUNC:
      declare(st, nd->vec[0], nd->vec[0]->val);
      resolve_body(st, nd->vec[1], 0);
      break;
    case LP_LOCL:
      declare_list(st, nd->vec[0]);
      break;
    case LP_LOCA:
      resolve(st, nd->vec[1]);
      declare_list(st, nd->vec[0]);
      break;
    case LP_ARG1:
    case LP_FLD1:
    case LP_KY1:
    case LP_RETN1:
    case LP_TBL1:
      for (int i = 0; i < nd->sz; i++) {
        resolve(st, nd->vec[i]);
      }
      break;
    default:
      break;
  }
  leave(st);
}

// ---- Constants

static uint32_t hash_const(konst *k) {
  uint32_t h = 2166136261u;
  const char *p = k->str ? k->str : (const char *) &k->num;
  size_t len = k->str ? k->len : sizeof(k->num);
  for (size_t i = 0; i < len; i++) {
    h = (h ^ (unsigned char) p[i]) * 16777619u;
  }
  return h ^ (h >> 15);
}

static int same_const(konst *a, konst *b) {
  if (a->type != b->type) {
    return 0;
  }
  if (a->str == NULL) {
    return memcmp(&a->num, &b->num, sizeof(a->num)) == 0;
  }
  return a->len == b->len && memcmp(a->str, b->str, a->len) == 0;
}

static int append_const(func *fn, kset *ks, konst k) {
  if (ks->n > MAX_CONST) {
    fail(fn->st, NULL, "function at line %d has too many constants", fn->first);
  }
  GROW(fn->st, ks->list, ks->n, ks->max);
  ks->list[ks->n] = k;
  return ks->n++;
}

// Find or add a string or number.  Only these are hashed
static int add_const(func *fn, kset *ks, konst k) {
  if (2*ks->n >= ks->nhash) {
    ks->nhash = ks->nhash ? 2*ks->nhash : 32;
    while (2*ks->n >= ks->nhash) {
      ks->nhash *= 2;
    }
    ks->hash = resize(fn->st, ks->hash, ks->nhash * sizeof(int));
    memset(ks->hash, 0, ks->nhash * sizeof(int));
    for (int i = 0; i < ks->n; i++) {
      if (ks->list[i].type != KGC_STR) {
        continue;
      }
      uint32_t h = hash_const(&ks->list[i]) & (ks->nhash-1);
      while (ks->hash[h]) {
        h = (h+1) & (ks->nhash-1);
      }
      ks->hash[h] = i+1;
    }
  }
  uint32_t h = hash_const(&k) & (ks->nhash-1);
  for (; ks->hash[h]; h = (h+1) & (ks->nhash-1)) {
    if (same_const(&ks->list[ks->hash[h]-1], &k)) {
      return ks->hash[h]-1;
    }
  }
  int idx = append_const(fn, ks, k);
  ks->hash[h] = idx+1;
  return idx;
}

static int num_const(func *fn, double num) {
  return add_const(fn, &fn->num, (konst) { .type = KGC_STR, .num = num });
}

static int string(func *fn, const char *str, size_t len) {
  return add_const(fn, &fn->gc, (konst) { KGC_STR, str, len, 0 });
}

// An integer or complex number of the FFI.  negate is set for a "-" before it, which has to
// be included for complex numbers as they have no arithmetic
static int cdata(func *fn, lp_node *nd, int negate) {
  number n = parse_number(nd->val);
  buffer b = { 0 };
  int type = KGC_COMPLEX;
  if (n.type == NUM_NOMEM) {
    fail(fn->st, NULL, "not enough memory");
  } else if (n.type == NUM_COMPLEX) {
    double im = negate ? -n.num : n.num;
    bc_put_kcdata(fn->st, &b, 0);
    memcpy(&n.bits, &im, sizeof(im));
  } else {
    type = n.type == NUM_I64 ? KGC_I64 : KGC_U64;
    n.bits = negate ? -n.bits : n.bits;
  }
  bc_put_kcdata(fn->st, &b, n.bits);
  fn->ffi = 1;
  return append_const(fn, &fn->gc, (konst) { type, b.p, b.n, 0 });
}

static int name(func *fn, lp_node *nd) {
  return string(fn, nd->val, nd->len);
}

static int hexdigit(int c) {
  if (c >= '0' && c <= '9') {
    return c-'0';
  }
  c |= 0x20;
  return c >= 'a' && c <= 'f' ? c-'a'+10 : -1;
}

static char *put_utf8(char *out, uint32_t c) {
  if (c < 0x80) {
    *out++ = c;
  } else if (c < 0x800) {
    *out++ = 0xC0 | (c >> 6);
    *out++ = 0x80 | (c & 0x3F);
  } else if (c < 0x10000) {
    *out++ = 0xE0 | (c >> 12);
    *out++ = 0x80 | ((c >> 6) & 0x3F);
    *out++ = 0x80 | (c & 0x3F);
  } else {
    *out++ = 0xF0 | (c >> 18);
    *out++ = 0x80 | ((c >> 12) & 0x3F);
    *out++ = 0x80 | ((c >> 6) & 0x3F);
    *out++ = 0x80 | (c & 0x3F);
  }
  return out;
}

// The characters after any line break, "\r\n" being a single one
static const char *skip_eol(const char *s, const char *end) {
  return s+1 < end && (s[1] == '\n' || s[1] == '\r') && s[1] != s[0] ? s+2 : s+1;
}

// The value of a string literal
static const char *string_value(state *st, lp_node *nd, size_t *len) {
  const char *s = nd->val, *end = s + nd->len;
  char *res = resize(st, NULL, nd->len+1), *out = res;
  if (*s == '[') {
    int level = strchr(s+1, '[') - s + 1;
    s += level;
    end -= level;
    if (s < end && (*s == '\n' || *s == '\r')) {
      s = skip_eol(s, end);
    }
    while (s < end) {
      if (*s == '\n' || *s == '\r') {
        *out++ = '\n';
        s = skip_eol(s, end);
      } else {
        *out++ = *s++;
      }
    }
    *len = out-res;
    return res;
  }
  s++;
  end--;
  while (s < end) {
    if (*s != '\\') {
      *out++ = *s++;
      continue;
    }
    s++;
    int c = (unsigned char) *s++;
    switch(c) {
      case 'a': *out++ = '\a'; break;
      case 'b': *out++ = '\b'; break;
      case 'f': *out++ = '\f'; break;
      case 'n': *out++ = '\n'; break;
      case 'r': *out++ = '\r'; break;
      case 't': *out++ = '\t'; break;
      case 'v': *out++ = '\v'; break;
      case '\\': case '"': case '\'':
        *out++ = c;
        break;
      case '\n': case '\r':
        *out++ = '\n';
        s = skip_eol(s-1, end);
        break;
      case 'z':
        while (s < end && strchr(" \t\v\f\r\n", *s) && *s) {
          s++;
        }
        break;
      case 'x': {
        // The closing quote is not a digit, so this can't run past the end
        int hi = hexdigit(s[0]), lo = hi < 0 ? -1 : hexdigit(s[1]);
        if (lo < 0) {
          fail(st, nd, "invalid escape sequence '\\x' in string");
        }
        *out++ = 16*hi + lo;
        s += 2;
        break;
      }
      case 'u': {
        uint32_t code = 0;
        int ok = *s == '{' && hexdigit(s[1]) >= 0;
        for (s++; ok && hexdigit(*s) >= 0; s++) {
          code = 16*code + hexdigit(*s);
          ok = code < 0x110000;
        }
        if (!ok || *s++ != '}' || (code >= 0xD800 && code < 0xE000)) {
          fail(st, nd, "invalid escape sequence '\\u' in string");
        }
        out = put_utf8(out, code);
        break;
      }
      default:
        if (c < '0' || c > '9') {
          fail(st, nd, "invalid escape sequence in string");
        }
        c -= '0';
        for (int i = 0; i < 2 && *s >= '0' && *s <= '9'; i++) {
          c = 10*c + *s++ - '0';
        }
        if (c > 255) {
          fail(st, nd, "invalid escape sequence in string, '\\ddd' must be at most 255");
        }
        *out++ = c;
        break;
    }
  }
  *len = out-res;
  return res;
}

static int literal(func *fn, lp_node *nd) {
  size_t len;
  const char *str = string_value(fn->st, nd, &len);
  return string(fn, str, len);
}

// ---- Instructions

// These are used by the generated code in bcemit.c

int bc_append(func *fn, int line, uint32_t ins) {
  GROW(fn->st, fn->code, fn->pc, fn->maxcode);
  fn->code[fn->pc] = (instr) { ins, line, -1 };
  return fn->pc++;
}

uint32_t bc_in_range(func *fn, int line, int v, int lo, int hi) {
  if (v < lo || v > hi) {
    lp_node at = { .line = line, .col = 1 };
    fail(fn->st, &at, "operand %d doesn't fit in an instruction", v);
  }
  return v;
}

int bc_no_rule(func *fn, int line, const char *name) {
  lp_node at = { .line = line, .col = 1 };
  fail(fn->st, &at, "no instruction for '%s'", name);
  return 0;
}

// The operand for a jump from pc
static uint32_t distance(func *fn, int line, int pc, int to) {
  int dist = to - (pc+1) + JUMP_BIAS;
  if (dist < 0 || dist > JUMP_MAX) {
    lp_node at = { .line = line, .col = 1 };
    fail(fn->st, &at, "control structure is too long");
  }
  return dist;
}

// The same for the next instruction
uint32_t bc_jump_field(func *fn, int line, int to) {
  return to == NOWHERE ? 0 : distance(fn, line, fn->pc, to);
}

// Set the target of a jump
static void set_target(func *fn, int pc, int to) {
  instr *in = &fn->code[pc];
  in->ins = (in->ins & ~((uint32_t) JUMP_MAX << JUMP_SHIFT))
            | distance(fn, in->line, pc, to) << JUMP_SHIFT;
}

// Add a jump, to be patched later, to a list
static void add_jump(func *fn, int line, int *list) {
  int pc = bc_jump(fn, line, fn->freereg, NOWHERE);
  fn->code[pc].next = *list;
  *list = pc;
}

static void patch(func *fn, int list, int target) {
  for (; list >= 0; list = fn->code[list].next) {
    set_target(fn, list, target);
  }
}

static void patch_here(func *fn, int list) {
  patch(fn, list, fn->pc);
}

static int reserve(func *fn, int n) {
  int reg = fn->freereg;
  fn->freereg += n;
  if (fn->freereg > MAX_SLOTS) {
    fail(fn->st, NULL, "function at line %d needs too many registers", fn->first);
  }
  if (fn->freereg > fn->framesize) {
    fn->framesize = fn->freereg;
  }
  return reg;
}

static void nils(func *fn, int line, int reg, int n) {
  if (n == 1) {
    bc_load(fn, line, reg, (value) { V_PRI, NIL });
  } else if (n > 1) {
    bc_load_nils(fn, line, reg, reg+n-1);
  }
}

// ---- Variables

static int upvalue(func *fn, lp_node *nd, lp_var *v) {
  int data;
  for (int i = 0; i < fn->nup; i++) {
    if (fn->upval[i] == v) {
      return i;
    }
  }
  if (fn->nup == MAX_UPVALS) {
    fail(fn->st, nd, "function at line %d has more than %d upvalues", fn->first, MAX_UPVALS);
  }
  if (v->level == fn->level-1) {
    data = v->slot | UV_LOCAL | (v->assigned ? 0 : UV_IMMUTABLE);
  } else {
    data = upvalue(fn->parent, nd, v);
  }
  fn->upval[fn->nup] = v;
  fn->updata[fn->nup] = data;
  return fn->nup++;
}

// Activate a variable, whose value is in the next register after the active ones
static void activate(func *fn, lp_var *v) {
  if (fn->nact == MAX_LOCALS) {
    fail(fn->st, NULL, "function at line %d has more than %d local variables",
         fn->first, MAX_LOCALS);
  }
  v->slot = fn->nact;
  v->startpc = fn->pc;
  fn->act[fn->nact++] = v;
  GROW(fn->st, fn->vars, fn->nvars, fn->maxvars);
  fn->vars[fn->nvars++] = v;
}

static void activate_hidden(func *fn, int which) {
  lp_var *v = zalloc(fn->st, sizeof(lp_var));
  v->hidden = which;
  activate(fn, v);
}

static void activate_list(func *fn, lp_node *list) {
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    if (l->nd->ntype == LP_NAME) {
      activate(fn, l->nd->sym);
    }
  }
}

// Is a variable from this one on captured?
static int any_captured(func *fn, int from) {
  for (int i = from; i < fn->nact; i++) {
    if (fn->act[i]->captured) {
      return 1;
    }
  }
  return 0;
}

// The register of a local variable of this function, otherwise -1
static int local_reg(func *fn, lp_node *nd) {
  nd = strip(nd);
  return nd->ntype == LP_NAME && nd->sym && nd->sym->level == fn->level ? nd->sym->slot : -1;
}

// ---- Scopes

// Find a label of the current block
static label *find_label(func *fn, const char *to) {
  for (int i = fn->nlabel-1; i >= fn->sc->nlabel; i--) {
    if (strcmp(fn->labels[i].name, to) == 0) {
      return &fn->labels[i];
    }
  }
  return NULL;
}

// Replace a goto or break now that its target is known
static void finish_jump(func *fn, jump *j, int nact, int to) {
  int end = fn->pc, line = fn->code[j->pc].line;
  fn->pc = j->pc;
  if (j->close) {
    bc_close(fn, line, nact, to);
  } else {
    bc_jump(fn, line, nact, to);
  }
  fn->pc = end;
}

static void open_scope(func *fn, scope *sc) {
  *sc = (scope) { fn->sc, fn->nact, fn->njump, fn->nlabel, 0 };
  fn->sc = sc;
}

static void close_scope(func *fn, int line) {
  scope *sc = fn->sc;
  // Gotos leaving the scope have to close its captured variables
  for (int i = sc->njump; i < fn->njump; i++) {
    jump *j = &fn->jumps[i];
    for (int k = sc->nact; k < j->nact; k++) {
      j->close |= fn->act[k]->captured;
    }
    if (j->nact > sc->nact) {
      j->nact = sc->nact;
    }
  }
  if (any_captured(fn, sc->nact)) {
    bc_close(fn, line, sc->nact, fn->pc+1);
  }
  while (fn->nact > sc->nact) {
    fn->act[--fn->nact]->endpc = fn->pc;
  }
  fn->freereg = fn->nact;
  fn->nlabel = sc->nlabel;
  fn->sc = sc->prev;
  if (fn->sc == NULL) {
    return;
  }
  // They may go to a label before this scope, now that it had none by that name
  int n = sc->njump;
  for (int i = sc->njump; i < fn->njump; i++) {
    jump *j = &fn->jumps[i];
    label *lb = j->name ? find_label(fn, j->name) : NULL;
    if (lb == NULL) {
      fn->jumps[n++] = *j;
      continue;
    }
    j->close |= any_captured(fn, lb->nact);
    finish_jump(fn, j, lb->nact, lb->pc);
  }
  fn->njump = n;
}

static void add_pending(func *fn, lp_node *nd, const char *to) {
  GROW(fn->st, fn->jumps, fn->njump, fn->maxjump);
  int pc = bc_jump(fn, nd->line, fn->nact, NOWHERE);
  fn->jumps[fn->njump++] = (jump) { to, pc, fn->nact, 0, nd };
}

// Point all pending gotos to a name, or breaks, from this scope to here
static void resolve_jumps(func *fn, int from, const char *to, int nact) {
  int n = from;
  for (int i = from; i < fn->njump; i++) {
    jump *j = &fn->jumps[i];
    if (to ? !j->name || strcmp(j->name, to) != 0 : j->name != NULL) {
      fn->jumps[n++] = *j;
      continue;
    }
    if (nact > j->nact) {
      fail(fn->st, j->nd, "goto '%s' jumps into the scope of local '%s'", to,
           fn->act[j->nact]->name);
    }
    finish_jump(fn, j, nact, fn->pc);
  }
  fn->njump = n;
}

// ---- Expressions

// A register for intermediate values: dst if it is the last temporary
static int scratch(func *fn, int dst) {
  return dst >= fn->nact && dst == fn->freereg-1 ? dst : reserve(fn, 1);
}

// Test something before dst has a value, in which case it isn't in use yet
static void cond_before(func *fn, lp_node *nd, int sense, int dst, int *list) {
  int save = fn->freereg;
  if (dst >= fn->nact && dst == fn->freereg-1) {
    fn->freereg = dst;
  }
  cond(fn, nd, sense, list);
  fn->freereg = save;
}

// Get a value into any register, using reg if it's not a local variable
static int operand_in(func *fn, lp_node *nd, int reg) {
  int loc = local_reg(fn, nd);
  if (loc >= 0) {
    return loc;
  }
  expr(fn, nd, reg);
  return reg;
}

static int operand(func *fn, lp_node *nd) {
  int loc = local_reg(fn, nd);
  return loc >= 0 ? loc : operand_in(fn, nd, reserve(fn, 1));
}

static value reg_value(int reg) {
  return (value) { V_REG, reg };
}

static void load_number(func *fn, int line, double num, int dst) {
  value x = { V_INT, is_int(num) ? (int) num : 0 };
  if (!is_int(num) || !bc_can_load(x)) {
    x = (value) { V_NUM, num_const(fn, num) };
  }
  bc_load(fn, line, dst, x);
}

// How to index something: by a string or small integer in the instruction if that is
// possible, otherwise by a register
static int can_index(value key) {
  return bc_can_get_index(key) && bc_can_set_index(key);
}

static value string_key(func *fn, lp_node *nd, int k) {
  value key = { V_STR, k };
  if (!can_index(key)) {
    int reg = reserve(fn, 1);
    bc_load(fn, nd->line, reg, key);
    return reg_value(reg);
  }
  return key;
}

static value number_key(func *fn, lp_node *nd, double num) {
  value key = { V_INT, is_int(num) ? (int) num : 0 };
  if (!is_int(num) || !can_index(key)) {
    int reg = reserve(fn, 1);
    load_number(fn, nd->line, num, reg);
    return reg_value(reg);
  }
  return key;
}

static value expr_key(func *fn, lp_node *nd) {
  lp_node *k = strip(nd);
  if (k->isnum) {
    return number_key(fn, k, k->num);
  } else if (k->ntype == LP_STR) {
    return string_key(fn, k, literal(fn, k));
  }
  return reg_value(operand(fn, k));
}

// The key of an a.b or a[b] node
static value get_key(func *fn, lp_node *key) {
  if (key->ntype == LP_KY2) {
    return string_key(fn, key, name(fn, key->vec[0]));
  }
  return expr_key(fn, key->vec[0]);
}

static void chain(func *fn, lp_node *nd, int dst, int nres);

// Get results into the registers from the next free one, without reserving them
static void multi(func *fn, lp_node *nd, int nres) {
  int reg = reserve(fn, 1);
  if (nd->ntype == LP_ELLI) {
    bc_vararg(fn, nd->line, reg, fn->nparams, nres);
  } else {
    chain(fn, nd, reg, nres);
  }
  fn->freereg = reg;
}

// Get a list of values into the next registers.  Returns 1 if the last one is a
// call or "..." of which all results are kept, which is not in *n
static int open_list(func *fn, lp_node *list, int *n) {
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    if (l->next == NULL && is_multi(l->nd)) {
      multi(fn, l->nd, MULTI);
      return 1;
    }
    expr(fn, l->nd, reserve(fn, 1));
    ++*n;
  }
  return 0;
}

// Get exactly n values into the next registers
static void fixed_list(func *fn, lp_node *list, int n) {
  int line = 0;
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    line = l->nd->line;
    if (n > 1 && l->next == NULL && is_multi(l->nd)) {
      multi(fn, l->nd, n);
      reserve(fn, n);
      return;
    }
    int reg = reserve(fn, 1);
    expr(fn, l->nd, reg);
    if (n > 0) {
      n--;
    } else {
      fn->freereg = reg;
    }
  }
  if (n > 0) {
    nils(fn, line, reserve(fn, n), n);
  }
}

// Emit a call of the function in base, whose self argument may already be there
static void emit_call(func *fn, lp_node *nd, int base, int self, int nres) {
  lp_node *args = nd->vec[nd->sz-1];
  int n = self, open = 0;
  fn->freereg = base+1;
  reserve(fn, FRAME-1+self);
  if (args->ntype == LP_ARG1) {
    open = open_list(fn, args->vec[0], &n);
  } else if (args->ntype != LP_ARG0) {
    expr(fn, args, reserve(fn, 1));
    n++;
  }
  bc_call(fn, nd->line, open, base, n, nres);
  fn->call.open = open;
  fn->call.base = base;
  fn->call.nargs = n;
  fn->call.line = nd->line;
  fn->freereg = base+1;
}

// Calls and indexing.  If nres is not 1 then dst has to be the last register
static void chain(func *fn, lp_node *nd, int dst, int nres) {
  lp_node **list;
  int n = 0, tmp = scratch(fn, dst), cur;
  for (lp_node *p = nd; p->ntype == LP_FC1 || p->ntype == LP_FC2; p = p->vec[0]) {
    n++;
  }
  list = resize(fn->st, NULL, n * sizeof(lp_node *));
  for (int i = 0; i < n; i++, nd = nd->vec[0]) {
    list[i] = nd;
  }
  cur = operand_in(fn, nd, tmp);
  for (int i = n-1; i >= 0; i--) {
    nd = list[i];
    if (is_index(nd)) {
      int to = i == 0 ? dst : tmp;
      fn->freereg = cur == tmp ? tmp+1 : tmp;
      value key = get_key(fn, nd->vec[1]);
      bc_get_index(fn, nd->line, to, cur, key);
      fn->freereg = tmp+1;
      cur = to;
      continue;
    }
    if (nd->ntype == LP_FC2) {
      reserve(fn, FRAME);
      value key = string_key(fn, nd, name(fn, nd->vec[1]));
      bc_move(fn, nd->line, tmp+FRAME, cur);
      bc_get_index(fn, nd->line, tmp, cur, key);
    } else if (cur != tmp) {
      bc_move(fn, nd->line, tmp, cur);
    }
    emit_call(fn, nd, tmp, nd->ntype == LP_FC2, i == 0 ? nres : 1);
    cur = tmp;
    if (i == 0 && dst != tmp) {
      bc_move(fn, nd->line, dst, tmp);
    }
  }
  release(list);
}

// Can a number go in the instruction for an operator, as its left or right operand?
static int constant_operand(func *fn, int op, lp_node *nd, int right, value *res) {
  value num = { V_NUM, 0 }, reg = reg_value(0);
  // Only add it to the constants if there is such an instruction
  if (!nd->isnum || !(right ? bc_can_arith(op, reg, num) : bc_can_arith(op, num, reg))) {
    return 0;
  }
  num.arg = num_const(fn, nd->num);
  *res = num;
  return right ? bc_can_arith(op, reg, num) : bc_can_arith(op, num, reg);
}

// Arithmetic, for all of a + b + c ... at once
static void arith(func *fn, lp_node *nd, int dst) {
  lp_node **list;
  int n = 0, tmp = scratch(fn, dst), cur;
  for (lp_node *p = nd; !p->isnum && is_op(p, ADD, POWER); p = p->vec[0]) {
    n++;
  }
  list = resize(fn->st, NULL, n * sizeof(lp_node *));
  for (int i = 0; i < n; i++, nd = nd->vec[0]) {
    list[i] = nd;
  }
  cur = nd->isnum ? -1 : operand_in(fn, nd, tmp);
  for (int i = n-1; i >= 0; i--) {
    lp_node *rhs = list[i]->vec[1];
    int op = operator(list[i]), to = i == 0 ? dst : tmp, line = list[i]->line;
    value x, y;
    if (cur < 0) {
      if (constant_operand(fn, op, nd, 0, &x)) {
        cur = operand_in(fn, rhs, tmp);
        bc_arith(fn, line, op, to, x, reg_value(cur));
        cur = to;
        fn->freereg = tmp+1;
        continue;
      }
      load_number(fn, nd->line, nd->num, tmp);
      cur = tmp;
    }
    if (!constant_operand(fn, op, rhs, 1, &y)) {
      y = reg_value(cur == tmp ? operand(fn, rhs) : operand_in(fn, rhs, tmp));
    }
    bc_arith(fn, line, op, to, reg_value(cur), y);
    cur = to;
    fn->freereg = tmp+1;
  }
  release(list);
}

static void concat(func *fn, lp_node *nd, int dst) {
  int line = nd->line, base = scratch(fn, dst), last = base;
  expr(fn, nd->vec[0], base);
  for (nd = nd->vec[1]; ; nd = nd->vec[1]) {
    int more = is_op(nd, CONCAT, CONCAT);
    last = reserve(fn, 1);
    expr(fn, more ? nd->vec[0] : nd, last);
    if (!more) {
      break;
    }
  }
  bc_concat(fn, line, dst, base, last);
}

// The operands of a and b and c ..., or the same with "or"
static lp_node **logic_list(func *fn, lp_node *nd, int *n) {
  int op = operator(nd);
  lp_node *p = nd;
  for (*n = 1; is_op(p, op, op); p = p->vec[0]) {
    ++*n;
  }
  lp_node **list = resize(fn->st, NULL, *n * sizeof(lp_node *));
  for (int i = *n-1; i > 0; i--, nd = nd->vec[0]) {
    list[i] = nd->vec[1];
  }
  list[0] = nd;
  return list;
}

static void compare(func *fn, lp_node *nd, int sense, int *list) {
  int op = operator(nd), save = fn->freereg;
  lp_node *l = strip(nd->vec[0]), *r = strip(nd->vec[1]);
  value x, y;
  if (op == EQ || op == NE) {
    if (is_const(l) && !is_const(r)) {
      lp_node *tmp = l;
      l = r;
      r = tmp;
    }
    x = reg_value(operand(fn, l));
    if (r->isnum) {
      y = (value) { V_NUM, num_const(fn, r->num) };
    } else if (r->ntype == LP_STR) {
      y = (value) { V_STR, literal(fn, r) };
    } else if (r->ntype == LP_BOOL) {
      y = (value) { V_PRI, primitive(r) };
    } else {
      y = reg_value(operand(fn, r));
    }
    bc_compare(fn, nd->line, EQ, sense == (op == EQ), x, y);
  } else {
    x = reg_value(operand(fn, l));
    y = reg_value(operand(fn, r));
    bc_compare(fn, nd->line, op, sense, x, y);
  }
  fn->freereg = save;
  add_jump(fn, nd->line, list);
}

// Is this known to be true (1) or false (0), or not known (-1)?
static int truth(lp_node *nd) {
  if (!is_const(nd)) {
    return -1;
  }
  return nd->isnum || nd->ntype == LP_STR || primitive(nd) == TRUE;
}

static int is_boolean(lp_node *nd) {
  return is_op(nd, EQ, GE) || (nd->ntype == LP_UOP && nd->op[0] == 'n');
}

// Jump if a condition is true, for sense 1, or false, for sense 0
static void cond(func *fn, lp_node *nd, int sense, int *list) {
  int save = fn->freereg;
  nd = strip(nd);
  enter(fn->st, nd);
  if (truth(nd) >= 0) {
    if (nd->ntype == LP_STR) {
      literal(fn, nd);  // Check that it is valid
    }
    if (truth(nd) == sense) {
      add_jump(fn, nd->line, list);
    }
  } else if (is_op(nd, AND, OR)) {
    int n, skip = -1, stop = is_op(nd, OR, OR);  // The value which decides it
    lp_node **items = logic_list(fn, nd, &n);
    for (int i = 0; i < n; i++) {
      if (sense == stop || i == n-1) {
        cond(fn, items[i], sense, list);
      } else {
        cond(fn, items[i], stop, &skip);
      }
    }
    patch_here(fn, skip);
    release(items);
  } else if (is_op(nd, EQ, GE)) {
    compare(fn, nd, sense, list);
  } else if (is_boolean(nd)) {
    cond(fn, nd->vec[0], !sense, list);
  } else {
    int reg = operand(fn, nd);
    bc_test(fn, nd->line, sense, reg);
    fn->freereg = save;
    add_jump(fn, nd->line, list);
  }
  leave(fn->st);
}

// If a value is true, or false for sense 0, then store it and jump
static void keep(func *fn, lp_node *nd, int sense, int dst, int *list) {
  int save = fn->freereg, skip = -1;
  nd = strip(nd);
  enter(fn->st, nd);
  if (truth(nd) >= 0) {
    if (truth(nd) == sense) {
      expr(fn, nd, dst);
      add_jump(fn, nd->line, list);
    }
  } else if (is_op(nd, AND, OR)) {
    int n, stop = is_op(nd, OR, OR);
    lp_node **items = logic_list(fn, nd, &n);
    for (int i = 0; i < n; i++) {
      if (sense == stop || i == n-1) {
        keep(fn, items[i], sense, dst, list);
      } else {
        cond_before(fn, items[i], stop, dst, &skip);
      }
    }
    release(items);
  } else if (is_boolean(nd)) {
    cond_before(fn, nd, !sense, dst, &skip);
    bc_load(fn, nd->line, dst, (value) { V_PRI, sense ? TRUE : FALSE });
    add_jump(fn, nd->line, list);
  } else {
    int reg = operand_in(fn, nd, scratch(fn, dst));
    if (reg == dst) {
      bc_test(fn, nd->line, sense, reg);
    } else {
      bc_test_copy(fn, nd->line, sense, dst, reg);
    }
    fn->freereg = save;
    add_jump(fn, nd->line, list);
  }
  patch_here(fn, skip);
  leave(fn->st);
}

static void logic(func *fn, lp_node *nd, int dst) {
  int n, done = -1, stop = is_op(nd, OR, OR);
  lp_node **items = logic_list(fn, nd, &n);
  for (int i = 0; i < n-1; i++) {
    keep(fn, items[i], stop, dst, &done);
  }
  expr(fn, items[n-1], dst);
  patch_here(fn, done);
  release(items);
}

static void boolean(func *fn, lp_node *nd, int dst) {
  int no = -1, done = -1;
  cond_before(fn, nd, 0, dst, &no);
  bc_load(fn, nd->line, dst, (value) { V_PRI, TRUE });
  add_jump(fn, nd->line, &done);
  patch_here(fn, no);
  bc_load(fn, nd->line, dst, (value) { V_PRI, FALSE });
  patch_here(fn, done);
}

// ---- Tables

// Write a key or value of a constant table
static void put_item(state *st, buffer *b, lp_node *nd) {
  nd = strip(nd);
  if (nd->isnum) {
    bc_put_ktab_num(st, b, nd->num);
  } else if (nd->ntype == LP_BOOL) {
    bc_put_ktab_pri(st, b, primitive(nd));
  } else {
    size_t len = nd->len;
    const char *str = nd->ntype == LP_NAME ? nd->val : string_value(st, nd, &len);
    bc_put_ktab_str(st, b, str, len);
  }
}

static int is_nil(lp_node *nd) {
  nd = strip(nd);
  return nd->ntype == LP_BOOL && primitive(nd) == NIL;
}

static int is_field(lp_node *nd) {
  return nd->ntype == LP_FLD1 || nd->ntype == LP_FLD2;
}

static int hash_bits(int n) {
  int bits = 0;
  if (n == 1) {
    return 1;
  }
  while (bits < TNEW_MAX_BITS && (1 << bits) < n) {
    bits++;
  }
  return bits;
}

static void table(func *fn, lp_node *nd, int dst) {
  lp_item *items = nd->ntype == LP_TBL1 ? nd->vec[0]->lnd : NULL;
  int tab = scratch(fn, dst), narr = 0, nhash = 0, nconst = 0, open = 0, copy, idx = 0;
  int fixed = 1;  // Can all of the fields be put in a constant table?

  for (lp_item *l = items; l != NULL; l = l->next) {
    if (is_field(l->nd)) {
      lp_node *key = strip(l->nd->vec[0]), *val = strip(l->nd->vec[1]);
      nhash++;
      // The order matters for keys like [1], which may also be an item
      fixed &= is_const(val) && !is_nil(val) && (key->ntype == LP_NAME ?
               l->nd->ntype == LP_FLD2 : key->ntype == LP_STR);
    } else if (l->next == NULL && is_multi(l->nd)) {
      open = 1;
    } else {
      narr++;
      nconst += is_const(strip(l->nd)) && !is_nil(l->nd);
    }
  }
  copy = fixed && nhash + nconst > 0;
  if (copy) {
    state *st = fn->st;
    buffer b = { 0 };
    bc_put_ktab(st, &b, narr ? narr+1 : 0, nhash);
    if (narr) {
      bc_put_ktab_pri(st, &b, NIL);  // Index 0
    }
    for (lp_item *l = items; l != NULL; l = l->next) {
      if (!is_field(l->nd) && idx < narr) {
        idx++;
        if (is_const(strip(l->nd))) {
          put_item(st, &b, l->nd);
        } else {
          bc_put_ktab_pri(st, &b, NIL);
        }
      }
    }
    for (lp_item *l = items; l != NULL; l = l->next) {
      if (is_field(l->nd)) {
        put_item(st, &b, l->nd->vec[0]);
        put_item(st, &b, l->nd->vec[1]);
      }
    }
    int k = append_const(fn, &fn->gc, (konst) { KGC_TAB, b.p, b.n, 0 });
    bc_copy_table(fn, nd->line, tab, k);
  } else {
    int size = narr || open ? narr+1 : 0;
    if (size > 0 && size < TNEW_MIN) {
      size = TNEW_MIN;
    } else if (size > TNEW_MAX) {
      size = TNEW_MAX;
    }
    bc_new_table(fn, nd->line, tab, size, hash_bits(nhash));
  }

  idx = 0;
  for (lp_item *l = items; l != NULL; l = l->next) {
    lp_node *it = l->nd, *val = it;
    value key;
    if (is_field(it)) {
      if (copy) {
        continue;
      }
      val = it->vec[1];
      key = it->ntype == LP_FLD2 ? string_key(fn, it, name(fn, it->vec[0]))
                              : expr_key(fn, it->vec[0]);
    } else {
      idx++;
      if (l->next == NULL && open) {
        // The number is stored with this offset
        multi(fn, it, MULTI);
        bc_set_multi(fn, it->line, tab+1, num_const(fn, TSETM_BIAS + idx));
        break;
      }
      if (copy && is_const(strip(it))) {
        continue;
      }
      key = number_key(fn, it, idx);
    }
    int reg = operand(fn, val);
    bc_set_index(fn, it->line, tab, key, reg);
    fn->freereg = tab+1;
  }
  if (tab != dst) {
    bc_move(fn, nd->line, dst, tab);
  }
}

// Get the value of an expression into a register, which has to be reserved
static void expr(func *fn, lp_node *nd, int dst) {
  int save = fn->freereg, line;
  nd = strip(nd);
  line = nd->line;
  enter(fn->st, nd);
  if (nd->isnum) {
    load_number(fn, line, nd->num, dst);
  } else switch(nd->ntype) {
    case LP_BOOL:
      bc_load(fn, line, dst, (value) { V_PRI, primitive(nd) });
      break;
    case LP_STR:
      bc_load(fn, line, dst, (value) { V_STR, literal(fn, nd) });
      break;
    case LP_NUM:
      bc_load(fn, line, dst, (value) { V_CDAT, cdata(fn, nd, 0) });
      break;
    case LP_ELLI:
      bc_vararg(fn, line, dst, fn->nparams, 1);
      break;
    case LP_NAME:
      if (nd->sym == NULL) {
        bc_get_global(fn, line, dst, name(fn, nd));
      } else if (nd->sym->level != fn->level) {
        bc_get_upval(fn, line, dst, upvalue(fn, nd, nd->sym));
      } else if (nd->sym->slot != dst) {
        bc_move(fn, line, dst, nd->sym->slot);
      }
      break;
    case LP_FDEF:
      function(fn, nd, nd->vec[0], 0, dst);
      break;
    case LP_TBL0:
    case LP_TBL1:
      table(fn, nd, dst);
      break;
    case LP_FC1:
    case LP_FC2:
      chain(fn, nd, dst, 1);
      break;
    case LP_UOP: {
      lp_node *arg = strip(nd->vec[0]);
      if (nd->op[0] == 'n' && (truth(arg) >= 0 || is_boolean(arg) || is_op(arg, AND, OR))) {
        boolean(fn, nd, dst);
        break;
      }
      int negate = 0;
      for (arg = nd; arg->ntype == LP_UOP && arg->op[0] == '-'; arg = strip(arg->vec[0])) {
        negate = !negate;
      }
      if (arg != nd && arg->ntype == LP_NUM && !arg->isnum) {
        bc_load(fn, line, dst, (value) { V_CDAT, cdata(fn, arg, negate) });
      } else {
        arg = strip(nd->vec[0]);
        int reg = operand_in(fn, arg, scratch(fn, dst));
        bc_unary(fn, line, nd->op[0], dst, reg);
      }
      break;
    }
    default:
      if (is_op(nd, ADD, POWER)) {
        arith(fn, nd, dst);
      } else if (is_op(nd, CONCAT, CONCAT)) {
        concat(fn, nd, dst);
      } else if (is_op(nd, EQ, GE)) {
        boolean(fn, nd, dst);
      } else {
        logic(fn, nd, dst);
      }
      break;
  }
  fn->freereg = save;
  leave(fn->st);
}

// ---- Statements

// Something to assign to.  obj is a register if it is indexed, otherwise -1
struct target {
  lp_node *nd;
  int obj;
  value key;
};

// Number upvalues in the order of the source, as debug.getupvalue shows it
static void touch(func *fn, lp_node *nd) {
  if (nd->sym && nd->sym->level != fn->level) {
    upvalue(fn, nd, nd->sym);
  }
}

static void store(func *fn, int line, target *t, int reg) {
  lp_var *v = t->nd->sym;
  if (t->obj >= 0) {
    bc_set_index(fn, line, t->obj, t->key, reg);
  } else if (v == NULL) {
    bc_set_global(fn, line, name(fn, t->nd), reg);
  } else if (v->level != fn->level) {
    bc_set_upval(fn, line, upvalue(fn, t->nd, v), reg_value(reg));
  } else if (v->slot != reg) {
    bc_move(fn, line, v->slot, reg);
  }
}

// Copy a register if it is a local variable which is about to be assigned to
static int protect(func *fn, int line, int reg, lp_node *vars) {
  for (lp_item *l = vars->lnd; l != NULL; l = l->next) {
    if (l->nd->ntype == LP_NAME && local_reg(fn, l->nd) == reg) {
      int tmp = reserve(fn, 1);
      bc_move(fn, line, tmp, reg);
      return tmp;
    }
  }
  return reg;
}

static void assign(func *fn, lp_node *nd) {
  lp_node *vars = nd->vec[0], *vals = nd->vec[1];
  int n = 0, i = 0, many = vars->lnd->next != NULL;
  for (lp_item *l = vars->lnd; l != NULL; l = l->next) {
    n++;
  }
  target *list = zalloc(fn->st, n * sizeof(target));
  for (lp_item *l = vars->lnd; l != NULL; l = l->next, i++) {
    list[i].nd = l->nd;
    list[i].obj = -1;
    if (l->nd->ntype == LP_NAME) {
      touch(fn, l->nd);
    } else {
      list[i].obj = operand(fn, l->nd->vec[0]);
      if (many) {
        list[i].obj = protect(fn, l->nd->line, list[i].obj, vars);
      }
      list[i].key = get_key(fn, l->nd->vec[1]);
      if (many && list[i].key.kind == V_REG) {
        list[i].key.arg = protect(fn, l->nd->line, list[i].key.arg, vars);
      }
    }
  }
  if (!many && vals->lnd->next == NULL) {
    lp_node *val = strip(vals->lnd->nd);
    lp_var *v = vars->lnd->nd->ntype == LP_NAME ? vars->lnd->nd->sym : NULL;
    if (v != NULL && v->level == fn->level) {
      expr(fn, val, v->slot);
    } else if (v != NULL && is_const(val)) {
      int up = upvalue(fn, vars->lnd->nd, v);
      if (val->isnum) {
        bc_set_upval(fn, nd->line, up, (value) { V_NUM, num_const(fn, val->num) });
      } else if (val->ntype == LP_STR) {
        bc_set_upval(fn, nd->line, up, (value) { V_STR, literal(fn, val) });
      } else {
        bc_set_upval(fn, nd->line, up, (value) { V_PRI, primitive(val) });
      }
    } else {
      store(fn, nd->line, list, operand(fn, val));
    }
  } else {
    int reg = fn->freereg;
    fixed_list(fn, vals, n);
    while (--n >= 0) {
      store(fn, nd->line, &list[n], reg+n);
    }
  }
  release(list);
}

static void close_all(func *fn, int line) {
  if (any_captured(fn, 0)) {
    bc_close(fn, line, 0, fn->pc+1);
  }
}

static void emit_return(func *fn, lp_node *nd) {
  int line = nd->line, n = 0;
  if (nd->ntype != LP_RETN1) {
    close_all(fn, line);
    bc_return_none(fn, line);
    return;
  }
  lp_node *list = nd->vec[0], *val = list->lnd->nd;
  if (list->lnd->next == NULL && is_call(val)) {
    // Turn this into a tail call
    multi(fn, val, MULTI);
    fn->pc--;
    close_all(fn, fn->call.line);
    bc_tail_call(fn, fn->call.line, fn->call.open, fn->call.base, fn->call.nargs);
  } else if (list->lnd->next == NULL && !is_multi(val)) {
    int reg = operand(fn, val);
    close_all(fn, line);
    bc_return_one(fn, line, reg);
  } else {
    int first = fn->freereg, open = open_list(fn, list, &n);
    close_all(fn, line);
    bc_return(fn, line, open, first, n);
  }
}

static void block_in(func *fn, lp_node *list, int line) {
  scope sc;
  open_scope(fn, &sc);
  statements(fn, list);
  close_scope(fn, line);
}

// Does a block always end by going somewhere else?
static int ends_in_jump(lp_node *list) {
  if (list->last == NULL) {
    return 0;
  }
  switch(list->last->nd->ntype) {
    case LP_RETN0:
    case LP_RETN1:
    case LP_BRK:
    case LP_GOTO:
      return 1;
    default:
      return 0;
  }
}

static void if_part(func *fn, lp_node *test, lp_node *body, int more, int *done, int line) {
  int no = -1;
  cond(fn, test, 0, &no);
  block_in(fn, body, line);
  if (more && !ends_in_jump(body)) {
    add_jump(fn, line, done);
  }
  patch_here(fn, no);
}

static void if_stat(func *fn, lp_node *nd) {
  int done = -1, has_else = nd->ntype == LP_IF2 || nd->ntype == LP_IF4;
  int has_elif = nd->ntype == LP_IF3 || nd->ntype == LP_IF4;
  if_part(fn, nd->vec[0], nd->vec[1], has_else || has_elif, &done, nd->line);
  if (has_elif) {
    for (lp_item *l = nd->vec[2]->lnd; l != NULL; l = l->next) {
      if_part(fn, l->nd->vec[0], l->nd->vec[1], has_else || l->next, &done, l->nd->line);
    }
  }
  if (has_else) {
    block_in(fn, nd->vec[nd->sz-1], nd->endline);
  }
  patch_here(fn, done);
}

static void end_loop(func *fn, int line) {
  int from = fn->sc->njump;
  close_scope(fn, line);
  resolve_jumps(fn, from, NULL, fn->nact);
}

static void while_loop(func *fn, lp_node *nd) {
  scope sc;
  int start = fn->pc, done = -1, loop;
  open_scope(fn, &sc);
  cond(fn, nd->vec[0], 0, &done);
  loop = bc_loop(fn, nd->line, fn->nact, NOWHERE);
  block_in(fn, nd->vec[1], nd->endline);
  bc_jump(fn, nd->line, fn->nact, start);
  patch_here(fn, done);
  set_target(fn, loop, fn->pc);
  end_loop(fn, nd->endline);
}

static void repeat_loop(func *fn, lp_node *nd) {
  scope sc, body;
  int again = -1, done = -1, loop;
  open_scope(fn, &sc);
  loop = bc_loop(fn, nd->line, fn->nact, NOWHERE);
  open_scope(fn, &body);
  body.is_repeat = 1;
  statements(fn, nd->vec[0]);
  fn->freereg = fn->nact;
  if (any_captured(fn, body.nact)) {
    // These are closed on both ways out
    cond(fn, nd->vec[1], 1, &done);
    bc_close(fn, nd->endline, body.nact, loop);
    patch_here(fn, done);
  } else {
    cond(fn, nd->vec[1], 0, &again);
    patch(fn, again, loop);
  }
  close_scope(fn, nd->endline);
  set_target(fn, loop, fn->pc);
  end_loop(fn, nd->endline);
}

static void numeric_loop(func *fn, lp_node *nd) {
  scope sc, body;
  int base = fn->freereg, start;
  open_scope(fn, &sc);
  for (int i = 1; i <= 3; i++) {
    int reg = reserve(fn, 1);
    if (i < nd->sz-1) {
      expr(fn, nd->vec[i], reg);
    } else {
      load_number(fn, nd->line, 1, reg);
    }
  }
  activate_hidden(fn, VAR_FOR_IDX);
  activate_hidden(fn, VAR_FOR_STOP);
  activate_hidden(fn, VAR_FOR_STEP);
  start = bc_for_start(fn, nd->line, base, NOWHERE);
  open_scope(fn, &body);
  reserve(fn, 1);
  activate(fn, nd->vec[0]->sym);
  statements(fn, nd->vec[nd->sz-1]);
  close_scope(fn, nd->endline);
  bc_for_next(fn, nd->line, base, start+1);
  set_target(fn, start, fn->pc);
  end_loop(fn, nd->endline);
}

// Guess if a loop uses next, which is faster with other instructions.  They fall
// back to the usual ones if it turns out not to
static int uses_next(lp_node *list) {
  lp_node *nd = list->lnd->nd;
  if (nd->ntype == LP_FC1 && !is_index(nd)) {
    nd = nd->vec[0];
    return nd->ntype == LP_NAME && strcmp(nd->val, "pairs") == 0;
  }
  return nd->ntype == LP_NAME && strcmp(nd->val, "next") == 0;
}

static void generic_loop(func *fn, lp_node *nd) {
  scope sc, body;
  int base = fn->freereg + 3, start, nvars = 0, next;
  for (lp_item *l = nd->vec[0]->lnd; l != NULL; l = l->next) {
    nvars++;
  }
  next = nvars <= MAX_NEXT_VARS && uses_next(nd->vec[1]);
  open_scope(fn, &sc);
  fixed_list(fn, nd->vec[1], 3);
  activate_hidden(fn, VAR_FOR_GEN);
  activate_hidden(fn, VAR_FOR_STATE);
  activate_hidden(fn, VAR_FOR_CTL);
  // The iterator is called from here
  reserve(fn, FRAME+2);
  fn->freereg = base;
  start = bc_iter_start(fn, nd->line, next, base, NOWHERE);
  open_scope(fn, &body);
  reserve(fn, nvars);
  activate_list(fn, nd->vec[0]);
  statements(fn, nd->vec[2]);
  close_scope(fn, nd->endline);
  set_target(fn, start, fn->pc);
  bc_iter_call(fn, nd->line, next, base, nvars);
  bc_iter_next(fn, nd->line, base, start+1);
  end_loop(fn, nd->endline);
}

static void goto_stat(func *fn, lp_node *nd) {
  label *lb = find_label(fn, nd->vec[0]->val);
  if (lb == NULL) {
    add_pending(fn, nd, nd->vec[0]->val);
    return;
  }
  // This lets the JIT compiler know that it is a loop.  It has no end to jump to
  bc_loop(fn, nd->line, lb->nact, fn->pc);
  if (any_captured(fn, lb->nact)) {
    bc_close(fn, nd->line, lb->nact, lb->pc);
  } else {
    bc_jump(fn, nd->line, lb->nact, lb->pc);
  }
}

static void label_stat(func *fn, lp_item *stat) {
  lp_node *nd = stat->nd;
  const char *to = nd->vec[0]->val;
  int nact = fn->nact;
  if (find_label(fn, to)) {
    fail(fn->st, nd, "duplicate label '%s'", to);
  }
  while (stat != NULL && stat->nd->ntype == LP_LABL) {
    stat = stat->next;
  }
  if (stat == NULL && !fn->sc->is_repeat) {
    // At the end of a block its local variables are no longer in scope
    nact = fn->sc->nact;
  }
  GROW(fn->st, fn->labels, fn->nlabel, fn->maxlabel);
  fn->labels[fn->nlabel++] = (label) { to, fn->pc, nact };
  resolve_jumps(fn, fn->sc->njump, to, nact);
}

// function a.b.c:d() ... end
static void function_stat(func *fn, lp_node *nd) {
  int memb = nd->vec[0]->ntype == LP_MEMB, reg;
  lp_item *l = (memb ? nd->vec[0]->vec[0] : nd->vec[0])->lnd;
  lp_node *last = memb ? nd->vec[0]->vec[1] : NULL;
  target t = { l->nd, -1, reg_value(0) };
  if (l->next == NULL && !memb) {
    reg = local_reg(fn, l->nd);
    touch(fn, l->nd);
    if (reg < 0) {
      reg = reserve(fn, 1);
    }
    function(fn, nd, nd->vec[1], 0, reg);
    store(fn, nd->line, &t, reg);
    return;
  }
  t.obj = operand(fn, l->nd);
  for (l = l->next; l != NULL; l = l->next) {
    if (l->next == NULL && !memb) {
      last = l->nd;
      break;
    }
    int save = fn->freereg, to = t.obj >= fn->nact ? t.obj : reserve(fn, 1);
    value key = string_key(fn, l->nd, name(fn, l->nd));
    bc_get_index(fn, l->nd->line, to, t.obj, key);
    t.obj = to;
    fn->freereg = to >= save ? to+1 : save;
  }
  t.key = string_key(fn, last, name(fn, last));
  reg = reserve(fn, 1);
  function(fn, nd, nd->vec[1], memb, reg);
  store(fn, nd->line, &t, reg);
}

static void statement(func *fn, lp_item *stat) {
  lp_node *nd = stat->nd;
  int n = 0;
  switch(nd->ntype) {
    case LP_ASSN:
      assign(fn, nd);
      break;
    case LP_FC1:
    case LP_FC2:
      multi(fn, nd, 0);
      break;
    case LP_LABL:
      label_stat(fn, stat);
      break;
    case LP_BRK:
      add_pending(fn, nd, NULL);
      break;
    case LP_GOTO:
      goto_stat(fn, nd);
      break;
    case LP_DO:
      block_in(fn, nd->vec[0], nd->endline);
      break;
    case LP_WHILE:
      while_loop(fn, nd);
      break;
    case LP_REPEAT:
      repeat_loop(fn, nd);
      break;
    case LP_IF1:
    case LP_IF2:
    case LP_IF3:
    case LP_IF4:
      if_stat(fn, nd);
      break;
    case LP_FOR1:
    case LP_FOR2:
      numeric_loop(fn, nd);
      break;
    case LP_FOR3:
      generic_loop(fn, nd);
      break;
    case LP_FUNC:
      function_stat(fn, nd);
      break;
    case LP_LFUNC:
      n = reserve(fn, 1);
      activate(fn, nd->vec[0]->sym);
      function(fn, nd, nd->vec[1], 0, n);
      break;
    case LP_LOCL:
    case LP_LOCA:
      for (lp_item *l = nd->vec[0]->lnd; l != NULL; l = l->next) {
        n++;
      }
      if (nd->ntype == LP_LOCL) {
        nils(fn, nd->line, reserve(fn, n), n);
      } else {
        fixed_list(fn, nd->vec[1], n);
      }
      activate_list(fn, nd->vec[0]);
      break;
    default:
      emit_return(fn, nd);
      break;
  }
}

static void statements(func *fn, lp_node *list) {
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    enter(fn->st, l->nd);
    statement(fn, l);
    fn->freereg = fn->nact;
    leave(fn->st);
  }
}

// ---- Functions

// Add a function to the output
static void finish_function(func *fn) {
  state *st = fn->st;
  buffer b = { 0 }, dbg = { 0 };
  if (!st->strip) {
    int num = fn->last - fn->first;
    bc_put_debug(st, &dbg, fn, num < 256 ? 1 : num < 65536 ? 2 : 4);
  }
  bc_put_proto(st, &b, fn, st->strip, &dbg);
  bc_put_function(st, &st->out, &b);
  release(b.p);
  if (dbg.p) {
    release(dbg.p);
  }
}

// Generate a function, and add it to the output
static void body(func *fn, lp_node *list) {
  lp_node end = { .ntype = LP_RETN0, .line = fn->last };
  statements(fn, list);
  if (list->last == NULL || (list->last->nd->ntype != LP_RETN0 &&
                             list->last->nd->ntype != LP_RETN1)) {
    emit_return(fn, &end);
  }
  for (int i = 0; i < fn->njump; i++) {
    jump *j = &fn->jumps[i];
    if (j->name) {
      fail(fn->st, j->nd, "no visible label '%s' for goto", j->name);
    }
    fail(fn->st, j->nd, "no loop to break");
  }
  while (fn->nact > 0) {
    fn->act[--fn->nact]->endpc = fn->pc;
  }
  finish_function(fn);
}

static func *new_func(state *st, func *parent, int first, int last) {
  func *fn = zalloc(st, sizeof(func));
  fn->st = st;
  fn->parent = parent;
  fn->level = parent ? parent->level+1 : 0;
  fn->first = first;
  fn->last = last;
  fn->framesize = 1;
  bc_append(fn, first, 0);  // The header, which is not part of the file
  return fn;
}

static void free_func(func *fn) {
  void *parts[] = { fn->code, fn->gc.list, fn->gc.hash, fn->num.list, fn->num.hash,
                    fn->vars, fn->jumps, fn->labels, fn };
  for (size_t i = 0; i < sizeof(parts)/sizeof(parts[0]); i++) {
    if (parts[i]) {
      release(parts[i]);
    }
  }
}

static void function(func *fn, lp_node *nd, lp_node *fbody, int self, int dst) {
  func *new = new_func(fn->st, fn, nd->line, fbody->endline);
  scope sc;
  open_scope(new, &sc);
  if (self) {
    reserve(new, 1);
    activate(new, fbody->sym);
  }
  if (fbody->ntype == LP_FBOD2) {
    lp_node *pars = fbody->vec[0];
    if (pars->ntype == LP_ELLI) {
      new->vararg = 1;
    } else {
      activate_list(new, pars);
      reserve(new, new->nact - new->freereg);
      new->vararg = pars->last->nd->ntype == LP_ELLI;
    }
  }
  new->nparams = new->nact;
  body(new, fbody->vec[fbody->sz-1]);
  fn->ffi |= new->ffi;
  free_func(new);
  fn->has_child = 1;
  bc_closure(fn, nd->line, dst, append_const(fn, &fn->gc, (konst) { .type = KGC_CHILD }));
}

int write_bytecode(FILE *fl, lp_node *tree, const char *name, int last, int strip,
                   bc_error *err) {
  state *st = calloc(1, sizeof(state));
  if (st == NULL) {
    *err = (bc_error) { 1, 1, "not enough memory" };
    return 1;
  }
  volatile int status = 1;  // As it is set after setjmp
  st->err = err;
  st->strip = strip != 0;
  st->mem.prev = st->mem.next = &st->mem;
  if (setjmp(st->fail) == 0) {
    rfunc rfn = { NULL, 0, 1 };
    scope sc;
    st->rfn = &rfn;
    resolve(st, tree);

    // A file name starts with "@", other names with "="
    bc_put_header(st, &st->out, st->strip, st->ffi, name[0] == '<' ? "=" : "@", name);
    func *fn = new_func(st, NULL, 0, last);
    fn->vararg = 1;
    open_scope(fn, &sc);
    body(fn, tree);
    bc_put_end(st, &st->out);
    fwrite(st->out.p, 1, st->out.n, fl);
    status = 0;
  }
  while (st->mem.next != &st->mem) {
    release(st->mem.next + 1);
  }
  free(st);
  return status;
}
