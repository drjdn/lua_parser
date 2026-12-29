//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// Generates the parts of the bytecode compiler which depend on LuaJIT from
// bytecode.spec, which describes its own format.  Usage:
//
//   bcgen def bytecode.spec          Print bcdef.h
//   bcgen head bytecode.spec         Print bcemit.h
//   bcgen code bytecode.spec         Print bcemit.c
//   bcgen lua bytecode.spec          Print the instructions as a Lua table, for tests
//   bcgen doc bytecode.spec file.md  Print file.md with its tables brought up to date
//
// This only runs while building, so it never frees anything.

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ITEMS  512
#define MAX_PARAMS 8
#define MAX_LINE   1024

typedef struct field field;
typedef struct group group;
typedef struct mode mode;
typedef struct constant constant;
typedef struct op op;
typedef struct param param;
typedef struct rule rule;
typedef struct item item;
typedef struct record record;

struct group {
  char *id, *title;
  int shown;            // Is it in the document?
};

struct field {
  char *name;
  int shift, bits;
};

struct mode {
  char *name, *kind, *range, *text;
  int group;
};

struct constant {
  char *name, *value, *text;
  int group;
};

struct op {
  char *name, *meta, *text;
  int mode[3];          // Of A, B, and C or D
  int group, used;
};

// kind is NULL for a number, and name is NULL if it has to be equal to value
struct param {
  char *name, *kind, *value;
};

struct rule {
  char *name;
  param pars[MAX_PARAMS];
  int npars;
  int op;
  char *args[MAX_PARAMS];
  int nargs, line;
};

// Something to write as part of a record
struct item {
  char *type, *value, *var, *from, *to, *cond;
  int down, line;
};

struct record {
  char *name, *pars;
  item items[32];
  int nitems, line;
};

static group groups[MAX_ITEMS];
static field fields[MAX_ITEMS];
static mode modes[MAX_ITEMS];
static constant constants[MAX_ITEMS];
static op ops[MAX_ITEMS];
static rule rules[MAX_ITEMS];
static record records[MAX_ITEMS];
static char *metas[MAX_ITEMS];
static int ngroups, nfields, nmodes, nconstants, nops, nrules, nrecords, nmetas;

static const char *file;
static int lineno;

// ---- Reading the spec

static void fail(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  fprintf(stderr, "%s:%d: ", file, lineno);
  vfprintf(stderr, fmt, args);
  fputc('\n', stderr);
  va_end(args);
  exit(1);
}

static int next_item(int *n) {
  if (*n == MAX_ITEMS) {
    fail("too many items, increase MAX_ITEMS in bcgen.c");
  }
  return (*n)++;
}

static char *copy(const char *s) {
  char *res = strdup(s);
  if (res == NULL) {
    fail("not enough memory");
  }
  return res;
}

// Remove spaces from both ends, in place
static char *trim(char *s) {
  while (isspace((unsigned char) *s)) {
    s++;
  }
  char *end = s + strlen(s);
  while (end > s && isspace((unsigned char) end[-1])) {
    end--;
  }
  *end = 0;
  return s;
}

// Split s at the first place where sep is, returning what follows or NULL
static char *split(char *s, const char *sep) {
  char *at = strstr(s, sep);
  if (at == NULL) {
    return NULL;
  }
  *at = 0;
  return at + strlen(sep);
}

// The next word, which must be there
static char *word(char **s, const char *what) {
  char *start = *s + strspn(*s, " \t");
  if (*start == 0) {
    fail("expected %s", what);
  }
  char *end = start + strcspn(start, " \t");
  *s = *end ? end+1 : end;
  *end = 0;
  return copy(start);
}

static void no_more(char *s) {
  if (*trim(s)) {
    fail("unexpected '%s'", trim(s));
  }
}

// The text after a "|", which is removed
static char *description(char *s) {
  char *text = split(s, "|");
  if (text == NULL) {
    fail("expected a description after '|'");
  }
  if (strchr(text, '|')) {
    fail("a description can't contain '|', as it goes in a table");
  }
  return copy(trim(text));
}

