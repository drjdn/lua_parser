Lua 5.2 Parser, Pretty Printer and Bytecode Compiler
====================================================

This repository contains a reentrant [lua](https://www.lua.org) 5.2 parser and
pretty printer implemented in C.  It has been reasonably well tested and any
code parsed and pretty printed should execute correctly.  If not please submit
an issue.

Comments and blank lines between statements are kept, along with a `#!` line at the
start of a file.  A table with comments inside of it, or which doesn't fit on a line, is
split over several.  Comments are left out when printing s-expressions.

LuaJIT's extra numbers can be used too: `1LL`, `1ULL`, `2i` and `0b101`.

Requirements
------------

The code requires a C compiler, make, flex and bison.  These should be readily
available on any POSIX system.  The bison based parser requires the push parser
functionality and custom error messages, which means version 3.6 or greater.

Building
--------

Build by changing into the repo directory and running make:

```bash
$ cd lua_parser
$ make
```
and to test:

```bash
$ make test
```
This pretty prints each program in `tests`, checks that its bytecode is unchanged
and runs the result.  It also checks a number of smaller cases, listed in
`check/roundtrip.lua`, and the C interface, including what it does if memory runs out.  The pretty printed programs are left
in `check/out`.  The bytecode compiler is tested in the same way, by
`check/bytecode.lua`, which compares its results with those of LuaJIT.  The description
of LuaJIT's bytecode which it is generated from is compared with the installed version.

To test with random programs as well, for a minute, use `make fuzz`.

In order for the tests to run you will need to install
[luajit](https://luajit.org/).

Documentation
-------------

There is a user guide, a guide to the C library, a description of the internals and one
of LuaJIT's bytecode in `docs`.  To convert these to PDF and HTML, which needs [pandoc](https://pandoc.org/) and
LaTeX:

```bash
$ make docs
```

Usage
-----

```bash
$ ./run -lua file.lua            # Pretty print
$ ./run -sexp file.lua           # Print s-expressions
$ ./run -bc file.lua >file.raw   # Compile to LuaJIT bytecode
$ luajit file.raw
```
The bytecode includes line numbers and the names of variables, for use in error
messages.  Use `-bcs` to leave these out.

The code is compiled without the help of LuaJIT, which is only needed to run it.
The bytecode is for LuaJIT 2.1 on 64 bit little endian machines, that is x64 and
arm64, with its default settings (`LJ_GC64`).  Lua 5.2 syntax which LuaJIT does not
accept, such as a `break` in the middle of a block, can be compiled too, but the
library and the behaviour of the code are those of LuaJIT.  So `_ENV`, for example,
is just a name.  As with LuaJIT, only load bytecode which you trust.

What the compiler knows about the bytecode is in `bytecode.spec`, from which that part of
it is generated.  If a new version of LuaJIT changes the bytecode, `make check-spec` shows
the differences.

REPL
----

```bash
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
This is an interactive prompt which compiles each piece of code to bytecode and has
LuaJIT run it.  It needs the development files for LuaJIT 2.1 and
[readline](https://tiswww.case.edu/php/chet/readline/rltop.html), which nothing else
here does, along with `pkg-config`.  To test it use `make test-repl`.

The values of expressions are printed, including the contents of tables:

```
> {1, 2, name = "x", sub = {ok = true}}
{1, 2, name = "x", sub = {ok = true}}
```
Tables which don't fit on a line are split over several, with their fields sorted.
Only the first 100 items of large tables and 4 levels of nested ones are shown.  Use
`print` to see a string without quotes.

Results, errors and the prompt are in color if the output is a terminal, as is the
output of the tests.  Set `NO_COLOR` to turn this off, or `CLICOLOR_FORCE` to always
use it.

Code which isn't finished continues on the next line.  Local variables only last until
the end of the piece of code they are in, as in the standard `lua` program.

Tab completes keywords, global variables, names used earlier in unfinished code, and
fields such as `string.fo` or `a.b[1].c`.  After `a[` it lists the keys of the table,
and `a["x` completes them.  After a `:` only functions are offered.
No code is run to do this, so the results of calls can't be completed.  Inside of
quotes it completes the names of files.

Ctrl-C cancels what has been typed, or interrupts running code.  As with `luajit`,
loops compiled by the JIT can't be interrupted, and a second Ctrl-C ends the program.
Ctrl-D exits.  If the input isn't a terminal then there are no prompts.

Benchmarks
----------

```bash
$ make bench
```
This compares the speed of the generated code, with and without the JIT, with that of
the same programs compiled by LuaJIT.  It also compares the time taken to compile, the
size of the bytecode and the time the REPL takes for each line.  Results are given as
ratios to those of LuaJIT, so lower is better.

Each run is added to `bench.csv` and compared with the one before, pointing out changes
of more than 5%.  Timings vary, so run it again before trusting a small change, and
don't use the machine for anything else at the same time.

Errors
------

Errors give the file, line and column, and what is still open if something was
not closed:

```
test.lua:4:4: unexpected end of file, expected 'end' to close 'if' at line 1
  end
     ^
```
When using the library to parse a string nothing is printed.  The message can be
found in the `err` field of the module instead.

License
-------

[MIT](https://github.com/drjdn/lua_parser/blob/master/LICENSE.md)
