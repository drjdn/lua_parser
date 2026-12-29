//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _COLOR_H_
#define _COLOR_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RED    "\033[31m"
#define GREEN  "\033[32m"
#define YELLOW "\033[33m"
#define DIM    "\033[2m"
#define BOLD   "\033[1m"
#define RESET  "\033[0m"

static inline int is_set(const char *name) {
  const char *s = getenv(name);
  return s != NULL && *s != 0;
}

// Should output to this file be in color?  Setting NO_COLOR or CLICOLOR_FORCE decides,
// otherwise only if it is a terminal.  check/color.lua does the same
static inline int use_color(FILE *fl) {
  const char *term = getenv("TERM");
  if (is_set("NO_COLOR")) {
    return 0;
  }
  return is_set("CLICOLOR_FORCE") ||
         (isatty(fileno(fl)) && term != NULL && strcmp(term, "dumb") != 0);
}

#endif // _COLOR_H_
