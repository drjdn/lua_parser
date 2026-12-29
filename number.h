//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _NUMBER_H_
#define _NUMBER_H_

#include <stdint.h>

typedef struct number number;

// NUM_LARGE is for an integer which doesn't fit in 64 bits, and NUM_NOMEM for lack of memory
enum { NUM_DOUBLE, NUM_I64, NUM_U64, NUM_COMPLEX, NUM_LARGE, NUM_NOMEM };

struct number {
  int type;
  double num;     // For NUM_DOUBLE, or the imaginary part for NUM_COMPLEX
  uint64_t bits;  // For NUM_I64 and NUM_U64
};

// The value of a number which the scanner has accepted.  As well as those of Lua 5.2 there
// are LuaJIT's 0b101, 1LL, 1ULL and 1i.  This doesn't depend on the locale
number parse_number(const char *s);

#endif // _NUMBER_H_
