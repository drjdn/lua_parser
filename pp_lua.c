//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pp_lua.h"

// The number of characters in some UTF-8 text
static int count_chars(const char *s, int len) {
  int n = 0;
  for (int i = 0; i < len; i++) {
    n += (s[i] & 0xC0) != 0x80;
  }
  return n;
}

// The column after printing some text which starts at col
static int column(int col, const char *s, int len) {
  for (int i = len; i > 0; i--) {
    if (s[i-1] == '\n' || s[i-1] == '\r') {
      return count_chars(s+i, len-i);
    }
  }
  return col + count_chars(s, len);
}

// All output goes through here
static void out(FILE *fl, opts *op, const char *s, int len) {
  fwrite(s, 1, len, fl);
  op->col = column(op->col, s, len);
}

static void newline(FILE *fl, opts *op, int indent) {
  fprintf(fl, "\n%*s", indent, "");
  op->col = indent;
}

// Print the comments up to number cend, which come before a token starting with c
// that was on a new line if tok_nl is set, after a blank one if blank is.  At the end of
// the file c is 0.  Blank lines are only kept where there would be a new line anyway
static void put_comments(FILE *fl, opts *op, int cend, int tok_nl, int blank, char c) {
  int brk = 0, own = 0, eol = 0, tok_ind = 0, com_ind;
  if (op->com >= cend) {
    return;
  }
  for (int i = 0; i < op->nws; i++) {
    tok_ind++;
    if (op->ws[i] == '\n') {
      brk = 1;
      tok_ind = 0;
    }
  }
  if (!op->started) {
    brk = 1;
  }
  if (brk) {
    com_ind = tok_ind + (op->closing ? op->ind : 0);
  } else {
    // Inside of an expression or the like, which now has to be split
    com_ind = (op->lev+1)*op->ind;
    tok_ind = c == ')' || c == ']' || c == '}' ? op->lev*op->ind : com_ind;
  }

  for (; op->com < cend; op->com++) {
    lp_comment *cm = &op->cm->list[op->com];
    if (!op->started) {
      own = 1;
    } else if (cm->nl || eol) {
      own = 1;
      if (cm->blank && brk && !op->opening) {
        newline(fl, op, 0);
      }
      newline(fl, op, com_ind);
      op->opening = 0;
    } else {
      out(fl, op, " ", 1);
    }
    out(fl, op, cm->text, cm->len);
    op->started = 1;
    eol = cm->eol;
  }
  op->nws = 0;
  if (c == 0) {
    return;
  }
  if (eol || tok_nl || op->closing || (brk && !own)) {
    if (blank && brk && !op->opening && !op->closing) {
      newline(fl, op, 0);
    }
    newline(fl, op, tok_ind);
  } else {
    out(fl, op, " ", 1);
  }
}

// Print some tokens and white space, along with any comments before them
static void put_len(FILE *fl, opts *op, const char *s, int len) {
  if (op->measuring) {
    op->left = memchr(s, '\n', len) || memchr(s, '\r', len) ? -1
                                                          : op->left - count_chars(s, len);
    return;
  }
  if (op->cm == NULL) {
    out(fl, op, s, len);
    return;
  }
  while (len > 0) {
    int n = 1;
    if (*s == ' ' || *s == '\n') {
      // Hold this back, since a comment may have to go before it
      if (op->nws == op->maxws) {
        int max = op->maxws ? 2*op->maxws : 64;
        char *ws = realloc(op->ws, max);
        if (ws == NULL) {
          op->failed = 1;
          return;
        }
        op->ws = ws;
        op->maxws = max;
      }
      op->ws[op->nws++] = *s;
    } else {
      lp_token *t = &op->cm->toks[op->tok], *end = &op->cm->toks[op->cm->ntok];
      int blank = 0;
      // Skip separators which are not printed.  A ";" in a table becomes a ","
      while (t < end && *s != ',' && (t->first == ';' || t->first == ',')) {
        blank |= t->blank;
        t++;
      }
      if (t < end) {
        blank |= t->blank;
        put_comments(fl, op, t->cend, t->nl, blank, *s);
        n = t->len < len ? t->len : len;
        t++;
      }
      op->tok = t - op->cm->toks;
      if (op->nws > 0) {
        if (blank && op->ws[0] == '\n' && op->started && !op->opening && !op->closing) {
          newline(fl, op, 0);
        }
        out(fl, op, op->ws, op->nws);
      }
      out(fl, op, s, n);
      op->nws = 0;
      op->started = 1;
      op->opening = 0;
      op->closing = 0;
    }
    s += n;
    len -= n;
  }
}

