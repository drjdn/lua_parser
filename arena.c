//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

#include <stdalign.h>
#include <stdlib.h>
#include <string.h>
#include "arena.h"

#define CHUNK 16384  // Bytes to get at a time

struct chunk {
  chunk *next;
  alignas(max_align_t) char data[];
};

void out_of_memory(lp_arena *mem) {
  longjmp(mem->fail, 1);
}

void *arena_alloc(lp_arena *mem, size_t size) {
  const size_t align = alignof(max_align_t);
  size = (size + align-1) / align * align;
  if (size > mem->left) {
    size_t max = size > CHUNK ? size : CHUNK;
    chunk *c = calloc(1, sizeof(chunk) + max);
    if (c == NULL) {
      out_of_memory(mem);
    }
    c->next = mem->chunks;
    mem->chunks = c;
    mem->next = c->data;
    mem->left = max;
  }
  void *res = mem->next;
  mem->next += size;
  mem->left -= size;
  return res;
}

void *arena_realloc(lp_arena *mem, void *old, size_t size) {
  void *res = realloc(old, size);
  if (res == NULL) {
    out_of_memory(mem);
  }
  return res;
}

void arena_free(lp_arena *mem) {
  while (mem->chunks != NULL) {
    chunk *c = mem->chunks;
    mem->chunks = c->next;
    free(c);
  }
  mem->left = 0;
}
