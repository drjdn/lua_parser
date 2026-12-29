CC = gcc
CFLAGS = -Wall -O2 -march=native -flto=auto -fPIC
# Track which headers each object uses
CPPFLAGS = -MMD -MP
# For debugging
#CFLAGS = -fPIC -Wall -ggdb
OBJ = parser.o scan.o scan_utils.o number.o ast.o arena.o pp_lua.o pp_sexp.o pp.o driver.o errors.o comments.o bytecode.o bcemit.o

# Only the REPL needs these
REPL_CFLAGS = $(shell pkg-config --cflags luajit)
REPL_LIBS = $(shell pkg-config --libs luajit) -lreadline

run: $(OBJ) main.o
	$(CC) $(CFLAGS) $(OPT) -o $@ $+ -lm

main.o: main.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
# Replace the line above to test the scanner
#$(CC) $(CPPFLAGS) $(CFLAGS) -DYYLEX -c -o $@ $<

repl: $(OBJ) complete.o repl.o
	$(CC) $(CFLAGS) $(OPT) -o $@ $+ $(REPL_LIBS) -lm

repl.o complete.o: %.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(REPL_CFLAGS) -c -o $@ $<

repl.o: show.inc

check/api check/complete check/memory: check/report.h color.h

# The parts of the compiler which depend on LuaJIT's bytecode
bcgen: bcgen.c
	$(CC) -Wall -O2 -o $@ $<

bcdef.h: bytecode.spec bcgen
	./bcgen def bytecode.spec >$@.tmp && mv $@.tmp $@

bcemit.h: bytecode.spec bcgen
	./bcgen head bytecode.spec >$@.tmp && mv $@.tmp $@

bcemit.c: bytecode.spec bcgen
	./bcgen code bytecode.spec >$@.tmp && mv $@.tmp $@

bytecode.o bcemit.o: bcdef.h bcemit.h

# Update the tables in the document from the spec
docs/bytecode.md: bytecode.spec bcgen
	./bcgen doc bytecode.spec $@ >$@.tmp && mv $@.tmp $@

# Compare the spec with the LuaJIT which is installed
check-spec: bcgen
	mkdir -p check/out
	./bcgen lua bytecode.spec >check/out/spec.lua
	luajit check/spec.lua check/out/spec.lua

# As a C string
show.inc: lua/show.lua
	sed 's/\\/\\\\/g; s/"/\\"/g; s/^/"/; s/$$/\\n"/' $< >$@

# These must be generated before anything is compiled
$(OBJ) main.o repl.o complete.o: | parser.c scan.c

shared: $(OBJ)
	$(CC) $(CFLAGS) -shared -o liblparser.so $+ -lm

debug: run
	gdb --args ./run -lua ./tests/fib2.lua

leak: run
	valgrind --leak-check=full ./run -lua ./tests/fib2.lua

check/api: check/api.c $(OBJ)
	$(CC) $(CFLAGS) -I. -o $@ $(filter-out %.h,$+) -lm

# Makes these fail on purpose
WRAP = -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc

check/memory: check/memory.c $(OBJ)
	$(CC) $(CFLAGS) -I. $(WRAP) -o $@ $(filter-out %.h,$+) -lm

test: run check/api check/memory check-spec docs/bytecode.md
	./check/api
	./check/memory
	luajit check/roundtrip.lua ./run tests/*.lua
	luajit check/bytecode.lua ./run tests/*.lua

# Random programs.  A SEED makes it repeatable
TIME = 60
SEED =
fuzz: run
	luajit check/fuzz.lua ./run $(TIME) "$(SEED)" tests/*.lua

check/complete: check/complete.c complete.o $(OBJ)
	$(CC) $(CFLAGS) $(REPL_CFLAGS) -I. -o $@ $(filter-out %.h,$+) $(REPL_LIBS) -lm

test-repl: repl check/complete
	./check/complete
	luajit check/repl.lua ./repl

# Needs pandoc, and LaTeX for the PDFs
DOCS = $(wildcard docs/*.md)
docs: $(DOCS:.md=.pdf) $(DOCS:.md=.html)

docs/%.pdf: docs/%.md
	pandoc -o $@ $<

# Unlike for PDF, the settings in the files don't turn on these options
docs/%.html: docs/%.md
	pandoc -s --toc --number-sections -o $@ $<

# The history is kept by "make clean"
bench: run repl
	luajit lua/bench.lua ./run ./repl bench.csv

clean:
	$(RM) -r run repl bcgen bcdef.h bcemit.[ch] check/api check/complete check/memory check/out check/bench *.o *.d *.so parser.[ch] scan.[ch] show.inc docs/*.pdf docs/*.html

.PHONY: shared debug leak test fuzz check-spec test-repl docs bench clean

parser.c: parser.y scan.c
	bison -o parser.c --defines=parser.h --debug parser.y

scan.c: scan.l
	flex --header-file=scan.h --outfile=scan.c scan.l

-include $(OBJ:.o=.d) main.d repl.d complete.d
