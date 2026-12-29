//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _SCAN_UTILS_H_
#define _SCAN_UTILS_H_

#include <stdio.h>
#include "arena.h"
#include "comments.h"

typedef struct lexeme lexeme;
typedef struct opener opener;
typedef struct sdata sdata;

// The text of a token, which may contain NULs
struct lexeme {
  const char *s;
  int len;
};

// A block or bracket which has not been closed yet
struct opener {
  int tok, line;
  int has_do;  // Has the "do" of this loop been seen?
};

struct sdata {
  int lcmi;           // Length of the opening long bracket, e.g. 3 for [=[
  int line, col;      // Position in the source, counted from 1
  int cr;             // Was the last character a "\r"?
  size_t pos, nread;  // How much of the source has been scanned, and read
  int no_shebang;     // Is a "#" at the start of the source an operator?
  const char *err;    // Why the last token was bad, a format for its text
  int read_err;       // The errno if reading the source failed, otherwise 0
  opener *open;
  int nopen, maxopen;
  lp_comments *cm;  // Where to keep comments, may be NULL
  lp_arena *mem;    // Only used if memory runs out
};

#define SDATA_INIT { .line = 1, .col = 1 }

int checkKw(const char *s);
char *TokenName(int t);
void advance(sdata *sd, const char *s, int len);

// Read up to max bytes, returning 0 at the end of the file or on an error
int read_src(sdata *sd, FILE *src, char *buf, int max);

// The token as it appears in the grammar, defined in parser.y
const char *token_text(int tok);

// Add the matched text to the current comment
#define COMTEXT add_comment(sdt->cm, yytext, yyleng, sdt->line);

// Scanner actions, to keep scan.l logic clear
#define SETTEXT             \
yylval->text.s = yytext;    \
yylval->text.len = yyleng;

#define QSTR            \
SETTEXT                 \
return TK_STRING;

#define BAD(MSG)        \
sdt->err = MSG;         \
return TK_BADCHAR;

#define QSTRBAD BAD("unfinished string")

#define BADTOK BAD("unexpected character '%s'")

// If the level of a closing bracket does not match then its last ']' is put
// back, since it may begin the real one: [=[a]]=]
#define LCOM                              \
if (yyleng == sdt->lcmi) {                \
 BEGIN(0);                                \
} else {                                  \
 yyless(yyleng-1);                        \
 sdt->col--;                              \
 sdt->pos--;                              \
}                                         \
COMTEXT

#define LSTR                              \
if (yyleng-YY_MORE_ADJ == sdt->lcmi) {    \
 BEGIN(0);                                \
 QSTR                                     \
} else {                                  \
 yyless(yyleng-1);                        \
 sdt->col--;                              \
 sdt->pos--;                              \
 yymore();                                \
}

#endif
