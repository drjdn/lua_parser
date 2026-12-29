//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// Tab completion.  The code before the cursor is split into tokens by the scanner, and
// the tokens before the last word give the table it is looked up in.

#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lua.h>
#include <lauxlib.h>
#include "arena.h"
#include "complete.h"
#include "number.h"
#include "parser.h"
#include "scan_utils.h"
#include "scan.h"

#define MAX_INDEX 100  // Most __index tables to follow

// Added at the cursor, so that there is always a name there if it is in code
#define CURSOR "_cursor_"

typedef struct item item;
typedef struct request request;

struct item {
  int tok;
  char *s;
};

struct request {
  item *toks;
  int n, max;
  completions *c;
};

static int add_item(request *r, int tok, const char *s, int len) {
  if (r->n == r->max) {
    int max = r->max ? 2*r->max : 64;
    item *toks = realloc(r->toks, max * sizeof(item));
    if (toks == NULL) {
      return 0;
    }
    r->toks = toks;
    r->max = max;
  }
  char *copy = malloc(len+1);
  if (copy == NULL) {
    return 0;
  }
  memcpy(copy, s, len);
  copy[len] = 0;
  r->toks[r->n++] = (item) { tok, copy };
  return 1;
}

// Read the tokens from sc.  Returns 0 if the cursor isn't in code
static int read_tokens(request *r, yyscan_t sc) {
  YYSTYPE val;
  YYLTYPE loc = { 1, 1, 1, 1 };
  sdata *sd = yyget_extra(sc);
  int tok, ok = 1;
  if (setjmp(sd->mem->fail) != 0) {
    return 0;  // Out of memory
  }
  while (ok && (tok = yylex(&val, &loc, sc)) != TK_EOF) {
    if (tok == TK_BADCHAR) {
      // Part of a string or number may be a key, as in a["b or a[1
      const char *text = yyget_text(sc);
      int at_end = sd->pos == sd->nread, is_key = r->n > 0 && r->toks[r->n-1].tok == TK_LB;
      int quoted = at_end && strcmp(sd->err, "unfinished string") == 0;
      r->c->in_quotes = quoted && !is_key;
      r->c->in_key = quoted && is_key;
      return is_key &&
             (quoted || (at_end && strncmp(sd->err, "malformed number", 16) == 0)) &&
             add_item(r, quoted ? TK_STRING : TK_NUMBER, text+quoted, yyget_leng(sc)-quoted);
    }
    ok = add_item(r, tok, yyget_text(sc), yyget_leng(sc));
  }
  return ok;
}

// Split the source into tokens.  Returns 0 if the cursor isn't in code
static int scan(request *r, const char *src, size_t len) {
  yyscan_t sc;
  lp_arena mem = { 0 };
  sdata sd = SDATA_INIT;
  int ok = 0;
  char *buf = malloc(len + sizeof(CURSOR));
  if (buf == NULL) {
    return 0;
  }
  memcpy(buf, src, len);
  memcpy(buf+len, CURSOR, sizeof(CURSOR));
  FILE *fl = fmemopen(buf, len + strlen(CURSOR), "r");
  sd.no_shebang = 1;
  sd.mem = &mem;
  if (fl != NULL && yylex_init_extra(&sd, &sc) == 0) {
    yyset_in(fl, sc);
    ok = read_tokens(r, sc);
    yylex_destroy(sc);
  }
  if (fl != NULL) {
    fclose(fl);
  }
  free(buf);

  if (!ok || r->n == 0) {
    return 0;
  }
  // In a comment there is no token for the cursor
  char *word = r->toks[r->n-1].s;
  int size = strlen(word) - strlen(CURSOR);
  if (size < 0 || strcmp(word+size, CURSOR) != 0) {
    return 0;
  }
  word[size] = 0;
  r->c->len = size;
  return 1;
}

static void add_match(request *r, const char *s) {
  completions *c = r->c;
  if (strncmp(s, r->toks[r->n-1].s, c->len) != 0) {
    return;
  }
  if (c->n == c->max) {
    int max = c->max ? 2*c->max : 32;
    char **list = realloc(c->list, max * sizeof(char *));
    if (list == NULL) {
      return;
    }
    c->list = list;
    c->max = max;
  }
  if ((c->list[c->n] = strdup(s)) != NULL) {
    c->n++;
  }
}

