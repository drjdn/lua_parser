# The bytecode of LuaJIT 2.1, and how the compiler uses it.
#
# bcgen reads this file and writes the parts of the compiler which depend on LuaJIT:
#
#   bcdef.h    the constants
#   bcemit.c   functions to choose and encode instructions, and to write the file format
#   bcemit.h   the declarations of these
#
# along with the tables in docs/bytecode.md.  If LuaJIT's bytecode changes then change
# this file, and run "make check-spec" to compare it with the LuaJIT which is installed.
#
# Each line starts with one of these words.  Text after a "|" is for the documentation.
#
#   group ID | TITLE                    The table which what follows is listed in
#   field NAME SHIFT BITS               Part of an instruction
#   mode NAME KIND RANGE                A type of operand
#   meta NAME ...                       Metamethods, in LuaJIT's order
#   const NAME VALUE                    A number for the compiler to use
#   op NAME A B CD META                 An instruction, numbered in order
#   rule NAME(PARAMETERS) = OP OPERANDS How to generate something
#   record NAME(PARAMETERS)             Part of the file format
#
# Lines starting with "#" are comments.

# ---- Instructions

# An instruction is 32 bits.  It has either B and C, or D
field op  0  8
field a   8  8
field c  16  8
field b  24  8
field d  16 16

# Types of operands, in LuaJIT's order.  KIND is what a rule may use for the operand:
# a parameter with a kind has to match, and any other parameter can go anywhere
group modes | Operand types
mode -     -    unsigned | Not used
mode dst   reg  unsigned | Register which is written to
mode base  reg  unsigned | First of several registers, which are read or written
mode var   reg  unsigned | Register which is read
mode rbase reg  unsigned | First of several registers, which are only read
mode uv    uv   unsigned | Number of an upvalue
mode lit   int  unsigned | Number
mode lits  int  signed   | Signed number
mode pri   pri  unsigned | `nil`, `false` or `true`: 0, 1 or 2
mode num   num  unsigned | Index of a number constant
mode str   str  unsigned | Index of a string constant
mode tab   tab  unsigned | Index of a table constant
mode func  func unsigned | Index of a function prototype
mode jump  jump jump     | Where to jump to, relative to the next instruction, plus 0x8000
mode cdata cdat unsigned | Index of an FFI constant

meta index newindex gc mode eq len lt le concat call add sub mul div mod pow unm

# The order matters, as it gives the numbers of the instructions.
#
#  NAME    A     B     C/D   Metamethod
group compare | Comparisons
op ISLT    var   -     var   lt     | Jump if A < D
op ISGE    var   -     var   lt     | Jump if not (A < D)
op ISLE    var   -     var   le     | Jump if A <= D
op ISGT    var   -     var   le     | Jump if not (A <= D)
op ISEQV   var   -     var   eq     | Jump if A == D
op ISNEV   var   -     var   eq     | Jump if A ~= D
op ISEQS   var   -     str   eq     | Jump if A == D
op ISNES   var   -     str   eq     | Jump if A ~= D
op ISEQN   var   -     num   eq     | Jump if A == D
op ISNEN   var   -     num   eq     | Jump if A ~= D
op ISEQP   var   -     pri   eq     | Jump if A == D
op ISNEP   var   -     pri   eq     | Jump if A ~= D

group test | Tests and type checks
op ISTC    dst   -     var   -      | If D is true then copy it to A and jump
op ISFC    dst   -     var   -      | If D is false then copy it to A and jump
op IST     -     -     var   -      | Jump if D is true
op ISF     -     -     var   -      | Jump if D is false
op ISTYPE  var   -     lit   -      | Check that A has type D. Only in LuaJIT's own library
op ISNUM   var   -     lit   -      | Check that A is a number. Only in LuaJIT's own library

group unary | Moves and unary operators
op MOV     dst   -     var   -      | A = D
op NOT     dst   -     var   -      | A = not D
op UNM     dst   -     var   unm    | A = -D
op LEN     dst   -     var   len    | A = #D