static void put(FILE *fl, opts *op, const char *s) {
  put_len(fl, op, s, strlen(s));
}

void pp_lua_end(FILE *fl, opts *op) {
  if (op->cm != NULL) {
    put(fl, op, "\n");
    put_comments(fl, op, op->cm->n, 0, 0, 0);
    free(op->ws);
  }
}

// Is there a comment inside of the table which is about to be printed?
static int has_comment(opts *op) {
  int depth = 0;
  if (op->cm == NULL || op->com == op->cm->n) {
    return 0;
  }
  lp_token *toks = op->cm->toks;
  for (int i = op->tok; i < op->cm->ntok; i++) {
    if (toks[i].cend > toks[op->tok].cend) {
      return 1;
    }
    if (toks[i].first == '{') {
      depth++;
    } else if (toks[i].first == '}' && --depth == 0) {
      break;
    }
  }
  return 0;
}

static void nl(FILE *fl, opts *op) {
  put(fl, op, "\n");
  for (int i = 0; i < op->lev*op->ind; i++) {
    put(fl, op, " ");
  }
}

static void indent(FILE *fl, opts *op) {
  op->lev = op->lev+1;
  nl(fl, op);
  op->opening = 1;
}

static void dedent(FILE* fl, opts *op) {
  op->lev = op->lev-1;
  nl(fl, op);
  op->closing = 1;
}

// Is there a comment before the next token to be printed?
static int comment_next(opts *op) {
  if (op->cm == NULL) {
    return 0;
  }
  lp_token *t = &op->cm->toks[op->tok], *end = &op->cm->toks[op->cm->ntok];
  while (t < end && t->first == ';') {
    t++;
  }
  return op->com < (t < end ? t->cend : op->cm->n);
}

// Print the statements inside of something, leaving the next token on a line of its own.
// If there are none then it goes on the same line, unless split is set
static void block(FILE *fl, lp_node *stats, opts *op, int split) {
  if (stats->lnd != NULL || comment_next(op)) {
    indent(fl, op);
    pp_lua(fl, stats, op);
    dedent(fl, op);
  } else if (split) {
    nl(fl, op);
    op->closing = 1;
  } else {
    put(fl, op, " ");
  }
}

// Does the printed form of this statement begin with a "("?
static int starts_with_paren(lp_node *nd) {
  for (;;) {
    switch(nd->ntype) {
      case LP_BRAK:
        return 1;
      case LP_ASSN:
      case LP_FC1:
      case LP_FC2:
        nd = nd->vec[0];
        break;
      case LP_ELST:
        nd = nd->lnd->nd;
        break;
      default:
        return 0;
    }
  }
}

// Print the "[" before a key.  A long string needs a space: a[ [[b]] ]
static void open_key(FILE *fl, lp_node *key, opts *op) {
  while (key->ntype == LP_BOP) {
    key = key->vec[0];
  }
  put(fl, op, key->ntype == LP_STR && key->val[0] == '[' ? "[ " : "[");
}

// Print operators, calls and indexing
static void pp_chain(FILE *fl, lp_node *tree, opts *op) {
  lp_node **chain;
  int n = left_chain(tree, &chain);
  if (chain == NULL) {
    op->failed = 1;
    return;
  }
  pp_lua(fl, chain[n-1]->vec[0], op);
  for (int i = n-1; i >= 0; i--) {
    lp_node *nd = chain[i];
    if (op->measuring && op->left < 0) {
      break;
    }
    if (nd->ntype == LP_BOP) {
      put(fl, op, " ");
      put(fl, op, nd->op);
      put(fl, op, " ");
    } else if (nd->ntype == LP_FC2) {
      put(fl, op, ":");
    }
    pp_lua(fl, nd->vec[1], op);
    if (nd->ntype == LP_FC2) {
      pp_lua(fl, nd->vec[2], op);
    }
  }
  free(chain);
}

// Does this need a space after a "-" before it?  Otherwise that would start a comment
static int starts_with_minus(lp_node *nd) {
  while (nd->ntype == LP_BOP || nd->ntype == LP_FC1 || nd->ntype == LP_FC2) {
    nd = nd->vec[0];
  }
  return nd->ntype == LP_UOP && nd->op[0] == '-';
}