static int current_group(void) {
  if (ngroups == 0) {
    fail("this has to be in a group");
  }
  return ngroups-1;
}

static int find_mode(const char *name) {
  for (int i = 0; i < nmodes; i++) {
    if (strcmp(modes[i].name, name) == 0) {
      return i;
    }
  }
  fail("unknown type of operand '%s'", name);
  return 0;
}

static int find_op(const char *name) {
  for (int i = 0; i < nops; i++) {
    if (strcmp(ops[i].name, name) == 0) {
      return i;
    }
  }
  return -1;
}

static field *find_field(const char *name) {
  for (int i = 0; i < nfields; i++) {
    if (strcmp(fields[i].name, name) == 0) {
      return &fields[i];
    }
  }
  fail("there is no field '%s'", name);
  return NULL;
}

static int is_none(int m) {
  return strcmp(modes[m].name, "-") == 0;
}

static void read_op(char *s) {
  char *text = description(s), *name = word(&s, "a name");
  if (find_op(name) >= 0) {
    fail("there are two instructions called '%s'", name);
  }
  op *o = &ops[next_item(&nops)];
  if (nops > 1 << find_field("op")->bits) {
    fail("too many instructions for the 'op' field");
  }
  o->name = name;
  o->text = text;
  o->group = current_group();
  for (int i = 0; i < 3; i++) {
    o->mode[i] = find_mode(word(&s, "the type of an operand"));
  }
  o->meta = word(&s, "a metamethod or '-'");
  no_more(s);
  for (int i = 0; strcmp(o->meta, "-") != 0; i++) {
    if (i == nmetas) {
      fail("unknown metamethod '%s'", o->meta);
    } else if (strcmp(metas[i], o->meta) == 0) {
      break;
    }
  }
}

static param read_param(char *s) {
  param p = { 0 };
  s = trim(s);
  if (!islower((unsigned char) *s)) {
    p.value = copy(s);
    return p;
  }
  char *kind = split(s, ":");
  p.name = copy(trim(s));
  if (kind == NULL) {
    return p;
  }
  p.kind = copy(trim(kind));
  for (int i = 0; i < nmodes; i++) {
    if (strcmp(modes[i].kind, p.kind) == 0) {
      return p;
    }
  }
  fail("no operand is of kind '%s'", p.kind);
  return p;
}

static int same(const char *a, const char *b) {
  return a == b || (a && b && strcmp(a, b) == 0);
}

static param *find_param(rule *r, const char *name) {
  for (int i = 0; i < r->npars; i++) {
    if (same(r->pars[i].name, name)) {
      return &r->pars[i];
    }
  }
  return NULL;
}

// Rules of the same name become one function, so the parameters have to agree
static void check_alternative(rule *r) {
  rule *prev = r > rules ? r-1 : NULL;
  if (prev == NULL || strcmp(prev->name, r->name) != 0) {
    for (rule *other = rules; other < r; other++) {
      if (strcmp(other->name, r->name) == 0) {
        fail("the rules for '%s' have to be together", r->name);
      }
    }
    return;
  }
  int ok = prev->npars == r->npars;
  for (int i = 0; ok && i < r->npars; i++) {
    param *a = &r->pars[i], *b = &prev->pars[i];
    ok = same(a->name, b->name) && !a->kind == !b->kind;
  }
  if (!ok) {
    fail("the parameters differ from those of the rule for '%s' before it", r->name);
  }
}