group binary | Binary operators
op ADDVN   dst   var   num   add    | A = B + C
op SUBVN   dst   var   num   sub    | A = B - C
op MULVN   dst   var   num   mul    | A = B * C
op DIVVN   dst   var   num   div    | A = B / C
op MODVN   dst   var   num   mod    | A = B % C
op ADDNV   dst   var   num   add    | A = C + B
op SUBNV   dst   var   num   sub    | A = C - B
op MULNV   dst   var   num   mul    | A = C * B
op DIVNV   dst   var   num   div    | A = C / B
op MODNV   dst   var   num   mod    | A = C % B
op ADDVV   dst   var   var   add    | A = B + C
op SUBVV   dst   var   var   sub    | A = B - C
op MULVV   dst   var   var   mul    | A = B * C
op DIVVV   dst   var   var   div    | A = B / C
op MODVV   dst   var   var   mod    | A = B % C
op POW     dst   var   var   pow    | A = B ^ C
op CAT     dst   rbase rbase concat | A = B .. (B+1) .. ... .. C

group constant | Constants
op KSTR    dst   -     str   -      | A = D
op KCDATA  dst   -     cdata -      | A = D, for literals such as `1LL`
op KSHORT  dst   -     lits  -      | A = D
op KNUM    dst   -     num   -      | A = D
op KPRI    dst   -     pri   -      | A = D
op KNIL    base  -     base  -      | A, A+1, ..., D = nil

group upvalue | Upvalues and closures
op UGET    dst   -     uv    -      | A = D
op USETV   uv    -     var   -      | A = D
op USETS   uv    -     str   -      | A = D
op USETN   uv    -     num   -      | A = D
op USETP   uv    -     pri   -      | A = D
op UCLO    rbase -     jump  -      | Close the upvalues for registers from A on, and jump
op FNEW    dst   -     func  gc     | A = new closure of D

group table | Tables
op TNEW    dst   -     lit   gc     | A = new table, with its size given by D
op TDUP    dst   -     tab   gc     | A = copy of D
op GGET    dst   -     str   index  | A = \_G[D]
op GSET    var   -     str   newindex | \_G[D] = A
op TGETV   dst   var   var   index  | A = B[C]
op TGETS   dst   var   str   index  | A = B[C]
op TGETB   dst   var   lit   index  | A = B[C]
op TGETR   dst   var   var   index  | A = B[C], without metamethods. Only in LuaJIT's own library
op TSETV   var   var   var   newindex | B[C] = A
op TSETS   var   var   str   newindex | B[C] = A
op TSETB   var   var   lit   newindex | B[C] = A
op TSETM   base  -     num   newindex | (A-1)[D], (A-1)[D+1], ... = A, A+1, ..., for MULTRES values
op TSETR   var   var   var   newindex | B[C] = A, without metamethods. Only in LuaJIT's own library

group call | Calls, varargs and iterators
op CALLM   base  lit   lit   call   | A, ..., A+B-2 = A(A+2, ..., A+C+1, and MULTRES more)
op CALL    base  lit   lit   call   | A, ..., A+B-2 = A(A+2, ..., A+C)
op CALLMT  base  -     lit   call   | return A(A+2, ..., A+D+1, and MULTRES more)
op CALLT   base  -     lit   call   | return A(A+2, ..., A+D)
op ITERC   base  lit   lit   call   | A, ..., A+B-2 = (A-3)(A-2, A-1)
op ITERN   base  lit   lit   call   | As for ITERC, if A-3 is `next`
op VARG    base  lit   lit   -      | A, ..., A+B-2 = ...
op ISNEXT  base  -     jump  -      | Check that A-3 is `next`, for ITERN, and jump

group return | Returns
op RETM    base  -     lit   -      | return A, ..., A+D-1, and MULTRES more
op RET     rbase -     lit   -      | return A, ..., A+D-2
op RET0    rbase -     lit   -      | return
op RET1    rbase -     lit   -      | return A

