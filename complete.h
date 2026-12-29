//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#ifndef _COMPLETE_H_
#define _COMPLETE_H_

#include <stddef.h>
#include <lua.h>

typedef struct completions completions;

struct completions {
  char **list;    // Sorted, and starting with the word before the cursor
  int n, max;
  int len;        // Length of that word, or -1 if the cursor isn't in code
  int in_quotes;  // Is the cursor inside of a quoted string, other than a key?
  int in_key;     // Is it inside of a quoted key, as in a["b?
};

// Find the ways to complete the last word of src, which is all of the code before the
// cursor.  No Lua code is run, so metamethods are ignored other than tables given as
// __index.  c must be zeroed first, and freed with free_completions
void complete(lua_State *L, const char *src, size_t len, completions *c);
void free_completions(completions *c);

#endif // _COMPLETE_H_
