//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// Memory for the tree of a module, which is all freed at once.  Nothing here returns if
// there is not enough memory, so callers don't have to check for it

#ifndef _ARENA_H_
#define _ARENA_H_

#include <setjmp.h>
#include <stddef.h>

typedef struct lp_arena lp_arena;
typedef struct chunk chunk;

struct lp_arena {
  chunk *chunks;
  char *next;       // Unused space in the first chunk
  size_t left;
  jmp_buf fail;     // Where to go if there is no more memory, set by the user
};

// Returns zeroed memory
void *arena_alloc(lp_arena *mem, size_t size);
void arena_free(lp_arena *mem);

// As for realloc, but for memory which isn't part of the arena
void *arena_realloc(lp_arena *mem, void *old, size_t size);

_Noreturn void out_of_memory(lp_arena *mem);

#endif // _ARENA_H_