group loop | Loops and jumps
op FORI    base  -     jump  -      | Start a numeric `for`, or jump if it has no iterations
op JFORI   base  -     jump  -      | FORI, for a loop which has been compiled
op FORL    base  -     jump  -      | Next iteration of a numeric `for`: jump unless it is done
op IFORL   base  -     jump  -      | FORL, always interpreted
op JFORL   base  -     lit   -      | FORL, run trace D
op ITERL   base  -     jump  -      | Next iteration of a generic `for`: jump unless A is nil
op IITERL  base  -     jump  -      | ITERL, always interpreted
op JITERL  base  -     lit   -      | ITERL, run trace D
op LOOP    rbase -     jump  -      | Start of any other loop. D is its end, but this doesn't jump
op ILOOP   rbase -     jump  -      | LOOP, always interpreted
op JLOOP   rbase -     lit   -      | LOOP, run trace D
op JMP     rbase -     jump  -      | Jump. Registers from A on are not in use

group header | Function headers
op FUNCF   rbase -     -     -      | Start of a function with fixed arguments
op IFUNCF  rbase -     -     -      | FUNCF, always interpreted
op JFUNCF  rbase -     lit   -      | FUNCF, run trace D
op FUNCV   rbase -     -     -      | Start of a vararg function
op IFUNCV  rbase -     -     -      | FUNCV, always interpreted
op JFUNCV  rbase -     lit   -      | FUNCV, run trace D
op FUNCC   rbase -     -     -      | Start of a C function
op FUNCCW  rbase -     -     -      | Start of a C function which is called through a wrapper

# ---- Limits and other numbers

group limits | Limits
const MAX_SLOTS     250   | Registers of a function
const MAX_LOCALS    200   | Local variables of a function
const MAX_UPVALS    60    | Upvalues of a function
const MAX_CONST     65535 | Largest index of a constant
const MAX_NEXT_VARS 5     | Variables of a loop which uses ITERN

group layout | Registers and operands
const FRAME         2     | Registers from a function to its first argument
const JUMP_BIAS     0x8000 | Added to the distance of a jump
const NIL           0     | Values of a `pri` operand
const FALSE         1     | 
const TRUE          2     | 
const TNEW_MIN      3     | Smallest array part for TNEW to ask for, if there is one
const TNEW_MAX      0x7FF | Largest array part for TNEW to ask for
const TNEW_MAX_BITS 26    | Largest hash part, as a power of 2
const TSETM_BIAS    4503599627370496.0 | 2^52, added to the first index of TSETM

# ---- Generating instructions

# Each rule gives a function, bc_NAME, which appends an instruction.  If there are several
# rules of the same name then the first which matches is used.  Parameters are:
#
#   NAME        A number, such as a register
#   NAME:KIND   An operand of that kind, which also has to fit in the instruction
#   A constant  Which must be equal
#
# The operands are those the instruction has, in the order A, B, C or A, D, as expressions
# in C.  Parameters with a kind have to be used as they are.  When there are any of these
# there is also a function bc_can_NAME, which takes everything other than plain numbers and
# says if a rule matches.  Otherwise the compiler has to put the value in a register.
#
# A jump goes to the instruction "to", or is filled in later if that is NOWHERE.

rule move(dst, src)                   = MOV    dst, src
rule load(dst, x:pri)                 = KPRI   dst, x
rule load(dst, x:int)                 = KSHORT dst, x
rule load(dst, x:num)                 = KNUM   dst, x
rule load(dst, x:str)                 = KSTR   dst, x
rule load(dst, x:cdat)                = KCDATA dst, x
rule load_nils(first, last)           = KNIL   first, last

rule unary('n', dst, src)             = NOT    dst, src
rule unary('-', dst, src)             = UNM    dst, src
rule unary('#', dst, src)             = LEN    dst, src

