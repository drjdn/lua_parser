---
title: "Lua Parser: User Guide"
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

# Introduction

This project is a Lua 5.2 parser written in C. It provides two programs:

- `run` pretty prints Lua code, prints it as s-expressions, or compiles it to
  LuaJIT bytecode.
- `repl` is an interactive prompt which compiles each piece of code with this
  compiler and has LuaJIT run it.

The parser can also be used as a C library, which the *Library Guide*
(`library.md`) covers. The *Internals* document (`internals.md`) describes how
the code works.

# Building

## Requirements

| To build or run | You need |
|:----------------|:-----------------------------------------------|
| `run`           | A C compiler, make, flex and bison             |
| `repl`          | Also pkg-config, and the development files for LuaJIT 2.1 and readline |
| The tests       | Also the `luajit` program                      |
| The documents   | pandoc, and LaTeX for the PDFs                 |

The grammar uses custom error messages (`parse.error custom`), which need bison 3.6 or
later. It has been tested with bison 3.8.2.

## Make targets

| Target           | Result                                               |
|:-----------------|:-----------------------------------------------------|
| `make`           | Builds `run`                                         |
| `make repl`      | Builds `repl`                                        |
| `make shared`    | Builds the library `liblparser.so`                   |
| `make test`      | Tests the printer, the compiler and the C interface  |
| `make fuzz`      | Tests the printer and compiler with random programs  |
| `make test-repl` | Tests the REPL and tab completion                    |
| `make bench`     | Compares speed with LuaJIT, adding to `bench.csv`    |
| `make docs`      | Converts the documents in `docs` to PDF and HTML     |
| `make leak`      | Runs the pretty printer under valgrind               |
| `make debug`     | Runs the pretty printer under gdb                    |
| `make clean`     | Removes everything built, but keeps `bench.csv`      |

The default flags include `-march=native`, so the programs may not run on an older
processor than the one they were built on. To build for other machines, override
the flags:

```bash
make CFLAGS="-Wall -O2 -fPIC"
```

# The run program

```
run -lua|-sexp|-bc|-bcs [file]
```

| Option  | Output                                                        |
|:--------|:--------------------------------------------------------------|
| `-lua`  | Pretty printed Lua code                                       |
| `-sexp` | The syntax tree, as s-expressions                             |
| `-bc`   | LuaJIT bytecode, with line numbers and variable names         |
| `-bcs`  | LuaJIT bytecode without them                                  |

If no file is given the code is read from standard input. Results go to standard
output and errors to standard error. The exit status is 0 on success and 1 if
the options are wrong, the file can't be read, or the code has an error.

## Pretty printing

Given this file:

```lua
#!/usr/bin/env luajit
-- Area of some shapes
local shapes={{w=2,h=3},{w=4,h=5}} -- sizes
function area(s) return s.w*s.h end
local t = { 1, -- one
2; x = "y" }
a = b; (f or g)(1)
```

`./run -lua` prints:

```lua
#!/usr/bin/env luajit
-- Area of some shapes
local shapes = {{w = 2, h = 3}, {w = 4, h = 5}} -- sizes
function area(s)
   return s.w * s.h
end
local t = {
   1, -- one
   2,
   x = "y"
}
a = b;
(f or g)(1)
```

The layout follows these rules:

- Blocks are indented by three spaces, with one statement per line.
- Comments are kept, as is a `#!` line at the start of the file.
- Blank lines between statements are kept, with several in a row becoming one. Those at
  the start or end of a block are removed.
- A table is printed on one line if it fits in 80 columns, and has no comments or
  functions with code inside of it. Otherwise each field has a line of its own, or for a list of
  numbers, strings or names as many as fit. Blank lines are kept between fields which
  have their own lines.
- Nothing else is split, so other lines may be longer than 80 columns.
- An empty block goes on one line, as in `function f() end`.
- Semicolons are removed, except where the next statement starts with a bracket.
  Without one the two lines would be read as a single call. In tables they become
  commas.
- Numbers and strings are printed exactly as they were written.

The output is not written back to the file. To replace a file, go through a
temporary one, so that the original is safe if there is an error:

```bash
./run -lua file.lua >file.tmp && mv file.tmp file.lua
```

## S-expressions

This prints the structure of the code, which is useful for debugging or as input for
other tools. Comments are left out.

```bash
$ echo 'obj:m("s", -a + 2 * b)' | ./run -sexp
(fcall (: obj m) (args "s" (+ (- a) (* 2 b))))
```

Some of the forms used are:

| Lua                      | S-expression                              |
|:-------------------------|:------------------------------------------|
| `local a, b = 1`         | `(local (= a b 1))`                       |
| `x.y`                    | `(fcall x (key y))`                       |
| `(e)`                    | `(bracket e)`                             |
| `{1, x = 2}`             | `(table 1 (field x 2))`                   |
| `function f(s) ... end`  | `(func f (fbody (fargs s)...))`           |
| `while c do ... end`     | `(while c ...)`                           |
| `::done::`               | `(label done)`                            |

Indexing is printed as `fcall` with a `key`, since the tree uses the same kind of
node for it as for calls.

## Compiling to bytecode

```bash
$ ./run -bc file.lua >file.raw
$ luajit file.raw
```

LuaJIT is only needed to run the result, not to compile it. To see the instructions
use `luajit -bl file.raw`.

