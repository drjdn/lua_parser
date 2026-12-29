// Checks the result, error code and error message of parse_mod_str

#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver.h"
#include "report.h"

static int check(const char *src, const char *want, const char *want_msg) {
  int err = -1;
  lp_module *mod = new_mod_from_string(src);
  char *got = parse_mod_str(mod, &err);
  int ok = want ? (err == 0 && got && strcmp(got, want) == 0 && !mod->err)
                : (err > 0 && !got && mod->err && strcmp(mod->err, want_msg) == 0);
  if (!ok) {
    printf("%s parse_mod_str(\"%s\"): err=%d, result=%s, message=%s\n", fail_text(), src,
           err, got ? got : "NULL", mod->err ? mod->err : "NULL");
  }
  free(got);
  delete_mod(mod);
  return !ok;
}

static int check_bytecode(void) {
  int failed = 0;
  const char *srcs[] = { "return 1", "goto x" };
  const char *errs[] = { NULL, "<string>:1:1: no visible label 'x' for goto\n  goto x\n  ^" };
  for (int i = 0; i < 2; i++) {
    int err = -1;
    size_t len = 0;
    lp_module *mod = new_mod_from_string(srcs[i]);
    char *got = parse_mod_bytecode(mod, 1, &len, &err);
    int ok = errs[i] ? err > 0 && !got && mod->err && strcmp(mod->err, errs[i]) == 0
                     : err == 0 && got && len > 5 && memcmp(got, "\x1bLJ\x02", 4) == 0;
    if (!ok) {
      printf("%s bytecode of \"%s\": err=%d, message=%s\n", fail_text(), srcs[i], err,
             mod->err ? mod->err : "NULL");
      failed++;
    }
    free(got);
    delete_mod(mod);
  }
  return failed;
}

// A read error must be returned, not end the program
static int check_unreadable(void) {
  int err = -1;
  lp_module *mod = new_mod_from_file(".");
  if (mod == NULL) {
    return 0;  // Some systems refuse to open a directory
  }
  mod->quiet = 1;  // Don't print the error, which is expected
  char *got = parse_mod_str(mod, &err);
  int ok = err > 0 && !got && mod->err && strstr(mod->err, "read error: ");
  if (!ok) {
    printf("%s reading a directory: err=%d, message=%s\n", fail_text(), err,
           mod->err ? mod->err : "NULL");
  }
  free(got);
  delete_mod(mod);
  return !ok;
}

static int check_tree(void) {
  lp_module *mod = new_mod_from_string("f(1)");
  int ok = parse_mod_tree(mod) == 0 && mod->root && mod->root->ntype == LP_SLST &&
           mod->root->lnd->nd->ntype == LP_FC1 && !mod->err;
  delete_mod(mod);
  mod = new_mod_from_string("f(");
  ok = ok && parse_mod_tree(mod) != 0 && !mod->root && mod->err && mod->incomplete;
  delete_mod(mod);
  if (!ok) {
    printf("%s parse_mod_tree\n", fail_text());
  }
  return !ok;
}

// Numbers must not depend on the locale.  This needs one with a decimal comma
static int check_locale(void) {
  static const char *names[] = { "de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "es_ES.UTF-8",
                                 "it_IT.UTF-8", "pt_BR.UTF-8", "nl_NL.UTF-8", "ru_RU.UTF-8" };
  char *res[2];
  size_t len[2];
  int err, found = 0;
  for (int i = 0; i < 2; i++) {
    lp_module *mod = new_mod_from_string("return 1.5, 2.5e3, 0x1.8p1, 3.5i");
    res[i] = parse_mod_bytecode(mod, 1, &len[i], &err);
    delete_mod(mod);
    for (size_t k = 0; i == 0 && !found && k < sizeof(names)/sizeof(names[0]); k++) {
      found = setlocale(LC_ALL, names[k]) && strtod("1.5", NULL) == 1;
    }
  }
  setlocale(LC_ALL, "C");
  if (!found) {
    printf("note: no locale with a decimal comma is installed, so this isn't tested\n");
  }
  int ok = res[0] && res[1] && len[0] == len[1] && memcmp(res[0], res[1], len[0]) == 0;
  if (!ok) {
    printf("%s bytecode depends on the locale\n", fail_text());
  }
  free(res[0]);
  free(res[1]);
  return !ok;
}

int main(void) {
  int failed = 0;
  failed += check("x=1", "x = 1\n", NULL);
  failed += check("--a\nx=1--b", "--a\nx = 1 --b\n", NULL);
  failed += check("x = = 1", NULL, "<string>:1:5: unexpected '=', expected an "
                  "expression\n  x = = 1\n      ^");
  failed += check("x = 1 @ y = 2", NULL, "<string>:1:7: unexpected character '@'"
                  "\n  x = 1 @ y = 2\n        ^");
  failed += check_bytecode();
  failed += check_unreadable();
  failed += check_tree();
  failed += check_locale();
  print_totals("api", 9, failed);
  return failed != 0;
}