rule arith(ADD, dst, x:reg, y:num)    = ADDVN  dst, x, y
rule arith(SUB, dst, x:reg, y:num)    = SUBVN  dst, x, y
rule arith(MUL, dst, x:reg, y:num)    = MULVN  dst, x, y
rule arith(DIV, dst, x:reg, y:num)    = DIVVN  dst, x, y
rule arith(MOD, dst, x:reg, y:num)    = MODVN  dst, x, y
rule arith(ADD, dst, x:num, y:reg)    = ADDNV  dst, y, x
rule arith(SUB, dst, x:num, y:reg)    = SUBNV  dst, y, x
rule arith(MUL, dst, x:num, y:reg)    = MULNV  dst, y, x
rule arith(DIV, dst, x:num, y:reg)    = DIVNV  dst, y, x
rule arith(MOD, dst, x:num, y:reg)    = MODNV  dst, y, x
rule arith(ADD, dst, x:reg, y:reg)    = ADDVV  dst, x, y
rule arith(SUB, dst, x:reg, y:reg)    = SUBVV  dst, x, y
rule arith(MUL, dst, x:reg, y:reg)    = MULVV  dst, x, y
rule arith(DIV, dst, x:reg, y:reg)    = DIVVV  dst, x, y
rule arith(MOD, dst, x:reg, y:reg)    = MODVV  dst, x, y
rule arith(POWER, dst, x:reg, y:reg)  = POW    dst, x, y
rule concat(dst, first, last)         = CAT    dst, first, last

# A comparison is followed by a jump, which is taken if the result is the second parameter.
# The opposite of a < b is not a >= b, because of NaN
rule compare(LT, 1, x:reg, y:reg)     = ISLT   x, y
rule compare(LT, 0, x:reg, y:reg)     = ISGE   x, y
rule compare(LE, 1, x:reg, y:reg)     = ISLE   x, y
rule compare(LE, 0, x:reg, y:reg)     = ISGT   x, y
rule compare(GT, 1, x:reg, y:reg)     = ISLT   y, x
rule compare(GT, 0, x:reg, y:reg)     = ISGE   y, x
rule compare(GE, 1, x:reg, y:reg)     = ISLE   y, x
rule compare(GE, 0, x:reg, y:reg)     = ISGT   y, x
rule compare(EQ, 1, x:reg, y:reg)     = ISEQV  x, y
rule compare(EQ, 1, x:reg, y:str)     = ISEQS  x, y
rule compare(EQ, 1, x:reg, y:num)     = ISEQN  x, y
rule compare(EQ, 1, x:reg, y:pri)     = ISEQP  x, y
rule compare(EQ, 0, x:reg, y:reg)     = ISNEV  x, y
rule compare(EQ, 0, x:reg, y:str)     = ISNES  x, y
rule compare(EQ, 0, x:reg, y:num)     = ISNEN  x, y
rule compare(EQ, 0, x:reg, y:pri)     = ISNEP  x, y

rule test(1, src)                     = IST    src
rule test(0, src)                     = ISF    src
rule test_copy(1, dst, src)           = ISTC   dst, src
rule test_copy(0, dst, src)           = ISFC   dst, src

rule get_upval(dst, up)               = UGET   dst, up
rule set_upval(up, x:reg)             = USETV  up, x
rule set_upval(up, x:str)             = USETS  up, x
rule set_upval(up, x:num)             = USETN  up, x
rule set_upval(up, x:pri)             = USETP  up, x
rule closure(dst, k)                  = FNEW   dst, k

rule new_table(dst, narr, hbits)      = TNEW   dst, narr | hbits << 11
rule copy_table(dst, k)               = TDUP   dst, k
rule get_global(dst, name)            = GGET   dst, name
rule set_global(name, src)            = GSET   src, name
rule get_index(dst, obj, key:reg)     = TGETV  dst, obj, key
rule get_index(dst, obj, key:str)     = TGETS  dst, obj, key
rule get_index(dst, obj, key:int)     = TGETB  dst, obj, key
rule set_index(obj, key:reg, src)     = TSETV  src, obj, key
rule set_index(obj, key:str, src)     = TSETS  src, obj, key
rule set_index(obj, key:int, src)     = TSETB  src, obj, key
rule set_multi(first, idx)            = TSETM  first, idx

