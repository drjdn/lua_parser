//The MIT License
//
//Copyright (c) 2026 Jason D. Nielsen <drjdnielsen@gmail.com>

// An interactive prompt.  Code is compiled to bytecode by this library, not by LuaJIT,
// which only runs it.

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <luajit.h>
#include <readline/readline.h>
#include <readline/history.h>
#include "color.h"
#include "complete.h"
#include "driver.h"

// The source of the function which describes results
static const char show_src[] =
#include "show.inc"
;

#define PROMPT  "> "
#define PROMPT2 ">> "

// Readline needs to know which characters don't take up any space
#define COLORED(COLOR, S) "\001" BOLD COLOR "\002" S "\001" RESET "\002"

// The code typed so far, each line ending with a newline
typedef struct input input;

struct input {
  char *s;
  size_t len, max;
};

// Callbacks of readline and signal handlers aren't passed any data
static lua_State *globalL;
static int show_ref;
static input pending;
static completions found;
static volatile sig_atomic_t cancelled;

static void add_input(input *in, const char *s, size_t len) {
  if (in->len + len + 1 > in->max) {
    in->max = 2*(in->len + len) + 64;
    in->s = realloc(in->s, in->max);
    if (in->s == NULL) {
      fprintf(stderr, "not enough memory\n");
      exit(1);
    }
  }
  memcpy(in->s + in->len, s, len);
  in->len += len;
  in->s[in->len] = 0;
}

// Print an error with the message in red.  For a syntax error the second line is from
// the source.  Otherwise there may be a stack trace
static void print_error(const char *msg, int syntax) {
  int color = use_color(stderr), trace = 0;
  fflush(stdout);
  for (int line = 1; ; line++) {
    int len = strcspn(msg, "\n");
    trace |= !syntax && strncmp(msg, "stack traceback:", 16) == 0;
    if (color && len > 0 && !(syntax && line == 2)) {
      fprintf(stderr, "%s%.*s%s\n", trace ? DIM : RED, len, msg, RESET);
    } else {
      fprintf(stderr, "%.*s\n", len, msg);
    }
    if (msg[len] == 0) {
      break;
    }
    msg += len+1;
  }
}

static const char *prompt(int more) {
  if (use_color(stdout)) {
    return more ? COLORED(YELLOW, PROMPT2) : COLORED(GREEN, PROMPT);
  }
  return more ? PROMPT2 : PROMPT;
}

// ---- Compiling

// Did the first of these get further before finding an error?
static int is_further(lp_module *a, lp_module *b) {
  return a->err_line > b->err_line ||
         (a->err_line == b->err_line && a->err_col > b->err_col);
}

static void *no_memory(void) {
  fprintf(stderr, "not enough memory\n");
  return NULL;
}

// Compile the input as an expression if possible, otherwise as statements.  Returns
// NULL if this fails, with *more set if it needs another line, or else after printing
// the error.  If at_end is set then there are no more lines
static char *compile_input(input *in, size_t *len, int at_end, int *more) {
  int err, err2;
  *more = 0;
  lp_module *mod = new_mod_from_input(in->s, in->len, MOD_EXP);
  if (mod == NULL) {
    return no_memory();
  }
  char *res = parse_mod_bytecode(mod, 0, len, &err);
  if (err != 0 && mod->root == NULL) {
    lp_module *stat = new_mod_from_input(in->s, in->len, MOD_STAT);
    if (stat == NULL) {
      delete_mod(mod);
      return no_memory();
    }
    res = parse_mod_bytecode(stat, 0, len, &err2);
    *more = !at_end && res == NULL && stat->root == NULL && (mod->incomplete || stat->incomplete);
    if (stat->root != NULL || !is_further(mod, stat)) {
      lp_module *tmp = mod;
      mod = stat;
      stat = tmp;
    }
    delete_mod(stat);
  }
  if (res == NULL && !*more) {
    print_error(mod->err ? mod->err : "not enough memory", 1);
  }
  delete_mod(mod);
  return res;
}

// ---- Running

static void stop(lua_State *L, lua_Debug *ar) {
  (void) ar;
  lua_sethook(L, NULL, 0, 0);
  luaL_error(L, "interrupted!");
}

