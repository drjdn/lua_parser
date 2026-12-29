//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <locale.h>
#include <stdlib.h>
#include <string.h>
#include "number.h"

// As for strtod, but always with "." as the decimal point.  Returns 0 if out of memory
static int c_strtod(const char *s, double *num) {
  locale_t loc = newlocale(LC_ALL_MASK, "C", (locale_t) 0);
  if (loc == (locale_t) 0) {
    return 0;
  }
  locale_t old = uselocale(loc);  // Only for this thread
  *num = strtod(s, NULL);
  uselocale(old);
  freelocale(loc);
  return 1;
}

static int digit(int c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  c |= 0x20;
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
}

// Returns 0 if it doesn't fit
static int integer(const char *s, int base, uint64_t *res) {
  *res = 0;
  for (int d; (d = digit(*s)) < base; s++) {
    if (*res > (UINT64_MAX - d) / base) {
      return 0;
    }
    *res = *res * base + d;
  }
  return 1;
}

number parse_number(const char *s) {
  number n = { NUM_DOUBLE, 0, 0 };
  int prefix = s[0] == '0' ? s[1] | 0x20 : 0;
  int base = prefix == 'x' ? 16 : prefix == 'b' ? 2 : 10;
  int last = s[strlen(s)-1] | 0x20;
  if (last == 'l' || last == 'u') {
    n.type = strpbrk(s, "uU") ? NUM_U64 : NUM_I64;
  } else if (last == 'i') {
    n.type = NUM_COMPLEX;
  }
  if (base == 2 || n.type == NUM_I64 || n.type == NUM_U64) {
    if (!integer(base == 10 ? s : s+2, base, &n.bits)) {
      n.type = NUM_LARGE;
    }
    n.num = n.bits;
  } else if (!c_strtod(s, &n.num)) {
    n.type = NUM_NOMEM;
  }
  return n;
}
