//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _COMMENTS_H_
#define _COMMENTS_H_

struct lp_arena;

typedef struct lp_comment lp_comment;
typedef struct lp_token lp_token;
typedef struct lp_comments lp_comments;

struct lp_comment {
  char *text;
  int len, max;
  int nl;      // Is it on a later line than whatever is before it?
  int blank;   // Is there a blank line before it?
  int eol;     // Does it run to the end of the line, unlike --[[ ]]?
};

struct lp_token {
  int len;
  char first;  // First character
  int nl, blank;  // As above
  int cend;    // Number of comments before this token
};

// The comments of a program.  The printer writes the same tokens in the same
// order as the source, apart from some separators, so the tokens are recorded
// in order to find where each comment belongs
struct lp_comments {
  lp_comment *list;
  int n, max;
  lp_token *toks;
  int ntok, maxtok;
  int line;    // Where the last token or comment ended
  int blanks;  // Are there any blank lines?
  struct lp_arena *mem;  // Only used if memory runs out
};

// These do nothing if cm is NULL.  line is where the text starts for start_comment,
// and where it ends for add_comment, which appends to the last comment
void start_comment(lp_comments *cm, int line, int eol);
void add_comment(lp_comments *cm, const char *text, int len, int line);
void add_token(lp_comments *cm, const char *text, int len, int first_line,
               int last_line);
void free_comments(lp_comments *cm);

#endif // _COMMENTS_H_
