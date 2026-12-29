---
title: "Lua Parser: Library Guide"
author: "Jason D. Nielsen"
documentclass: article
papersize: letter
geometry: margin=1in
fontsize: 11pt
colorlinks: true
linkcolor: RoyalBlue
urlcolor: RoyalBlue
toccolor: RoyalBlue
toc: true
numbersections: true
---

# Overview

The parser can be used from C to pretty print Lua code, compile it to LuaJIT
bytecode, or examine its syntax tree. The interface is in `driver.h`.

Everything about one piece of code is kept in a `module`:

1. Create a module from a file, a string or standard input.
2. Call **one** of the parse functions, **once**. The source is used up by this, so
   make a new module to parse it again.
3. Use the result, or the error message.
4. Free the result with `free` and the module with `delete_mod`.

There is no global state used in parsing, so separate modules are independent.

# Building

```bash
make shared
```

This makes `liblparser.so`. There is no install target. To build a program in the
same directory:

```bash
gcc -I. -o format format.c -L. -llparser -Wl,-rpath,'$ORIGIN'
```

The code uses the POSIX functions `fmemopen` and `open_memstream`. LuaJIT is not
needed, either to build the library or to generate bytecode with it.

# Examples

## Pretty printing a string

```c
#include <stdio.h>
#include <stdlib.h>
#include "driver.h"

int main(void) {
  int err;
  lp_module *mod = new_mod_from_string("x=1 if x then print(x) end");
  if (mod == NULL) {
    perror("new_mod_from_string");
    return 1;
  }
  char *code = parse_mod_str(mod, &err);
  if (code != NULL) {
    fputs(code, stdout);
  } else {
    fprintf(stderr, "%s\n", mod->err);
  }
  free(code);
  delete_mod(mod);
  return err != 0;
}
```

This prints:

```lua
x = 1
if x then
   print(x)
end
```

## Compiling a file

```c
#include <stdio.h>
#include <stdlib.h>
#include "driver.h"

int main(int argc, char **argv) {
  int err;
  size_t len;
  lp_module *mod = argc == 2 ? new_mod_from_file(argv[1]) : NULL;
  if (mod == NULL) {
    fprintf(stderr, "can't open the file\n");
    return 1;
  }
  char *code = parse_mod_bytecode(mod, 0, &len, &err);
  if (code != NULL) {
    fwrite(code, 1, len, stdout);
  }
  free(code);
  delete_mod(mod);
  return err != 0;
}
```

