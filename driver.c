//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "arena.h"
#include "bytecode.h"
#include "driver.h"
#include "errors.h"
#include "parser.h"
#include "pp.h"
#include "scan.h"

// Close the source and free everything.  Any part may be missing
static void free_mod(lp_module *mod) {
  if (mod->mem != NULL) {
    arena_free(mod->mem);
  }
  if (mod->src != NULL) {
    fclose(mod->src);
  }
  free(mod->mem);
  free(mod->name);
  free(mod->err);
  free_comments(mod->comments);
  free(mod);
}

static lp_module *new_mod(const char *name, FILE *src, int quiet) {
  lp_module *mod;
  if (src == NULL) {
    return NULL;
  }
  mod = calloc(1, sizeof(lp_module));
  if (mod == NULL) {
    fclose(src);
    errno = ENOMEM;
    return NULL;
  }
  mod->quiet = quiet;
  mod->type = MOD_FILE;
  mod->src = src;
  mod->start = ftell(src);
  mod->name = strdup(name);
  mod->comments = calloc(1, sizeof(lp_comments));
  mod->mem = calloc(1, sizeof(lp_arena));
  if (mod->name == NULL || mod->comments == NULL || mod->mem == NULL) {
    free_mod(mod);
    errno = ENOMEM;
    return NULL;
  }
  mod->comments->mem = mod->mem;
  return mod;
}

lp_module *new_mod_from_stdin(void) {
  return new_mod("<stdin>", stdin, 0);
}

lp_module *new_mod_from_file(const char *filename) {
  return new_mod(filename, fopen(filename, "r"), 0);
}

lp_module *new_mod_from_string(const char *src) {
  return new_mod("<string>", fmemopen((char *) src, strlen(src), "r"), 1);
}

lp_module *new_mod_from_input(const char *src, size_t len, int type) {
  lp_module *mod = new_mod("<stdin>", fmemopen((char *) src, len, "r"), 1);
  if (mod != NULL) {
    mod->type = type;
  }
  return mod;
}

void delete_mod(lp_module *mod) {
  free_mod(mod);
}

typedef struct parser parser;

struct parser {
  lp_module *mod;
  yyscan_t sc;
  yypstate *ps;
  sdata sd;
};

static int parse_tokens(parser *p) {
  int status, tok;
  lp_module *mod = p->mod;
  sdata *sd = &p->sd;
  YYSTYPE val;
  YYLTYPE loc = { 1, 1, 1, 1 }, end = loc;
  char msg[128];

  if (mod->type == MOD_EXP) {
    // Not part of the source, so that the positions in errors are right
    yypush_parse(p->ps, TK_RETURN, &val, &loc, p->sc, mod);
  }
  do {
    tok = yylex(&val, &loc, p->sc);
    if (sd->read_err) {
      // The parser rejects this token
      snprintf(msg, sizeof(msg), "read error: %s", strerror(sd->read_err));
      sd->err = msg;
      tok = TK_BADCHAR;
    }
    if (tok == TK_EOF) {
      // Report this just after the last token, not after any blank lines
      loc = end;
    } else {
      add_token(sd->cm, yyget_text(p->sc), yyget_leng(p->sc), loc.first_line, loc.last_line);
    }
    end.first_line = loc.last_line;
    end.first_column = loc.last_column;
    status = yypush_parse(p->ps, tok, &val, &loc, p->sc, mod);
    track_open(sd, tok, loc.first_line);
  } while(status == YYPUSH_MORE);

  if (status == 1) {
    // More could follow a string or comment which only stops at the end of the source
    mod->incomplete = tok == TK_EOF || (tok == TK_BADCHAR && !sd->read_err &&
        sd->pos == sd->nread && strncmp(sd->err, "unfinished", 10) == 0);
  }
  return status;
}

// Everything which isn't freed with the module is in p, so nothing is lost by a longjmp
static int parse_or_fail(parser *p) {
  if (p->ps == NULL || p->sc == NULL || setjmp(p->mod->mem->fail) != 0) {
    mod_error(p->mod, p->sd.line, p->sd.col, "not enough memory");
    return 2;  // As bison does
  }
  yyset_in(p->mod->src, p->sc);
  return parse_tokens(p);
}

int parse_mod_tree(lp_module *mod) {
  parser p = { .mod = mod, .ps = yypstate_new(), .sd = SDATA_INIT };
  p.sd.cm = mod->comments;
  p.sd.mem = mod->mem;
  p.sd.no_shebang = mod->type != MOD_FILE;
  if (yylex_init_extra(&p.sd, &p.sc) != 0) {
    p.sc = NULL;
  }
  int status = parse_or_fail(&p);
  yypstate_delete(p.ps);
  if (p.sc != NULL) {
    yylex_destroy(p.sc);
  }
  free(p.sd.open);
  return status;
}

// Report an error which has nothing to do with the code
static int no_memory(lp_module *mod, const char *msg) {
  if (mod->err == NULL) {
    mod->err = strdup(msg);
    if (!mod->quiet) {
      fprintf(stderr, "%s: %s\n", mod->name, msg);
    }
  }
  return 2;
}

static int compile(FILE *fl, lp_module *mod, int strip) {
  bc_error err;
  int status = write_bytecode(fl, mod->root, mod->name, mod->comments->line, strip, &err);
  if (status != 0) {
    mod_error(mod, err.line, err.col, err.msg);
  }
  return status;
}

int parse_mod(lp_module *mod, char out) {
  int status = parse_mod_tree(mod);
  if (status == 0 && (out == 'b' || out == 'B')) {
    status = compile(stdout, mod, out == 'B');
  } else if (status == 0) {
    if (pp(mod->root, out, mod->comments) != 0) {
      status = no_memory(mod, "not enough memory to print the code");
    }
  }
  return status;
}

char *parse_mod_str(lp_module *mod, int *err) {
  *err = parse_mod_tree(mod);
  if (*err != 0) {
    return NULL;
  }
  char *res = pp_str(mod->root, mod->comments);
  if (res == NULL) {
    *err = no_memory(mod, "not enough memory to print the code");
  }
  return res;
}

char *parse_mod_bytecode(lp_module *mod, int strip, size_t *len, int *err) {
  char *res = NULL;
  *err = parse_mod_tree(mod);
  if (*err != 0) {
    return NULL;
  }
  FILE *str = open_memstream(&res, len);
  if (str != NULL) {
    *err = compile(str, mod, strip);
    int bad = ferror(str);
    if (fclose(str) == 0 && !bad && *err == 0) {
      return res;
    }
  }
  free(res);
  if (*err == 0 || str == NULL) {
    *err = no_memory(mod, "not enough memory for the bytecode");
  }
  return NULL;
}