static void read_rule(char *s) {
  rule *r = &rules[next_item(&nrules)];
  char *res = split(s, " = "), *pars = split(s, "("), *end;
  if (res == NULL || pars == NULL || (end = strrchr(pars, ')')) == NULL) {
    fail("expected 'rule NAME(PARAMETERS) = OP OPERANDS'");
  }
  *end = 0;
  r->line = lineno;
  r->name = copy(trim(s));
  for (char *next = *trim(pars) ? pars : NULL; next != NULL; pars = next) {
    if (r->npars == MAX_PARAMS) {
      fail("too many parameters");
    }
    next = split(pars, ",");
    r->pars[r->npars++] = read_param(pars);
  }
  check_alternative(r);

  char *name = word(&res, "an instruction");
  r->op = find_op(name);
  if (r->op < 0) {
    fail("unknown instruction '%s'", name);
  }
  op *o = &ops[r->op];
  o->used = 1;
  for (int i = 0; i < 3; i++) {
    if (is_none(o->mode[i])) {
      continue;
    }
    if (res == NULL || *trim(res) == 0) {
      fail("not enough operands for %s", name);
    }
    char *next = split(res, ","), *arg = trim(res);
    param *p = find_param(r, arg);
    if (p && p->kind && strcmp(p->kind, modes[o->mode[i]].kind) != 0) {
      fail("'%s' is of kind '%s', but %s needs '%s' there", arg, p->kind, name,
           modes[o->mode[i]].kind);
    }
    r->args[i] = copy(arg);
    res = next;
  }
  if (res != NULL && *trim(res)) {
    fail("too many operands for %s", name);
  }
  for (int i = 0; i < r->npars; i++) {
    int used = r->pars[i].kind == NULL;
    for (int k = 0; k < 3; k++) {
      used |= r->args[k] && same(r->args[k], r->pars[i].name);
    }
    if (!used) {
      fail("'%s' has to be used as an operand", r->pars[i].name);
    }
  }
}

static void read_record(char *s) {
  char *pars = split(s, "("), *end = pars ? strrchr(pars, ')') : NULL;
  if (end == NULL) {
    fail("expected 'record NAME(PARAMETERS)'");
  }
  *end = 0;
  record *r = &records[next_item(&nrecords)];
  r->name = copy(trim(s));
  r->pars = copy(trim(pars));
  r->line = lineno;
}

static void read_item(char *s) {
  if (nrecords == 0) {
    fail("this has to be in a record");
  }
  record *r = &records[nrecords-1];
  if (r->nitems == sizeof(r->items)/sizeof(r->items[0])) {
    fail("too many lines in a record");
  }
  item *it = &r->items[r->nitems++];
  char *cond = split(s, " if "), *loop = split(s, " for ");
  it->line = lineno;
  if (cond) {
    it->cond = copy(trim(cond));
  }
  if (loop) {
    char *from = split(loop, " = "), *to = from ? split(from, " to ") : NULL;
    if (from && to == NULL) {
      to = split(from, " downto ");
      it->down = 1;
    }
    if (to == NULL) {
      fail("expected 'for VAR = FIRST to LAST'");
    }
    it->var = copy(trim(loop));
    it->from = copy(trim(from));
    it->to = copy(trim(to));
  }
  it->type = word(&s, "a type");
  it->value = copy(trim(s));
}

static void check_items(void) {
  static const char *basic[] = { "byte", "le", "uleb", "uleb33", "raw", "cstr" };
  for (int i = 0; i < nrecords; i++) {
    for (int k = 0; k < records[i].nitems; k++) {
      const char *type = records[i].items[k].type;
      int ok = 0;
      for (size_t j = 0; j < sizeof(basic)/sizeof(basic[0]); j++) {
        ok |= strcmp(basic[j], type) == 0;
      }
      for (int j = 0; j < nrecords; j++) {
        ok |= strcmp(records[j].name, type) == 0;
      }
      if (!ok) {
        lineno = records[i].items[k].line;
        fail("unknown type '%s'", type);
      }
    }
  }
}

static int number(char *s) {
  char *end;
  long n = strtol(s, &end, 0);
  if (*end || n < 0 || n > 32) {
    fail("bad number '%s'", s);
  }
  return n;
}