# The first parameter is whether the last value is a call or "...", with all of its results
# used.  These aren't in nargs or n.  nres is MULTI, which is -1, to keep all results
rule call(0, base, nargs, nres)       = CALL   base, nres+1, nargs+1
rule call(1, base, nargs, nres)       = CALLM  base, nres+1, nargs
rule tail_call(0, base, nargs)        = CALLT  base, nargs+1
rule tail_call(1, base, nargs)        = CALLMT base, nargs
rule vararg(dst, nparams, nres)       = VARG   dst, nres+1, nparams
rule return(0, first, n)              = RET    first, n+1
rule return(1, first, n)              = RETM   first, n
rule return_none()                    = RET0   0, 1
rule return_one(src)                  = RET1   src, 2

# In these free is the first register which is not in use after the jump
rule jump(free, to)                   = JMP    free, to
rule close(first, to)                 = UCLO   first, to
rule loop(free, to)                   = LOOP   free, to
rule for_start(base, to)              = FORI   base, to
rule for_next(base, to)               = FORL   base, to

# The first parameter is whether the loop seems to use next
rule iter_start(0, base, to)          = JMP    base, to
rule iter_start(1, base, to)          = ISNEXT base, to
rule iter_call(0, base, nres)         = ITERC  base, nres+1, 3
rule iter_call(1, base, nres)         = ITERN  base, nres+1, 3
rule iter_next(base, to)              = ITERL  base, to

# ---- File format

group dump | File header
const DUMP_VERSION  2     | Version of the format
const DUMP_BE       0x01  | Flag: big endian
const DUMP_STRIP    0x02  | Flag: no debug information
const DUMP_FFI      0x04  | Flag: needs the FFI
const DUMP_FR2      0x08  | Flag: frames use two registers, for `LJ_GC64`

group proto | Functions
const PROTO_CHILD   0x01  | Flag: contains other functions
const PROTO_VARARG  0x02  | Flag: is a vararg function
const PROTO_FFI     0x04  | Flag: has FFI constants
const UV_LOCAL      0x8000 | Upvalue is a register of the enclosing function, not one of its upvalues
const UV_IMMUTABLE  0x4000 | Upvalue is never assigned to. Only used with UV\_LOCAL

group kgc | Types of constant
const KGC_CHILD     0     | Function: the last one in the file which hasn't been used
const KGC_TAB       1     | Table
const KGC_I64       2     | `int64_t`
const KGC_U64       3     | `uint64_t`
const KGC_COMPLEX   4     | `complex`
const KGC_STR       5     | String. Its length is added to this

group ktab | Types of table item
const KTAB_NIL      0     | nil
const KTAB_FALSE    1     | false
const KTAB_TRUE     2     | true
const KTAB_INT      3     | Integer
const KTAB_NUM      4     | Number
const KTAB_STR      5     | String. Its length is added to this

group varname | Names of hidden variables
const VAR_END       0     | End of the list
const VAR_FOR_IDX   1     | `(for index)`
const VAR_FOR_STOP  2     | `(for limit)`
const VAR_FOR_STEP  3     | `(for step)`
const VAR_FOR_GEN   4     | `(for generator)`
const VAR_FOR_STATE 5     | `(for state)`
const VAR_FOR_CTL   6     | `(for control)`

# Each record gives a function, bc_put_NAME, which appends something to a buffer.  The lines
# after it are what to write, in order:
#
#   TYPE VALUE, ... [for VAR = FIRST to LAST] [if CONDITION]
#
# "downto" counts down instead.  TYPE is another record or one of
#
#   byte V       A byte
#   le V, SIZE   A little endian number of SIZE bytes
#   uleb V       A number in ULEB128: 7 bits at a time from the lowest, with 0x80 added to
#                all but the last byte
#   uleb33 B, V  The same for a 33 bit number, whose lowest bit is B
#   raw P, SIZE  Bytes
#   cstr S       A string and the NUL after it
#
# These use the structures in bcimpl.h.

