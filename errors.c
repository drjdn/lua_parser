//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "errors.h"
#include "parser.h"

#define EXCERPT 76    // Most columns of source to show
#define MAX_LISTED 4  // Most expected tokens to list

// Is this byte a continuation of a UTF-8 character?
static int is_cont(int c) {
  return (c & 0xC0) == 0x80;
}

// Print a line of the source with a caret under the given column
static void excerpt(FILE *fl, lp_module *mod, int line, int col) {
  char *buf = NULL;
  size_t size = 0;
  int c, prev = 0, len, from = 0, to;

  // Not possible if reading from a pipe, or if reading failed
  if (mod->start < 0 || ferror(mod->src) || fseek(mod->src, mod->start, SEEK_SET) != 0) {
    return;
  }
  for (int i = 1; i < line && (c = getc(mod->src)) != EOF; prev = c) {
    if (c == '\r' || (c == '\n' && prev != '\r')) {
      i++;
    }
  }
  FILE *str = open_memstream(&buf, &size);
  if (str == NULL) {
    return;
  }
  // The previous line may have ended with "\r\n"
  c = getc(mod->src);
  if (c == '\n' && prev == '\r') {
    c = getc(mod->src);
  }
  for (; c != EOF && c != '\n' && c != '\r'; c = getc(mod->src)) {
    putc(c ? c : ' ', str);
  }
  fclose(str);

  char *text = buf;
  if (line == 1 && strncmp(text, "\xEF\xBB\xBF", 3) == 0) {
    text += 3;
  }
  len = strlen(text);
  if (col > len+1) {
    col = len+1;
  }
  if (len > EXCERPT && col > EXCERPT/2) {
    from = col-EXCERPT/2;
    while (from > 0 && is_cont(text[from])) {
      from--;
    }
  }
  to = from+EXCERPT < len ? from+EXCERPT : len;
  while (to < len && is_cont(text[to])) {
    to++;
  }
  fprintf(fl, "\n  %.*s\n  ", to-from, text+from);
  for (int i = from; i < col-1; i++) {
    if (!is_cont(text[i])) {
      putc(text[i] == '\t' ? '\t' : ' ', fl);
    }
  }
  putc('^', fl);
  free(buf);
}

void mod_error(lp_module *mod, int line, int col, const char *msg) {
  size_t size;
  if (mod->err != NULL) {
    return;
  }
  mod->err_line = line;
  mod->err_col = col;
  FILE *str = open_memstream(&mod->err, &size);
  if (str == NULL) {
    return;
  }
  fprintf(str, "%s:%d:%d: %s", mod->name, line, col, msg);
  excerpt(str, mod, line, col);
  fclose(str);
  if (!mod->quiet) {
    fprintf(stderr, "%s\n", mod->err);
  }
}

// The token which closes a block or bracket
static int closer(int tok) {
  switch(tok) {
    case TK_LPAR:    return TK_RPAR;
    case TK_LCB:     return TK_RCB;
    case TK_LB:      return TK_RB;
    case TK_REPEAT:  return TK_UNTIL;
    default:         return TK_END;
  }
}

static int is_closer(int tok) {
  switch(tok) {
    case TK_EOF:
    case TK_END:
    case TK_ELSE:
    case TK_ELSEIF:
    case TK_UNTIL:
    case TK_RPAR:
    case TK_RCB:
    case TK_RB:
      return 1;
    default:
      return 0;
  }
}

// Can this token continue an expression which is already complete?
static int continues_exp(int tok) {
  switch(tok) {
    case TK_AND:
    case TK_OR:
    case TK_EQ:
    case TK_NE:
    case TK_GE:
    case TK_LE:
    case TK_GT:
    case TK_LT:
    case TK_CONCAT:
    case TK_ADD:
    case TK_SUB:
    case TK_MUL:
    case TK_DIV:
    case TK_MOD:
    case TK_CARAT:
    case TK_DOT:
    case TK_COLON:
    case TK_LPAR:
    case TK_LCB:
    case TK_LB:
    case TK_STRING:
      return 1;
    default:
      return 0;
  }
}