static FILE *open_file(const char *path) {
  FILE *fl = fopen(path, "r");
  file = path;
  lineno = 0;
  if (fl == NULL) {
    perror(path);
    exit(1);
  }
  return fl;
}

static int read_line(FILE *fl, char *buf) {
  if (fgets(buf, MAX_LINE, fl) == NULL) {
    return 0;
  }
  lineno++;
  if (strchr(buf, '\n') == NULL && !feof(fl)) {
    fail("line is too long");
  }
  return 1;
}

static void read_spec(const char *path) {
  FILE *fl = open_file(path);
  char buf[MAX_LINE];
  int in_record = 0;
  while (read_line(fl, buf)) {
    int indented = isspace((unsigned char) buf[0]);
    char *s = trim(buf);
    if (*s == 0 || *s == '#') {
      continue;
    }
    if (indented) {
      if (!in_record) {
        fail("only the lines of a record are indented");
      }
      read_item(s);
      continue;
    }
    char *what = word(&s, "a word");
    in_record = strcmp(what, "record") == 0;
    if (in_record) {
      read_record(s);
    } else if (strcmp(what, "group") == 0) {
      group *g = &groups[next_item(&ngroups)];
      g->title = description(s);
      g->id = word(&s, "a name");
      no_more(s);
    } else if (strcmp(what, "field") == 0) {
      field *f = &fields[next_item(&nfields)];
      f->name = word(&s, "a name");
      f->shift = number(word(&s, "the lowest bit"));
      f->bits = number(word(&s, "the number of bits"));
      no_more(s);
      if (f->bits == 0 || f->bits > 16 || f->shift + f->bits > 32) {
        fail("field '%s' doesn't fit in an instruction", f->name);
      }
    } else if (strcmp(what, "mode") == 0) {
      mode *m = &modes[next_item(&nmodes)];
      m->group = current_group();
      m->text = description(s);
      m->name = word(&s, "a name");
      m->kind = word(&s, "a kind");
      m->range = word(&s, "a range");
      no_more(s);
      if (strcmp(m->range, "unsigned") && strcmp(m->range, "signed")
          && strcmp(m->range, "jump")) {
        fail("unknown range '%s'", m->range);
      }
    } else if (strcmp(what, "meta") == 0) {
      while (*trim(s)) {
        metas[next_item(&nmetas)] = word(&s, "a metamethod");
      }
    } else if (strcmp(what, "const") == 0) {
      constant *c = &constants[next_item(&nconstants)];
      c->group = current_group();
      c->text = description(s);
      c->name = word(&s, "a name");
      c->value = word(&s, "a value");
      no_more(s);
    } else if (strcmp(what, "op") == 0) {
      read_op(s);
    } else if (strcmp(what, "rule") == 0) {
      read_rule(s);
    } else {
      fail("unknown word '%s'", what);
    }
  }
  fclose(fl);
  check_items();
}

// ---- Constants

static void print_def(void) {
  field *d = find_field("d");
  printf("// Generated from %s by bcgen.  Do not edit\n\n", file);
  printf("#ifndef _BCDEF_H_\n#define _BCDEF_H_\n\n");
  for (int i = 0; i < nconstants; i++) {
    printf("#define %s %s\n", constants[i].name, constants[i].value);
  }
  printf("\n// The field for the target of a jump\n");
  printf("#define JUMP_SHIFT %d\n#define JUMP_MAX 0x%X\n", d->shift, (1 << d->bits) - 1);
  printf("\n// Kinds of operand\nenum {");
  const char *sep = " ";
  for (int i = 0; i < nmodes; i++) {
    int seen = is_none(i);
    for (int k = 0; k < i; k++) {
      seen |= strcmp(modes[k].kind, modes[i].kind) == 0;
    }
    if (!seen) {
      printf("%sV_", sep);
      for (char *p = modes[i].kind; *p; p++) {
        putchar(toupper((unsigned char) *p));
      }
      sep = ", ";
    }
  }
  printf(" };\n\n#endif // _BCDEF_H_\n");
}

