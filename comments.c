//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdlib.h>
#include <string.h>
#include "arena.h"
#include "comments.h"

void start_comment(lp_comments *cm, int line, int eol) {
  if (cm == NULL) {
    return;
  }
  if (cm->n == cm->max) {
    cm->max = cm->max ? 2*cm->max : 32;
    cm->list = arena_realloc(cm->mem, cm->list, cm->max * sizeof(lp_comment));
  }
  cm->list[cm->n++] = (lp_comment) {
    .nl = line > cm->line, .blank = line > cm->line+1, .eol = eol
  };
}

void add_comment(lp_comments *cm, const char *text, int len, int line) {
  if (cm == NULL) {
    return;
  }
  lp_comment *c = &cm->list[cm->n-1];
  if (c->len+len > c->max) {
    c->max = 2*(c->len+len);
    c->text = arena_realloc(cm->mem, c->text, c->max);
  }
  memcpy(c->text+c->len, text, len);
  c->len += len;
  cm->line = line;
}

void add_token(lp_comments *cm, const char *text, int len, int first_line,
               int last_line) {
  if (cm == NULL) {
    return;
  }
  if (cm->ntok == cm->maxtok) {
    cm->maxtok = cm->maxtok ? 2*cm->maxtok : 256;
    cm->toks = arena_realloc(cm->mem, cm->toks, cm->maxtok * sizeof(lp_token));
  }
  cm->toks[cm->ntok++] = (lp_token) {
    .len = len, .first = text[0], .nl = first_line > cm->line,
    .blank = first_line > cm->line+1, .cend = cm->n
  };
  cm->blanks |= first_line > cm->line+1;
  cm->line = last_line;
}

void free_comments(lp_comments *cm) {
  if (cm == NULL) {
    return;
  }
  for (int i = 0; i < cm->n; i++) {
    free(cm->list[i].text);
  }
  free(cm->list);
  free(cm->toks);
  free(cm);
}