// Only setting a hook is safe here.  If it is never called, as in a loop compiled by
// the JIT, then interrupting again ends the program
static void interrupt(int sig) {
  signal(sig, SIG_DFL);
  lua_sethook(globalL, stop, LUA_MASKCALL | LUA_MASKRET | LUA_MASKCOUNT, 1);
}

static int traceback(lua_State *L) {
  if (!lua_isstring(L, 1)) {
    if (lua_isnoneornil(L, 1) || !luaL_callmeta(L, 1, "__tostring") ||
        !lua_isstring(L, -1)) {
      lua_settop(L, 1);
      lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
    }
    lua_replace(L, 1);
    lua_settop(L, 1);
  }
  luaL_traceback(L, L, lua_tostring(L, 1), 1);
  return 1;
}

// Call a function, keeping all of its results.  Prints any error
static int call(lua_State *L, int nargs) {
  int base = lua_gettop(L) - nargs;
  lua_pushcfunction(L, traceback);
  lua_insert(L, base);
  void (*old)(int) = signal(SIGINT, interrupt);
  int status = lua_pcall(L, nargs, LUA_MULTRET, base);
  signal(SIGINT, old);
  lua_sethook(L, NULL, 0, 0);  // It may have been interrupted just as it ended
  lua_remove(L, base);
  if (status != 0) {
    const char *msg = lua_tostring(L, -1);
    print_error(msg ? msg : "(error object is not a string)", 0);
    lua_pop(L, 1);
  }
  return status;
}

// Load the function which describes results.  Returns 0 if this fails
static int load_show(lua_State *L) {
  size_t len;
  int err;
  lp_module *mod = new_mod_from_string(show_src);
  char *code = mod ? parse_mod_bytecode(mod, 0, &len, &err) : NULL;
  int ok = code && luaL_loadbufferx(L, code, len, "=show", "b") == 0 &&
           lua_pcall(L, 0, 1, 0) == 0;
  if (ok) {
    show_ref = luaL_ref(L, LUA_REGISTRYINDEX);
  }
  free(code);
  if (mod) {
    delete_mod(mod);
  }
  return ok;
}

static int screen_width(void) {
  int rows, cols = 80;
  if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
    rl_reset_screen_size();
    rl_get_screen_size(&rows, &cols);
  }
  return cols < 20 ? 20 : cols > 120 ? 120 : cols;
}

static void run(lua_State *L, const char *code, size_t len) {
  lua_settop(L, 0);
  if (luaL_loadbufferx(L, code, len, "=<stdin>", "b") != 0) {
    print_error(lua_tostring(L, -1), 0);
  } else if (call(L, 0) == 0 && lua_gettop(L) > 0) {
    int n = lua_gettop(L);
    if (!lua_checkstack(L, LUA_MINSTACK)) {
      print_error("too many results to print", 0);
    } else {
      lua_rawgeti(L, LUA_REGISTRYINDEX, show_ref);
      lua_insert(L, 1);
      lua_pushinteger(L, screen_width());
      lua_insert(L, 2);
      lua_pushboolean(L, use_color(stdout));
      lua_insert(L, 3);
      if (call(L, n+2) == 0) {
        size_t size;
        const char *s = lua_tolstring(L, -1, &size);
        fwrite(s, 1, size, stdout);
        putchar('\n');
      }
    }
  }
  lua_settop(L, 0);
  fflush(stdout);
}

// ---- Reading

static char *next_match(const char *text, int state) {
  static int i;
  (void) text;
  if (state == 0) {
    i = 0;
  }
  return i < found.n ? strdup(found.list[i++]) : NULL;
}