# At the start of the file.  mark is what kind of name it is
record header(int strip, int ffi, const char *mark, const char *name)
  raw    "\x1bLJ", 3
  byte   DUMP_VERSION
  uleb   DUMP_FR2 | (strip ? DUMP_STRIP : 0) | (ffi ? DUMP_FFI : 0)
  uleb   strlen(name)+1                      if !strip
  raw    mark, 1                             if !strip
  raw    name, strlen(name)                  if !strip

# A function, with its size first.  Those inside of a function go before it
record function(buffer *proto)
  uleb   proto->n
  raw    proto->p, proto->n

# After the last function
record end()
  byte   0

# The contents of a function.  Instruction 0 is the header, which LuaJIT makes itself
record proto(func *fn, int strip, buffer *debug)
  byte   (fn->has_child ? PROTO_CHILD : 0) | (fn->vararg ? PROTO_VARARG : 0) | (fn->ffi ? PROTO_FFI : 0)
  byte   fn->nparams
  byte   fn->framesize
  byte   fn->nup
  uleb   fn->gc.n
  uleb   fn->num.n
  uleb   fn->pc-1
  uleb   debug->n                            if !strip
  uleb   fn->first                           if !strip
  uleb   fn->last - fn->first                if !strip
  le     fn->code[i].ins, 4                  for i = 1 to fn->pc-1
  le     fn->updata[i], 2                    for i = 0 to fn->nup-1
  kgc    &fn->gc.list[i]                     for i = fn->gc.n-1 downto 0
  knum   fn->num.list[i].num                 for i = 0 to fn->num.n-1
  raw    debug->p, debug->n                  if !strip

# Any constant but a number.  For a table str is what the ktab records wrote, and for an
# FFI constant what kcdata did
record kgc(konst *k)
  uleb   k->type == KGC_STR ? KGC_STR + k->len : k->type
  raw    k->str, k->len

# The value of an FFI constant.  A complex number is two of these, the real part first
record kcdata(uint64_t bits)
  uleb   (uint32_t) bits
  uleb   (uint32_t) (bits >> 32)

record knum(double num)
  uleb33 0, (uint32_t) (int32_t) num         if is_int(num)
  uleb33 1, low_word(num)                    if !is_int(num)
  uleb   high_word(num)                      if !is_int(num)

# A constant table.  Then there are narr items, starting from index 0, and nhash pairs of
# a key and a value
record ktab(int narr, int nhash)
  uleb   narr
  uleb   nhash

record ktab_pri(int pri)
  uleb   KTAB_NIL + pri

record ktab_num(double num)
  uleb   KTAB_INT                            if is_int(num)
  uleb   (uint32_t) (int32_t) num            if is_int(num)
  uleb   KTAB_NUM                            if !is_int(num)
  uleb   low_word(num)                       if !is_int(num)
  uleb   high_word(num)                      if !is_int(num)

record ktab_str(const char *str, size_t len)
  uleb   KTAB_STR + len
  raw    str, len

# Debug information.  size is that of a line number, which depends on how many there are
record debug(func *fn, int size)
  le     fn->code[i].line - fn->first, size  for i = 1 to fn->pc-1
  cstr   fn->upval[i]->name                  for i = 0 to fn->nup-1
  varinfo fn->vars[i], i ? fn->vars[i-1]->startpc : 0  for i = 0 to fn->nvars-1
  byte   VAR_END

# A variable.  last is where the one before it starts
record varinfo(lp_var *v, int last)
  byte   v->hidden                           if v->hidden
  cstr   v->name                             if !v->hidden
  uleb   v->startpc - last
  uleb   v->endpc - v->startpc