The bytecode is for LuaJIT 2.1 on 64 bit little endian machines (x64 and arm64) with
its default settings, `LJ_GC64`.

With `-bc` errors at run time include line numbers and the names of variables. With
`-bcs` the file is smaller, but errors don't say where they are from.

**Only load bytecode which you trust.** LuaJIT does not check it, so bad bytecode
can crash the program or worse.

### Differences from LuaJIT

Lua 5.2 syntax which LuaJIT itself rejects can be compiled, such as a `break` in the
middle of a block:

```lua
for i = 1, 3 do
   if i == 2 then break; print(i) end
end
```

LuaJIT's own numbers are accepted, by the printer as well: 64 bit integers (`1LL`, `0xffULL`),
imaginary numbers (`2i`) and binary (`0b101`). Bytecode with the first two loads LuaJIT's FFI
library.

The library and behaviour of the code are still those of LuaJIT. In particular `_ENV`
is just a name, with no special meaning.

### Limits

The compiler reports an error if code goes over one of these:

| Limit                                        | Value |
|:---------------------------------------------|------:|
| Local variables active at once in a function | 200   |
| Upvalues of a function                       | 60    |
| Registers used by a function                 | 250   |
| Nesting of expressions and statements        | 1000  |

A function can also have at most about 65,000 constants, and a jump can cross at most
about 32,000 instructions. Only generated code is likely to reach these.

# Error messages

Errors give the file, line and column, then the line of code with a caret under the
problem:

```
test.lua:1:5: unexpected '=', expected an expression
  x = = 1
      ^
```

If something was not closed then the message says what, and where it began:

```
test.lua:4:4: unexpected end of file, expected 'end' to close 'if' at line 1
```

Common mistakes have hints:

| Code                | Message                                                    |
|:--------------------|:-----------------------------------------------------------|
| `if x = 1 then end` | `unexpected '=', expected 'then' (use '==' to compare)`    |
| `if a != b then end`| `unexpected '!=' (use '~=')`                               |
| `end`               | `unexpected 'end', there is no block to close`             |
| `x = 12ab`          | `malformed number '12ab'`                                  |

Only the first error is reported. When reading from a pipe the line of code is not
shown, as it can't be read a second time.

Some errors are only found when compiling, so `-lua` and `-sexp` accept code with
these problems:

- a `goto` without a matching label, or a duplicate label
- a `break` outside of a loop
- `...` outside of a vararg function
- an invalid escape sequence in a string, such as `"\q"`
- a `1LL`, `1ULL` or `0b1` number which doesn't fit in 64 bits

To check a file completely without keeping the result:

```bash
./run -bc file.lua >/dev/null
```

# The REPL

```
$ make repl
$ ./repl
> t = {name = "x", size = 3}
> t.size * 2
6
> for i = 1, 2 do
>> print(i)
>> end
1
2
```

The input is treated as an expression if possible, and its values are printed.
Otherwise it is run as statements. Code which isn't finished continues on the next
line, after a `>>` prompt.

Local variables only last until the end of the piece of code they are in. Use global
variables to keep values, or put the code in a `do ... end` block.

## How values are shown

Strings are quoted, and tables are shown with their contents. If a table doesn't fit
on a line it is split over several, with its fields sorted.

- Nested tables are shown to 4 levels, then as `{...}`.
- The first 100 items of a table, and 100 of its other fields, are shown.
- A table which contains itself is shown as `<cycle>`.
- A table with a `__tostring` metamethod is shown using that.

Use `print` to see a string without quotes.

## Keys

| Key    | Action                                                            |
|:-------|:------------------------------------------------------------------|
| Tab    | Complete a name                                                   |
| Up     | Go back through the history, which keeps multiple lines together  |
| Ctrl-C | Cancel what has been typed, or interrupt running code             |
| Ctrl-D | Exit                                                              |

Loops compiled by the JIT can't be interrupted by the first Ctrl-C. A second one ends
the program.

The history is not saved when the program ends.

## Tab completion

| After            | Tab offers                                                   |
|:-----------------|:-------------------------------------------------------------|
| The start of a name | Keywords, global variables and names in unfinished code   |
| `string.fo`      | Fields of the table                                          |
| `obj:`           | Only the fields which are functions                          |
| `a[`             | The keys of the table                                        |
| `a["x`           | The string keys which start with `x`                         |
| A quote          | The names of files                                           |

No code is run in order to do this, so the result of a call can't be completed. Tables
used as `__index` are followed, but functions are not.

## Scripts

If the input isn't a terminal there are no prompts, but the values of expressions are
still printed:

```bash
$ echo '1 + 1, "a"' | ./repl
2	"a"
```

# Color

The REPL and the tests use color if their output is a terminal. Two environment
variables change this:

- `NO_COLOR`, if set, turns color off.
- `CLICOLOR_FORCE`, if set, always uses color.

`NO_COLOR` wins if both are set.

# Benchmarks

`make bench` compares this compiler with LuaJIT's own, measuring:

- the speed of the generated code, with and without the JIT
- the time taken to compile, and the size of the bytecode
- the time the REPL takes for each line

Results are ratios to those of LuaJIT, so lower is better. Each run is added to
`bench.csv` and compared with the one before, and changes of more than 5% are pointed
out. Timings vary, so repeat a run before trusting a small change, and leave the
machine otherwise idle.