// ---- Functions

// The field for operand i of an instruction
static field *operand_field(op *o, int i) {
  static const char *names[] = { "a", "b" };
  return find_field(i < 2 ? names[i] : is_none(o->mode[1]) ? "d" : "c");
}

// The smallest and largest values of an operand
static void limits(op *o, int i, int *lo, int *hi) {
  int bits = operand_field(o, i)->bits;
  int sign = strcmp(modes[o->mode[i]].range, "signed") == 0;
  *lo = sign ? -(1 << (bits-1)) : 0;
  *hi = sign ? (1 << (bits-1)) - 1 : (1 << bits) - 1;
}

// Print what has to be true for a rule to match, returning 0 if it always does
static int print_match(rule *r) {
  const char *sep = "  if (";
  for (int i = 0; i < r->npars; i++) {
    param *p = &r->pars[i];
    if (p->value) {
      printf("%sp%d == %s", sep, i+1, p->value);
      sep = " && ";
    } else if (p->kind) {
      printf("%s%s.kind == V_", sep, p->name);
      for (char *c = p->kind; *c; c++) {
        putchar(toupper((unsigned char) *c));
      }
      sep = " && ";
      for (int k = 0; k < 3; k++) {
        if (same(r->args[k], p->name)) {
          int lo, hi;
          limits(&ops[r->op], k, &lo, &hi);
          printf(" && %s.arg >= %d && %s.arg <= %d", p->name, lo, p->name, hi);
        }
      }
    }
  }
  if (*sep == ' ' && sep[1] == ' ') {
    return 0;
  }
  printf(")");
  return 1;
}

static void print_params(rule *r, int all, const char *sep) {
  for (int i = 0; i < r->npars; i++) {
    param *p = &r->pars[i];
    if (p->value) {
      printf("%sint p%d", sep, i+1);
    } else if (p->kind) {
      printf("%svalue %s", sep, p->name);
    } else if (all) {
      printf("%sint %s", sep, p->name);
    } else {
      continue;
    }
    sep = ", ";
  }
}

static void print_encode(rule *r) {
  op *o = &ops[r->op];
  printf("return bc_append(fn, line, %du << %d", r->op, find_field("op")->shift);
  for (int i = 0; i < 3; i++) {
    if (r->args[i] == NULL) {
      continue;
    }
    field *f = operand_field(o, i);
    param *p = find_param(r, r->args[i]);
    int lo, hi, mask = (1 << f->bits) - 1;
    limits(o, i, &lo, &hi);
    printf("\n                | ");
    if (strcmp(modes[o->mode[i]].range, "jump") == 0) {
      printf("bc_jump_field(fn, line, %s)", r->args[i]);
    } else if (p && p->kind) {
      printf("((uint32_t) %s.arg & 0x%X)", p->name, mask);
    } else {
      printf("(bc_in_range(fn, line, %s, %d, %d) & 0x%X)", r->args[i], lo, hi, mask);
    }
    printf(" << %d", f->shift);
  }
  printf(");  // %s\n", o->name);
}

// The start of the function for a rule, or the one which says if any rule matches
static void print_rule_head(rule *r, int can) {
  if (can) {
    printf("int bc_can_%s(", r->name);
    print_params(r, 0, "");
  } else {
    printf("int bc_%s(func *fn, int line", r->name);
    print_params(r, 1, ", ");
  }
  printf(")");
}

static int has_kinds(rule *r) {
  for (int i = 0; i < r->npars; i++) {
    if (r->pars[i].kind) {
      return 1;
    }
  }
  return 0;
}

