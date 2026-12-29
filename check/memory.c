// Checks that nothing crashes, and that there is always an error, if memory runs out.  Each
// allocation is made to fail in turn.  Linked with --wrap, so that these are called instead

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver.h"
#include "report.h"

void *__real_malloc(size_t size);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *old, size_t size);

static int count, fail_at = -1, fail_all;

static int fails(void) {
  int n = count++;
  return fail_at >= 0 && (n == fail_at || (fail_all && n > fail_at));
}

void *__wrap_malloc(size_t size) {
  return fails() ? NULL : __real_malloc(size);
}

void *__wrap_calloc(size_t n, size_t size) {
  return fails() ? NULL : __real_calloc(n, size);
}

void *__wrap_realloc(void *old, size_t size) {
  return fails() ? NULL : __real_realloc(old, size);
}

// Returns 1 on success, 0 if there was an error, or -1 if that wasn't reported properly
static int run(const char *src, int what) {
  int err = -1;
  size_t len;
  char *res = NULL;
  lp_module *mod = new_mod_from_string(src);
  if (mod == NULL) {
    return 0;
  }
  if (what == 0) {
    err = parse_mod_tree(mod);
  } else if (what == 1) {
    res = parse_mod_str(mod, &err);
  } else {
    res = parse_mod_bytecode(mod, 0, &len, &err);
  }
  int ok = err == 0 ? (what == 0 || res != NULL) && mod->root != NULL
                    : res == NULL && mod->err != NULL && strstr(mod->err, "memory");
  free(res);
  delete_mod(mod);
  return !ok ? -1 : err == 0;
}

int main(void) {
  static const char *names[] = { "parse_mod_tree", "parse_mod_str", "parse_mod_bytecode" };
  int total = 0, failed = 0;
  // Enough to need more than one of everything
  char *src = malloc(200000), *s = src;
  s += sprintf(s, "local t = {}\n\n");
  for (int i = 0; i < 300; i++) {
    s += sprintf(s, "-- comment %d\nt.a%d = {%d, x = 'y%d', f(a.b.c + %d.5 * -t)} --[[z]]\n\n",
                 i, i, i, i, i);
  }
  s += sprintf(s, "%s", "if t then while x do goto l end ::l:: end x = [[");
  memset(s, 'x', 40000);
  strcpy(s+40000, "]] return function(...) return t, 1LL, ... end");

  for (int what = 0; what < 3; what++) {
    for (fail_all = 0; fail_all < 2; fail_all++) {
      int res = 0, failures = 0;
      for (int n = 0; res == 0; n++) {
        count = 0;
        fail_at = n;
        res = run(src, what);
        fail_at = -1;
        failures += res == 0;
      }
      total++;
      // If nothing failed then the functions above aren't being used
      if (res < 0 || failures < 10) {
        printf("%s %s: %s allocation %d\n", fail_text(), names[what],
               res < 0 ? "no error after failure of" : "succeeded without", failures);
        failed++;
      }
    }
  }
  free(src);
  print_totals("memory", total, failed);
  return failed != 0;
}