static int is_name(const char *s, size_t len) {
  if (len == 0 || strspn(s, "0123456789") > 0 || strlen(s) != len) {
    return 0;
  }
  return strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
         == len && checkKw(s) == TK_NAME;
}

// Can this be put in quotes without escaping any of it?
static int is_plain(const char *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if ((unsigned char) s[i] < ' ' || s[i] == 127 || strchr("\"'\\", s[i])) {
      return 0;
    }
  }
  return 1;
}

// Add a key, given the token at the cursor.  If nothing has been typed yet then include
// the quotes
static void add_key(lua_State *L, request *r, int idx) {
  int tok = r->toks[r->n-1].tok;
  if (lua_type(L, idx) == LUA_TSTRING && tok != TK_NUMBER) {
    size_t len;
    const char *s = lua_tolstring(L, idx, &len);
    if (is_plain(s, len)) {
      add_match(r, tok == TK_STRING ? s : lua_pushfstring(L, "\"%s\"]", s));
      lua_pop(L, tok != TK_STRING);
    }
  } else if (lua_type(L, idx) == LUA_TNUMBER && tok != TK_STRING) {
    char buf[64];
    double num = lua_tonumber(L, idx);
    snprintf(buf, sizeof(buf), "%.14g]", num);
    if (strtod(buf, NULL) != num) {
      snprintf(buf, sizeof(buf), "%.17g]", num);
    }
    if (isfinite(num)) {
      add_match(r, buf);
    }
  }
}

// Replace the value on the top of the stack with its __index, if that is a table
static int next_index(lua_State *L) {
  if (!lua_getmetatable(L, -1)) {
    return 0;
  }
  lua_pushliteral(L, "__index");
  lua_rawget(L, -2);
  lua_replace(L, -3);
  lua_pop(L, 1);
  return lua_istable(L, -1);
}

// Replace the value on the top of the stack with one of its fields.  The key is
// given by a token
static void get_field(lua_State *L, item *key) {
  if (key->tok == TK_NUMBER) {
    number n = parse_number(key->s);
    if (n.type == NUM_DOUBLE) {
      lua_pushnumber(L, n.num);
    } else {
      lua_pushnumber(L, NAN);  // No key is equal to an FFI value, or to this
    }
  } else if (key->tok == TK_STRING) {
    lua_pushlstring(L, key->s+1, strlen(key->s)-2);
  } else {
    lua_pushstring(L, key->s);
  }
  lua_insert(L, -2);
  for (int i = 0; i < MAX_INDEX; i++) {
    if (lua_istable(L, -1)) {
      lua_pushvalue(L, -2);
      lua_rawget(L, -2);
      if (!lua_isnil(L, -1)) {
        lua_replace(L, -3);
        lua_pop(L, 1);
        return;
      }
      lua_pop(L, 1);
    }
    if (!next_index(L)) {
      break;
    }
  }
  lua_pop(L, 2);
  lua_pushnil(L);
}

// Add the fields of the value on the top of the stack.  sep is the token before them
static void add_fields(lua_State *L, request *r, int sep) {
  for (int i = 0; i < MAX_INDEX; i++) {
    if (lua_istable(L, -1)) {
      lua_pushnil(L);
      while (lua_next(L, -2)) {
        if (sep == TK_LB) {
          add_key(L, r, -2);
        } else if (lua_type(L, -2) == LUA_TSTRING &&
                   (sep != TK_COLON || lua_isfunction(L, -1))) {
          size_t len;
          const char *s = lua_tolstring(L, -2, &len);
          if (is_name(s, len)) {
            add_match(r, s);
          }
        }
        lua_pop(L, 1);
      }
    }
    if (!next_index(L)) {
      return;
    }
  }
}

static int is_member(request *r, int i) {
  return i > 0 && (r->toks[i-1].tok == TK_DOT || r->toks[i-1].tok == TK_COLON);
}

static int is_plain_string(item *it) {
  return it->tok == TK_STRING && it->s[0] != '[' && !strchr(it->s, '\\');
}