static void print_rules(void) {
  for (int i = 0, end; i < nrules; i = end) {
    rule *r = &rules[i];
    int always = 0;
    for (end = i; end < nrules && strcmp(rules[end].name, r->name) == 0; end++) {}
    if (has_kinds(r)) {
      printf("\n");
      print_rule_head(r, 1);
      printf(" {\n");
      for (int k = i; k < end; k++) {
        print_match(&rules[k]);
        printf(" {\n    return 1;\n  }\n");
      }
      printf("  return 0;\n}\n");
    }
    printf("\n");
    print_rule_head(r, 0);
    printf(" {\n");
    for (int k = i; k < end; k++) {
      if (always) {
        lineno = rules[k].line;
        fail("this rule is never used, as the one before always matches");
      }
      printf("#line %d \"%s\"\n", rules[k].line, file);
      if (print_match(&rules[k])) {
        printf(" {\n    ");
        print_encode(&rules[k]);
        printf("  }\n");
      } else {
        printf("  ");
        print_encode(&rules[k]);
        always = 1;
      }
    }
    if (!always) {
      printf("  return bc_no_rule(fn, line, \"%s\");\n", r->name);
    }
    printf("}\n");
  }
}

static void print_record_head(record *r) {
  printf("void bc_put_%s(state *st, buffer *b%s%s)", r->name, *r->pars ? ", " : "",
         r->pars);
}

static void print_records(void) {
  for (int i = 0; i < nrecords; i++) {
    record *r = &records[i];
    printf("\n");
    print_record_head(r);
    printf(" {\n");
    for (int k = 0; k < r->nitems; k++) {
      item *it = &r->items[k];
      printf("#line %d \"%s\"\n  ", it->line, file);
      if (it->cond) {
        printf("if (%s) ", it->cond);
      }
      if (it->var) {
        printf("for (int %s = %s; %s %s %s; %s%s) ", it->var, it->from, it->var,
               it->down ? ">=" : "<=", it->to, it->var, it->down ? "--" : "++");
      }
      printf("bc_put_%s(st, b%s%s);\n", it->type, *it->value ? ", " : "", it->value);
    }
    printf("}\n");
  }
}

static void print_head(void) {
  printf("#ifndef _BCEMIT_H_\n#define _BCEMIT_H_\n\n#include \"bcimpl.h\"\n\n");
  for (int i = 0; i < nrules; i++) {
    if (i > 0 && strcmp(rules[i].name, rules[i-1].name) == 0) {
      continue;
    }
    for (int can = has_kinds(&rules[i]); can >= 0; can--) {
      print_rule_head(&rules[i], can);
      printf(";\n");
    }
  }
  printf("\n");
  for (int i = 0; i < nrecords; i++) {
    print_record_head(&records[i]);
    printf(";\n");
  }
  printf("\n#endif // _BCEMIT_H_\n");
}

// ---- Tests and documentation

static void print_lua(void) {
  printf("return {\n  modes = {");
  for (int i = 0; i < nmodes; i++) {
    printf("\"%s\", ", modes[i].name);
  }
  printf("},\n  metas = {");
  for (int i = 0; i < nmetas; i++) {
    printf("\"%s\", ", metas[i]);
  }
  printf("},\n  const = {\n");
  for (int i = 0; i < nconstants; i++) {
    printf("    %s = %s,\n", constants[i].name, constants[i].value);
  }
  printf("  },\n  fields = {\n");
  for (int i = 0; i < nfields; i++) {
    printf("    %s = {%d, %d},\n", fields[i].name, fields[i].shift, fields[i].bits);
  }
  printf("  },\n  ops = {\n");
  for (int i = 0; i < nops; i++) {
    op *o = &ops[i];
    printf("    {\"%s\", \"%s\", \"%s\", \"%s\", \"%s\"},\n", o->name,
           modes[o->mode[0]].name, modes[o->mode[1]].name, modes[o->mode[2]].name, o->meta);
  }
  printf("  },\n}\n");
}

static const char *mode_name(int m) {
  return is_none(m) ? "" : modes[m].name;
}