static char **complete_line(const char *text, int start, int end) {
  char **res = NULL;
  rl_sort_completion_matches = 1;
  input code = { 0 };
  (void) start;
  add_input(&code, pending.s ? pending.s : "", pending.len);
  add_input(&code, rl_line_buffer, end);
  complete(globalL, code.s, code.len, &found);
  free(code.s);
  if (!found.in_quotes) {
    // Don't fall back to the names of files
    rl_attempted_completion_over = 1;
    rl_completion_append_character = 0;
    rl_sort_completion_matches = 0;
    if (found.in_key) {
      // Readline adds the closing quote.  Don't repeat what is already there
      int quote = rl_line_buffer[end] == '"' || rl_line_buffer[end] == '\'';
      rl_completion_suppress_quote = quote;
      rl_completion_append_character = quote || rl_line_buffer[end] == ']' ? 0 : ']';
    } else if (rl_line_buffer[end] == ']') {
      for (int i = 0; i < found.n; i++) {
        found.list[i][strcspn(found.list[i], "]")] = 0;
      }
    }
    if (found.len == (int) strlen(text)) {
      res = rl_completion_matches(text, next_match);
    }
  }
  free_completions(&found);
  return res;
}

static void cancel(int sig) {
  (void) sig;
  cancelled = 1;
}

// Called by readline after a signal, once it is safe to do more.  Starts again with
// nothing typed
static int after_signal(void) {
  if (cancelled) {
    cancelled = 0;
    pending.len = 0;
    using_history();
    rl_crlf();
    rl_replace_line("", 1);
    rl_set_prompt(prompt(0));
    rl_on_new_line();
    rl_redisplay();
  }
  return 0;
}

static void init_readline(void) {
  rl_readline_name = "lua";
  rl_attempted_completion_function = complete_line;
  // Anything which can't be part of a name
  rl_completer_word_break_characters = " \t\n\"'`~!@#$%^&*()-=+[]{}\\|;:,.<>/?";
  rl_completer_quote_characters = "\"'";
  rl_signal_event_hook = after_signal;
}

// Returns 0 at the end of the input
static int read_line(int tty) {
  if (tty) {
    cancelled = 0;
    void (*old)(int) = signal(SIGINT, cancel);
    char *line = readline(prompt(pending.len > 0));
    signal(SIGINT, old);
    if (line == NULL) {
      printf("\n");
      return 0;
    }
    add_input(&pending, line, strlen(line));
    add_input(&pending, "\n", 1);
    free(line);
    return 1;
  }
  char *line = NULL;
  size_t max = 0;
  ssize_t len = getline(&line, &max, stdin);
  if (len > 0) {
    add_input(&pending, line, len);
    if (line[len-1] != '\n') {
      add_input(&pending, "\n", 1);
    }
  }
  free(line);
  return len > 0;
}

// Keep all of the lines together, without the last newline
static void remember(input *in) {
  if (strspn(in->s, " \t\r\n") < in->len) {
    in->s[in->len-1] = 0;
    HIST_ENTRY *last = history_length > 0 ? history_get(history_base+history_length-1)
                                          : NULL;
    if (last == NULL || strcmp(last->line, in->s) != 0) {
      add_history(in->s);
    }
    in->s[in->len-1] = '\n';
  }
}

int main(int argc, char **argv) {
  int tty = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
  if (argc != 1) {
    fprintf(stderr, "Usage: %s\nRuns Lua code from stdin, a line at a time\n", argv[0]);
    return 1;
  }
  lua_State *L = globalL = luaL_newstate();
  if (L == NULL) {
    fprintf(stderr, "%s: can't create a Lua state\n", argv[0]);
    return 1;
  }
  luaL_openlibs(L);
  if (!load_show(L)) {
    fprintf(stderr, "%s: can't load lua/show.lua\n", argv[0]);
    return 1;
  }
  if (tty) {
    init_readline();
    printf("%s\nTab completes names, Ctrl-C cancels and Ctrl-D exits\n", LUAJIT_VERSION);
  }

  int more;
  while (read_line(tty)) {
    size_t len;
    char *code = compile_input(&pending, &len, 0, &more);
    if (more) {
      continue;
    }
    if (tty) {
      remember(&pending);
    }
    pending.len = 0;
    if (code != NULL) {
      run(L, code, len);
      free(code);
    }
  }
  if (pending.len > 0) {
    size_t len;
    free(compile_input(&pending, &len, 1, &more));  // Only to print the error
  }
  free(pending.s);
  lua_close(L);
  return 0;
}