// Does something fit on this line, along with a space before it and a "," after it?
static int fits(lp_node *tree, opts *op) {
  int col = op->nws > 0 ? column(op->col, op->ws, op->nws) : op->col;
  opts measure = { .measuring = 1, .left = op->width - col - 2 };
  pp_lua(NULL, tree, &measure);
  op->failed |= measure.failed;
  return measure.left >= 0;
}

// Is this a list of short values, which can share lines?
static int is_plain(lp_node *list) {
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    lp_node *nd = l->nd;
    if (nd->ntype == LP_UOP) {
      nd = nd->vec[0];
    }
    if (nd->ntype != LP_NUM && nd->ntype != LP_STR && nd->ntype != LP_NAME &&
        nd->ntype != LP_BOOL) {
      return 0;
    }
  }
  return 1;
}

// Print a table which has fields.  It goes on one line if it fits and has no comments in it.
// Otherwise there is one field on each line, or as many as fit for a list of short values
static void pp_table(FILE *fl, lp_node *tree, opts *op) {
  lp_node *list = tree->vec[0];
  int comments = has_comment(op);
  if (op->measuring || (!comments && fits(tree, op))) {
    put(fl, op, "{");
    pp_lua(fl, list, op);
    put(fl, op, "}");
    return;
  }
  int fill = !comments && is_plain(list);
  put(fl, op, "{");
  indent(fl, op);
  for (lp_item *l = list->lnd; l != NULL; l = l->next) {
    pp_lua(fl, l->nd, op);
    if (l->next == NULL) {
      break;
    }
    put(fl, op, ",");
    if (fill && fits(l->next->nd, op)) {
      put(fl, op, " ");
    } else {
      nl(fl, op);
      op->opening = fill;  // Lines don't match those of the source, so ignore blank ones
    }
  }
  dedent(fl, op);
  put(fl, op, "}");
}

