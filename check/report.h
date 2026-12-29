// Prints the results of checks, in color if possible

#include "color.h"

static inline const char *fail_text(void) {
  return use_color(stdout) ? RED "FAIL" RESET : "FAIL";
}

static inline void print_totals(const char *name, int total, int failed) {
  int color = use_color(stdout);
  printf("%s: %d checks, %s%d failed%s\n", name, total,
         color ? (failed ? RED : GREEN) : "", failed, color ? RESET : "");
}
