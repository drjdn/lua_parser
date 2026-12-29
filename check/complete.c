// Checks tab completion

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include "complete.h"
#include "report.h"

static const char *setup =
  "t = {alpha = 1, alps = function() end, ['not a name'] = 1, ['end'] = 1, [1] = {one = 1},"
  "     sub = {deep = {er = 1}}, ['a b'] = {spaced = 1}}\n"
  "obj = setmetatable({own = 1}, {__index = setmetatable({method = print},"
  "                   {__index = {base = print}})})\n"
  "loop = {}; setmetatable(loop, {__index = loop})\n"
  "bad = setmetatable({}, {__index = function() error('called') end})\n"
  "str = 'x'; num = 1\n"
  "arr = {5, 6, [10] = 7, [2.5] = 8, [-1] = 9, [true] = 1, ['q\"'] = 1, key = 1}\n";

// The matches are joined with spaces.  Otherwise "-" is for when the cursor
// isn't in code, and "file" for in a quoted string
static const char *cases[][2] = {
  { "t.al", "alpha alps" },
  { "t:al", "alps" },
  { "t.", "alpha alps sub" },
  { "x = 1 + t . al", "alpha alps" },
  { "t.sub.deep.e", "er" },
  { "t[1].", "one" },
  { "t['sub'].de", "deep" },
  { "t[\"a b\"].", "spaced" },
  { "t[t].", "" },
  { "f().", "" },
  { "f().t.al", "" },
  { "t.missing.x", "" },
  { "num.", "" },
  { "nothing.at.all", "" },
  { "obj.", "base method own" },
  { "obj:", "base method" },
  { "loop.x", "" },
  { "bad.x", "" },
  { "bad.x.y", "" },
  { "str:up", "upper" },
  { "('x'):up", "upper" },
  { "f('x'):up", "" },
  { "io.stdout:wr", "write" },
  { "_G.t.alph", "alpha" },
  { "t..st", "str string" },
  { "whi", "while" },
  { "setm", "setmetatable" },
  { "local value = 1\nprint(val", "value" },
  { "x.value = 1\nval", "" },
  { "#t.alph", "alpha" },
  { "-- t.al", "-" },
  { "--[[ t.al", "-" },
  { "--[[ x ]] t.alph", "alpha" },
  { "[[ t.al", "-" },
  { "arr[", "-1] 1] 2] 2.5] 10] \"key\"]" },
  { "x = arr[1", "1] 10]" },
  { "arr['k", "key" },
  { "arr[\"", "key" },
  { "arr[ar", "arr" },
  { "arr['zz", "" },
  { "t.sub[", "\"deep\"]" },
  { "t.sub[\"deep\"][", "\"er\"]" },
  { "obj[\"", "base method own" },
  { "missing[whi", "while" },
  { "missing['", "" },
  { "f()['", "" },
  { "12", "-" },
  { "dofile 't.al", "file" },
  { "x = \"it's\" .. t.alph", "alpha" },
};

int main(void) {
  int failed = 0, n = sizeof(cases)/sizeof(cases[0]);
  lua_State *L = luaL_newstate();
  luaL_openlibs(L);
  if (luaL_dostring(L, setup)) {
    printf("%s %s\n", fail_text(), lua_tostring(L, -1));
    return 1;
  }
  int top = lua_gettop(L);
  for (int i = 0; i < n; i++) {
    completions c = { 0 };
    char got[4096] = "";
    complete(L, cases[i][0], strlen(cases[i][0]), &c);
    if (c.len < 0) {
      strcpy(got, c.in_quotes ? "file" : "-");
    } else if (c.n > 0) {
      for (int j = 0; j < c.n; j++) {
        size_t len = strlen(got);
        snprintf(got+len, sizeof(got)-len, "%s%s", j ? " " : "", c.list[j]);
      }
    }
    if (strcmp(got, cases[i][1]) != 0 || lua_gettop(L) != top) {
      printf("%s completing \"%s\": got \"%s\" rather than \"%s\"\n", fail_text(),
             cases[i][0], got, cases[i][1]);
      failed++;
    }
    free_completions(&c);
  }
  lua_close(L);
  print_totals("complete", n, failed);
  return failed != 0;
}