void pp_lua(FILE *fl, lp_node *tree, opts *op) {
  lp_item *head = tree->lnd;
  if (op->measuring && op->left < 0) {
    return;
  }
  switch(tree->ntype) {
    case LP_ARG0:
      put(fl, op, "()");
      break;
    case LP_ARG1:
      put(fl, op, "(");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, ")");
      break;      
    case LP_ASSN:
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " = ");
      pp_lua(fl, tree->vec[1], op);
      break;
    case LP_BRAK:
      put(fl, op, "(");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, ")");
      break;      
    case LP_DO:
      put(fl, op, "do");
      block(fl, tree->vec[0], op, 0);
      put(fl, op, "end");
      break;      
    case LP_ELIF:
      put(fl, op, "elseif ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " then");
      block(fl, tree->vec[1], op, 1);
      break;      
    case LP_FBOD1:
      put(fl, op, "()");
      block(fl, tree->vec[0], op, 0);
      put(fl, op, "end");
      break;
    case LP_FBOD2:
      put(fl, op, "(");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, ")");
      block(fl, tree->vec[1], op, 0);
      put(fl, op, "end");
      break;      
    case LP_BOP:
    case LP_FC1:
    case LP_FC2:
      pp_chain(fl, tree, op);
      break;
    case LP_FDEF:
      put(fl, op, "function ");
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_FLD1:
      open_key(fl, tree->vec[0], op);
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, "] = ");
      pp_lua(fl, tree->vec[1], op);
      break;
    case LP_FLD2:
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " = ");
      pp_lua(fl, tree->vec[1], op);
      break;      
    case LP_FOR1:
      put(fl, op, "for ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " = ");
      pp_lua(fl, tree->vec[1], op);
      put(fl, op, ", ");
      pp_lua(fl, tree->vec[2], op);      
      put(fl, op, " do");
      block(fl, tree->vec[3], op, 0);
      put(fl, op, "end");
      break;      
    case LP_FOR2:
      put(fl, op, "for ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " = ");
      pp_lua(fl, tree->vec[1], op);
      put(fl, op, ", ");
      pp_lua(fl, tree->vec[2], op);
      put(fl, op, ", ");
      pp_lua(fl, tree->vec[3], op);            
      put(fl, op, " do");
      block(fl, tree->vec[4], op, 0);
      put(fl, op, "end");
      break;      
    case LP_FOR3:
      put(fl, op, "for ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " in ");
      pp_lua(fl, tree->vec[1], op);
      put(fl, op, " do");
      block(fl, tree->vec[2], op, 0);
      put(fl, op, "end");
      break;      
    case LP_FUNC:
      put(fl, op, "function ");
      pp_lua(fl, tree->vec[0], op);
      pp_lua(fl, tree->vec[1], op);
      break;
    case LP_GOTO:
      put(fl, op, "goto ");
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_IF1:
      put(fl, op, "if ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " then");
      block(fl, tree->vec[1], op, 0);
      put(fl, op, "end");
      break;            
    case LP_IF2:
      put(fl, op, "if ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " then");
      block(fl, tree->vec[1], op, 1);
      put(fl, op, "else");
      block(fl, tree->vec[2], op, 1);
      put(fl, op, "end");
      break;            
    case LP_IF3:
      put(fl, op, "if ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " then");
      block(fl, tree->vec[1], op, 1);
      pp_lua(fl, tree->vec[2], op);
      put(fl, op, "end");
      break;            
    case LP_IF4:
      put(fl, op, "if ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " then");
      block(fl, tree->vec[1], op, 1);
      pp_lua(fl, tree->vec[2], op);
      put(fl, op, "else");
      block(fl, tree->vec[3], op, 1);
      put(fl, op, "end");
      break;            
    case LP_KY1:
      open_key(fl, tree->vec[0], op);
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, "]");
      break;
    case LP_KY2:
      put(fl, op, ".");
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_LABL:
      put(fl, op, "::");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, "::");
      break;
    case LP_LFUNC:
      put(fl, op, "local function ");
      pp_lua(fl, tree->vec[0], op);
      pp_lua(fl, tree->vec[1], op);
      break;            
    case LP_LOCA:
      put(fl, op, "local ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " = ");
      pp_lua(fl, tree->vec[1], op);
      break;            
    case LP_LOCL:
      put(fl, op, "local ");
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_MEMB:
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, ":");
      pp_lua(fl, tree->vec[1], op);
      break;
    case LP_REPEAT:
      put(fl, op, "repeat");
      block(fl, tree->vec[0], op, 0);
      put(fl, op, "until ");
      pp_lua(fl, tree->vec[1], op);
      break;            
    case LP_RETN0:
      put(fl, op, "return");
      break;
    case LP_RETN1:
      put(fl, op, "return ");
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_TBL0:
      put(fl, op, "{}");
      break;
    case LP_TBL1:
      pp_table(fl, tree, op);
      break;
    case LP_WHILE:
      put(fl, op, "while ");
      pp_lua(fl, tree->vec[0], op);
      put(fl, op, " do");
      block(fl, tree->vec[1], op, 0);
      put(fl, op, "end");
      break;            
    case LP_ELST:
      while (head != NULL) {
        pp_lua(fl, head->nd, op);
        if (head->next != NULL) {
          put(fl, op, ", "); 
        }
        head = head->next;
      }
      break;      
    case LP_FLST:
      while (head != NULL) {
        pp_lua(fl, head->nd, op);
        if (head->next != NULL) {
          put(fl, op, "."); 
        }        
        head = head->next;
      }
      break;            
    case LP_IFLST:
      while (head != NULL) {
        pp_lua(fl, head->nd, op);
        head = head->next;
      }
      break;            
    case LP_SLST:
      while (head != NULL) {
        pp_lua(fl, head->nd, op);
        if (head->next != NULL) {
          // Otherwise the next line would be read as a call: a = b (f)()
          if (starts_with_paren(head->next->nd)) {
            out(fl, op, ";", 1);  // Not a token of the source
          }
          nl(fl, op);
        }
        head = head->next;
      }
      break;      
    case LP_UOP:
      put(fl, op, tree->op);
      if (tree->op[0] == 'n' || (tree->op[0] == '-' && starts_with_minus(tree->vec[0]))) {
        put(fl, op, " ");
      }
      pp_lua(fl, tree->vec[0], op);
      break;
    case LP_BRK:
      put(fl, op, "break");
      break;            
    case LP_BOOL:
    case LP_ELLI:
      put(fl, op, tree->val);
      break;
    case LP_NAME:
    case LP_NUM:
    case LP_STR:
      put_len(fl, op, tree->val, tree->len);
      break;
    default:
      fprintf(fl, "pp_lua: Serious problem!\n");
      break;
  }
}