There is no need to print the error here, since that is done for modules made from
files. See [Errors](#errors).

To run the bytecode in a program which uses LuaJIT, pass it to `luaL_loadbufferx`
with the mode `"b"`, as `repl.c` does.

# Creating a module

```c
lp_module *new_mod_from_file(const char *filename);
lp_module *new_mod_from_stdin(void);
lp_module *new_mod_from_string(const char *src);
lp_module *new_mod_from_input(const char *src, size_t len, int type);
void delete_mod(lp_module *mod);
```

All of these return `NULL`, with `errno` set, if there is not enough memory.

**`new_mod_from_file`** also does if the file can't be opened.

**`new_mod_from_stdin`** reads from standard input, which `delete_mod` then closes.

**`new_mod_from_string`** takes a string ending with a NUL. It is not copied, so it
must stay valid until the module is deleted.

**`new_mod_from_input`** is for code typed at a prompt. It takes `len` bytes, which
should end with a newline and are not copied either. The type is one of:

| Type       | Meaning                                                      |
|:-----------|:-------------------------------------------------------------|
| `MOD_FILE` | A whole file, which may start with a `#!` line               |
| `MOD_STAT` | Statements                                                   |
| `MOD_EXP`  | A list of expressions, treated as if `return` came first     |

**`delete_mod`** frees the module, its tree and its error message. It does not free the
results of the parse functions.

# Parsing

## parse_mod

```c
int parse_mod(lp_module *mod, char out);
```

Parses the code and writes the result to standard output. Returns 0 on success.

| `out` | Output                                          |
|:------|:------------------------------------------------|
| `'l'` | Pretty printed code                             |
| `'s'` | S-expressions                                   |
| `'b'` | LuaJIT bytecode                                 |
| `'B'` | LuaJIT bytecode without debug information       |

## parse_mod_tree

```c
int parse_mod_tree(lp_module *mod);
```

Only parses the code, for use with [the syntax tree](#the-syntax-tree). Returns 0 on success.

## parse_mod_str

```c
char *parse_mod_str(lp_module *mod, int *err);
```

Returns the pretty printed code, to be freed by the caller, or `NULL` if there is an
error. If a string in the source contains NUL bytes then they are kept, so the result
may contain them too.

## parse_mod_bytecode

```c
char *parse_mod_bytecode(lp_module *mod, int strip, size_t *len, int *err);
```

Returns LuaJIT bytecode, to be freed by the caller, or `NULL` if there is an error. The
bytecode contains NULs, so use `*len` for its size. If `strip` is set then line numbers
and the names of variables are left out.

# Errors

For the last two functions `*err` is 0 on success and otherwise not. `parse_mod` and
`parse_mod_tree` return the same kind of value. These fields of the module then describe the error:

| Field                 | Contents                                              |
|:----------------------|:------------------------------------------------------|
| `err`                 | The message, or `NULL` if there was no error          |
| `err_line`, `err_col` | Its position, counted from 1                          |
| `incomplete`          | Set if the code is only wrong because it ends too soon |

The message includes the name of the source, the position and, if possible, the line of
code:

```
<string>:1:5: unexpected '=', expected an expression
  x = = 1
      ^
```

Columns count bytes, not characters.

Errors are also printed to standard error for modules made by `new_mod_from_file` and
`new_mod_from_stdin`. To prevent this set `mod->quiet = 1` before parsing. They are never
printed for the other two.

`incomplete` is what lets a prompt ask for another line rather than report an error. It
is set for code like `if x then`, and for a long string or comment which has not been
closed.

If memory runs out then that is reported as an error too. Should there not even be enough
for the message then `err` is `NULL`, so check the value returned rather than `err`.

# The syntax tree

After parsing, `mod->root` is the root of the tree. It belongs to the module, and is
`NULL` if there was a syntax error. If only compiling failed then the tree is still
there.

To use it without printing or compiling anything:

```c
if (parse_mod_tree(mod) == 0) {
  walk(mod->root);
}
```

## Nodes

Nodes are defined in `ast.h`. Which fields are used depends on `ntype`. The others
are zero.

| Field              | Valid for                | Contents                        |
|:-------------------|:-------------------------|:--------------------------------|
| `ntype`            | All                      | The kind of node                |
| `line`, `col`      | All                      | Position in the source          |
| `endline`          | All but lists, `LP_BOP`     | Its last line                   |
| `vec`, `sz`        | Nodes with children      | Array of children, and its size |
| `lnd`              | Lists                    | First item of a linked list     |
| `op`               | `LP_BOP`, `LP_UOP`             | The operator, such as `"+"`     |
| `val`, `len`       | `LP_NAME`, `LP_NUM`, `LP_STR`     | Text from the source            |
| `val`              | `LP_BOOL`, `LP_ELLI`, `LP_BRK`    | Fixed text, such as `"nil"`     |

The position is that of the operator for `LP_BOP`, of the arguments for a call, and of the
key for indexing. For anything else it is where the node starts.

The `val` of a `LP_STR` includes the quotes, with any escape sequences as they were
written.

## Kinds of node

Lists have their items in `lnd`:

| Kind    | Contents                                                       |
|:--------|:---------------------------------------------------------------|
| `LP_SLST`  | Statements. The root is one of these                           |
| `LP_ELST`  | Expressions, variables, names or table fields                  |
| `LP_FLST`  | The parts of a function's name, as in `a.b.c`                  |
| `LP_IFLST` | The `elseif` parts of an `if`                                  |

Statements have their children in `vec`:

| Kind             | Code                          | Children                        |
|:-----------------|:------------------------------|:--------------------------------|
| `LP_ASSN`           | `a, b = 1, 2`                 | variables, values               |
| `LP_LOCL`           | `local a`                     | names                           |
| `LP_LOCA`           | `local a = 1`                 | names, values                   |
| `LP_DO`             | `do ... end`                  | block                           |
| `LP_WHILE`          | `while c do ... end`          | condition, block                |
| `LP_REPEAT`         | `repeat ... until c`          | block, condition                |
| `LP_IF1`            | `if`                          | condition, block                |
| `LP_IF2`            | `if`, `else`                  | condition, block, else block    |
| `LP_IF3`            | `if`, `elseif`                | condition, block, `LP_IFLST`       |
| `LP_IF4`            | `if`, `elseif`, `else`        | condition, block, `LP_IFLST`, else block |
| `LP_ELIF`           | `elseif` part                 | condition, block                |
| `LP_FOR1`           | `for i = a, b`                | name, start, stop, block        |
| `LP_FOR2`           | `for i = a, b, c`             | name, start, stop, step, block  |
| `LP_FOR3`           | `for k, v in e`               | names, values, block            |
| `LP_FUNC`           | `function a.b()`              | `LP_FLST` or `LP_MEMB`, body          |
| `LP_LFUNC`          | `local function f()`          | name, body                      |
| `LP_MEMB`           | `a.b:c`, in a function's name | `LP_FLST`, name                    |
| `LP_GOTO`, `LP_LABL`   | `goto x`, `::x::`             | name                            |
| `LP_BRK`, `LP_RETN0`   | `break`, `return`             | none                            |
| `LP_RETN1`          | `return 1, 2`                 | values                          |

A call used as a statement is just an `LP_FC1` or `LP_FC2`.

Expressions:

| Kind             | Code                          | Children                        |
|:-----------------|:------------------------------|:--------------------------------|
| `LP_NAME`, `LP_NUM`, `LP_STR` | names, numbers, strings   | none                            |
| `LP_BOOL`           | `true`, `false`, `nil`        | none                            |
| `LP_ELLI`           | `...`                         | none                            |
| `LP_BOP`            | `a + b`                       | left, right                     |
| `LP_UOP`            | `not a`, `-a`, `#a`           | operand                         |
| `LP_BRAK`           | `(a)`                         | expression                      |
| `LP_FC1`            | `f(x)`, `a.b`, `a[b]`         | value, arguments or key         |
| `LP_FC2`            | `a:m(x)`                      | value, name, arguments          |
| `LP_KY1`, `LP_KY2`     | `[b]`, `.b`                   | expression or name              |
| `LP_ARG0`, `LP_ARG1`   | `()`, `(x, y)`                | none, or `LP_ELST`                 |
| `LP_FDEF`           | `function() ... end`          | body                            |
| `LP_FBOD1`          | body without parameters       | block                           |
| `LP_FBOD2`          | body with parameters          | parameters, block               |
| `LP_TBL0`, `LP_TBL1`   | `{}`, `{1, 2}`                | none, or `LP_ELST`                 |
| `LP_FLD1`, `LP_FLD2`   | `[k] = v`, `k = v`            | key, value                      |

Some points to watch for:

- `LP_FC1` is used for calls and for indexing. It is an index if its second child is a
  `LP_KY1` or `LP_KY2`.
- The arguments of a call may also be a `LP_STR`, `LP_TBL0` or `LP_TBL1`, for `f"x"` and `f{x}`.
- The parameters of an `LP_FBOD2` are an `LP_ELST`, whose last item may be an `LP_ELLI`, or for
  `function(...)` just an `LP_ELLI`.

## Long chains

Code like `a + b + c + ...` or `a.b.c...` can be thousands of items long if it was
generated by a program. Each operator, call or index is nested in the first child of the
next, so a recursive walk could overflow the stack. `left_chain` gives these nodes as an array instead:

```c
lp_node **chain;
int n = left_chain(node, &chain);     // node is an LP_BOP, LP_FC1 or LP_FC2
if (chain == NULL) { ... }            // Not enough memory
walk(chain[n-1]->vec[0]);             // The innermost value
for (int i = n-1; i >= 0; i--) {
  // Handle vec[1], and vec[2] for LP_FC2, of chain[i]
}
free(chain);
```

`pp_sexp.c` is a complete example of walking the tree.