void track_open(sdata *sd, int tok, int line) {
  opener *top = sd->nopen > 0 ? &sd->open[sd->nopen-1] : NULL;
  switch(tok) {
    case TK_DO:
      // This may belong to a loop which is already open
      if (top && !top->has_do && (top->tok == TK_WHILE || top->tok == TK_FOR)) {
        top->has_do = 1;
        break;
      }
      // Fall through
    case TK_FOR:
    case TK_FUNCTION:
    case TK_IF:
    case TK_REPEAT:
    case TK_WHILE:
    case TK_LPAR:
    case TK_LCB:
    case TK_LB:
      if (sd->nopen == sd->maxopen) {
        int max = sd->maxopen ? 2*sd->maxopen : 32;
        opener *open = realloc(sd->open, max * sizeof(opener));
        if (open == NULL) {
          break;
        }
        sd->open = open;
        sd->maxopen = max;
      }
      sd->open[sd->nopen++] = (opener) { tok, line, 0 };
      break;
    case TK_END:
    case TK_UNTIL:
    case TK_RPAR:
    case TK_RCB:
    case TK_RB:
      if (sd->nopen > 0) {
        sd->nopen--;
      }
      break;
  }
}

static int contains(const int *toks, int n, int tok) {
  for (int i = 0; i < n; i++) {
    if (toks[i] == tok) {
      return 1;
    }
  }
  return 0;
}

// Describe the token found in the source
static void put_found(FILE *fl, int tok, const char *text) {
  int len = strcspn(text, "\r\n");
  int max = len > 30 ? 30 : len;
  while (max > 0 && max < len && is_cont(text[max])) {
    max--;
  }
  const char *more = text[max] ? "..." : "";
  switch(tok) {
    case TK_EOF:
      fprintf(fl, "end of file");
      break;
    case TK_NAME:
      fprintf(fl, "name '%.*s%s'", max, text, more);
      break;
    case TK_NUMBER:
      fprintf(fl, "number '%.*s%s'", max, text, more);
      break;
    case TK_STRING:
      fprintf(fl, "string %.*s%s", max, text, more);
      break;
    default:
      fprintf(fl, "'%s'", token_text(tok));
      break;
  }
}

// Describe a token which was expected
static void put_expected(FILE *fl, int tok) {
  switch(tok) {
    case TK_EOF:
      fprintf(fl, "end of file");
      break;
    case TK_NAME:
    case TK_NUMBER:
    case TK_STRING:
      fprintf(fl, "a %s", token_text(tok));
      break;
    default:
      fprintf(fl, "'%s'", token_text(tok));
      break;
  }
}

static void put_opener(FILE *fl, opener *top, int line) {
  fprintf(fl, " to close '%s'", token_text(top->tok));
  if (top->line != line) {
    fprintf(fl, " at line %d", top->line);
  }
}

void syntax_error(lp_module *mod, sdata *sd, int line, int col, int tok,
                  const char *text, const int *expected, int n) {
  opener *top = sd->nopen > 0 ? &sd->open[sd->nopen-1] : NULL;
  int close = top ? closer(top->tok) : -1;
  int list[MAX_LISTED+1];
  int nlist = 0;
  char *msg = NULL;
  size_t size;

  FILE *fl = open_memstream(&msg, &size);
  if (fl == NULL) {
    return;
  }
  if (tok == TK_BADCHAR) {
    fprintf(fl, sd->err, text);
  }
  else {
    // After a complete expression, leave out all of the ways to continue it
    int after_exp = contains(expected, n, TK_EQ);
    for (int i = 0; i < n && nlist <= MAX_LISTED; i++) {
      if (!(after_exp && continues_exp(expected[i])) && expected[i] != close) {
        list[nlist++] = expected[i];
      }
    }
    // Mention what is open last: "expected ',' or ')' to close '('"
    int closes = contains(expected, n, close);
    if (closes && nlist <= MAX_LISTED) {
      list[nlist++] = close;
    }

    fprintf(fl, "unexpected ");
    put_found(fl, tok, text);
    if (closes && is_closer(tok)) {
      fprintf(fl, ", expected '%s'", token_text(close));
      put_opener(fl, top, line);
    }
    else if ((tok == TK_END || tok == TK_UNTIL) && contains(expected, n, TK_EOF)) {
      fprintf(fl, ", there is no block to close");
    }
    else if (contains(expected, n, TK_NOT)) {
      fprintf(fl, ", expected an expression");
    }
    else if (contains(expected, n, TK_ASSIGN) && contains(expected, n, TK_LPAR)) {
      fprintf(fl, ", expected '=' or a function call");
    }
    else if (nlist > 0 && nlist <= MAX_LISTED) {
      fprintf(fl, ", expected ");
      for (int i = 0; i < nlist; i++) {
        if (i > 0) {
          fprintf(fl, i == nlist-1 ? " or " : ", ");
        }
        put_expected(fl, list[i]);
      }
      if (closes) {
        put_opener(fl, top, line);
      }
    }
    if (tok == TK_ASSIGN && after_exp) {
      fprintf(fl, " (use '==' to compare)");
    }
  }
  fclose(fl);
  mod_error(mod, line, col, msg);
  free(msg);
}