// Push the value of the expression which ends at token i, such as a.b[1]["c"].
// Returns 0 if it is something else, as it might need to run some code
static int push_value(lua_State *L, request *r, int i) {
  item *t = r->toks;
  int end = i;
  // Find the start, then work forwards
  for (;;) {
    if (i >= 2 && t[i].tok == TK_NAME && t[i-1].tok == TK_DOT) {
      i -= 2;
    } else if (i >= 3 && t[i].tok == TK_RB && t[i-2].tok == TK_LB &&
               (t[i-1].tok == TK_NUMBER || is_plain_string(&t[i-1]))) {
      i -= 3;
    } else {
      break;
    }
  }
  if (i >= 0 && t[i].tok == TK_NAME && !is_member(r, i)) {
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    get_field(L, &t[i]);
  } else if (i >= 2 && t[i].tok == TK_RPAR && t[i-1].tok == TK_STRING &&
             t[i-2].tok == TK_LPAR &&
             (i == 2 || (t[i-3].tok != TK_NAME && t[i-3].tok != TK_RPAR &&
                         t[i-3].tok != TK_RB && t[i-3].tok != TK_STRING &&
                         t[i-3].tok != TK_RCB))) {
    lua_pushliteral(L, "");  // ("..."), rather than the arguments of a call
  } else {
    return 0;
  }
  while (i < end) {
    int dot = t[i+1].tok == TK_DOT;
    get_field(L, &t[i+2]);
    i += dot ? 2 : 3;
  }
  return 1;
}

static int find_matches(lua_State *L) {
  request *r = lua_touserdata(L, 1);
  int last = r->n-1;
  luaL_checkstack(L, 10, NULL);
  if (is_member(r, last)) {
    if (push_value(L, r, last-2)) {
      add_fields(L, r, r->toks[last-1].tok);
    }
    return 0;
  }
  // After "[" show the keys, unless this is the start of a variable
  if (last > 0 && r->toks[last-1].tok == TK_LB && (r->toks[last].tok != TK_NAME ||
                                                  r->c->len == 0)) {
    if (push_value(L, r, last-2)) {
      add_fields(L, r, TK_LB);
    }
    if (r->c->n > 0) {
      return 0;
    }
  }
  if (r->toks[last].tok != TK_NAME) {
    return 0;
  }
  for (int tok = TK_AND; tok <= TK_WHILE; tok++) {
    add_match(r, token_text(tok));
  }
  // These may be local variables
  for (int i = 0; i < last; i++) {
    if (r->toks[i].tok == TK_NAME && !is_member(r, i)) {
      add_match(r, r->toks[i].s);
    }
  }
  lua_pushvalue(L, LUA_GLOBALSINDEX);
  add_fields(L, r, TK_DOT);
  return 0;
}

// Numbers in order, then names
static int compare(const void *a, const void *b) {
  const char *s = *(char **) a, *t = *(char **) b;
  char *ends, *endt;
  double x = strtod(s, &ends), y = strtod(t, &endt);
  int nums = *ends == ']' && ends != s, numt = *endt == ']' && endt != t;
  if (nums && numt) {
    return (x > y) - (x < y);
  }
  return nums != numt ? numt - nums : strcmp(s, t);
}

static void sort_matches(completions *c) {
  int n = 0;
  if (c->n == 0) {
    return;
  }
  qsort(c->list, c->n, sizeof(char *), compare);
  for (int i = 1; i < c->n; i++) {
    if (strcmp(c->list[i], c->list[n]) == 0) {
      free(c->list[i]);
    } else {
      c->list[++n] = c->list[i];
    }
  }
  c->n = n+1;
}

void complete(lua_State *L, const char *src, size_t len, completions *c) {
  request r = { .c = c };
  // The program may have called os.setlocale, but numbers in code always have a "."
  locale_t loc = newlocale(LC_ALL_MASK, "C", (locale_t) 0);
  locale_t old = loc ? uselocale(loc) : (locale_t) 0;
  c->len = -1;
  if (scan(&r, src, len) && lua_cpcall(L, find_matches, &r) != 0) {
    lua_pop(L, 1);  // Out of memory
  }
  for (int i = 0; i < r.n; i++) {
    free(r.toks[i].s);
  }
  free(r.toks);
  sort_matches(c);
  if (loc) {
    uselocale(old);
    freelocale(loc);
  }
}

void free_completions(completions *c) {
  for (int i = 0; i < c->n; i++) {
    free(c->list[i]);
  }
  free(c->list);
  *c = (completions) { 0 };
}