static void print_table(int g) {
  int n = 0, meta = 0;
  for (int i = 0; i < nops; i++) {
    meta |= ops[i].group == g && strcmp(ops[i].meta, "-") != 0;
  }
  printf("\n");
  for (int i = 0; i < nops; i++) {
    op *o = &ops[i];
    if (o->group != g) {
      continue;
    }
    if (n++ == 0) {
      printf("| No. | Name | A | B | C or D |%s Used | Meaning |\n", meta ? " Event |" : "");
      printf("|----:|:-------|:-----|:-----|:------|%s:----|:%s|\n",
             meta ? ":---------|" : "", "--------------------------------------");
    }
    printf("| %d | `%s` | %s | %s | %s |", i, o->name, mode_name(o->mode[0]),
           mode_name(o->mode[1]), mode_name(o->mode[2]));
    if (meta) {
      printf(" %s |", strcmp(o->meta, "-") ? o->meta : "");
    }
    printf(" %s | %s |\n", o->used ? "yes" : "", o->text);
  }
  for (int i = 0; i < nconstants; i++) {
    constant *c = &constants[i];
    if (c->group != g) {
      continue;
    }
    if (n++ == 0) {
      printf("| Name | Value | Meaning |\n");
      printf("|:-----------------|:-------------|:%s|\n",
             "----------------------------------------------");
    }
    printf("| `%s` | %s | %s |\n", c->name, c->value, c->text);
  }
  for (int i = 0; i < nmodes; i++) {
    if (modes[i].group != g || is_none(i)) {
      continue;
    }
    if (n++ == 0) {
      printf("| Type | Meaning |\n");
      printf("|:--------|:-----------------------------------------------------------|\n");
    }
    printf("| %s | %s |\n", modes[i].name, modes[i].text);
  }
  printf("\n");
}

// Copy a document, replacing what is between <!-- spec: ID --> and <!-- end -->
static void print_doc(const char *path) {
  FILE *fl = open_file(path);
  char buf[MAX_LINE], id[MAX_LINE];
  int skip = 0;
  while (read_line(fl, buf)) {
    if (skip && strncmp(buf, "<!-- end -->", 12) == 0) {
      skip = 0;
    } else if (sscanf(buf, "<!-- spec: %s -->", id) == 1) {
      int g = 0;
      if (skip) {
        fail("expected '<!-- end -->' before this");
      }
      while (g < ngroups && strcmp(groups[g].id, id) != 0) {
        g++;
      }
      if (g == ngroups) {
        fail("there is no group '%s'", id);
      }
      fputs(buf, stdout);
      print_table(g);
      groups[g].shown = 1;
      skip = 1;
    }
    if (!skip) {
      fputs(buf, stdout);
    }
  }
  fclose(fl);
  if (skip) {
    fail("expected '<!-- end -->'");
  }
  for (int i = 0; i < ngroups; i++) {
    if (!groups[i].shown) {
      fail("the group '%s' (%s) is not in this document", groups[i].id, groups[i].title);
    }
  }
}

int main(int argc, char *argv[]) {
  const char *what = argc > 2 ? argv[1] : "";
  int doc = strcmp(what, "doc") == 0;
  if (argc != (doc ? 4 : 3) || (!doc && strcmp(what, "def") && strcmp(what, "head")
                                && strcmp(what, "code") && strcmp(what, "lua"))) {
    fprintf(stderr, "usage: bcgen def|head|code|lua SPEC, or bcgen doc SPEC FILE\n");
    return 2;
  }
  read_spec(argv[2]);
  if (doc) {
    print_doc(argv[3]);
  } else if (strcmp(what, "def") == 0) {
    print_def();
  } else if (strcmp(what, "head") == 0) {
    printf("// Generated from %s by bcgen.  Do not edit\n\n", file);
    print_head();
  } else if (strcmp(what, "code") == 0) {
    printf("// Generated from %s by bcgen.  Do not edit\n\n#include \"bcemit.h\"\n", file);
    print_rules();
    print_records();
  } else {
    print_lua();
  }
  return fflush(stdout) || ferror(stdout) ? 1 : 0;
}
