-- Tests the pretty printer.  Each test program, and each snippet below, must
-- compile to the same bytecode once printed.  The printed programs are also run.
-- Usage: luajit check/roundtrip.lua ./run file.lua ...

local color = dofile(arg[0]:match("^(.-)[^/]*$").."color.lua")
local run, luajit = arg[1], arg[-1]
local dir = "check/out"             -- Printed programs, kept for inspection
local src, out = dir.."/snippet.in", dir.."/snippet.out"
local total, failed = 0, 0

-- Programs which need more than "luajit name.lua" to run
local special = {
   ["dis_x86.lua"] = "-e 'require \"dis_x86\"'",  -- a module
   ["string.lua"] = false,                        -- needs stdlib, so isn't run
   ["xd.lua"] = "xd.lua <xd.lua",                 -- reads stdin
}

-- Valid code which must survive the round trip
local good = {
   "local a = b; (f or g)()",
   "local a = b; (f).x = 1",
   "local a = b; (f):g().x, c = 1, 2",
   "do f(); (g)() end",
   "(f)()",
   "return 'a|b', \"a|b\"",
   "return 'a\\\nb', \"a\\\nb\"",
   "return 'a\\\r\nb'",
   "return 'a\\z \n  b', \"a\\z\n b\"",
   "return 'it\\'s \\\\', \"\\\"\\\\\", '', \"\"",
   "return 1 -- no newline at end of file",
   "return 1 --",
   "return 1 --[[ no newline at end of file ]]",
   "return [=[a]]=], [[a]b]], [==[a]=]]==], [==[a]===]b]==], [[]], [=[]]=]",
   "return [=[\n]==]\n]=]",
   "--[=[ a]]=] return 1",
   "--[==[ a ]] b ]=] c\n ]===] ]==] return 1",
   "--[ not long\nreturn 1",
   "x = 1\f y = 2",
   "\239\187\191return 1",
   "#!/usr/bin/luajit\nreturn 1",
   "# any first line\nreturn 1",
   "return\n#t",
   "return 0x1p4, 0x.8, 0xA., 0xA.8P-1, 0Xa.bp+2, 0xff, 0x1e+1",
   "local a = {[ [[x]] ] = 1, [ [=[y]=] ] = 2}; return a[ [[x]] ], a[ [=[y]=] ]",
   "local a = {[ [[x]]..'y' ] = 1}; return a[ [[x]]..'y'..[[z]] ], a[ ([[x]]) ]",
   "return 'a\0b', \"\0\", [[a\0\nb]], f'\0c' -- \0",
   "return 1LL, 0xffULL, 1llu, 2i, 1.5I, 0x.8i, 0b101, 0B11LL, 0b1i, -2i",
   "return 1, 1.5, .5, 5., 1e5, 1.e-5, .5E+5, 1 ..2, #'a'+1",
}

-- Lua 5.2 code which luajit may not compile, with its expected output
local printed = {
   {";;; local a = 1;; local b = 2;", "local a = 1\nlocal b = 2"},
   {"do ; end", "do end"},
   {"a = b;; (f)()", "a = b;\n(f)()"},
   {"while x do break; f() end", "while x do\n   break\n   f()\nend"},
   {"while x do break (f)() end", "while x do\n   break;\n   (f)()\nend"},
   {"while x do break end", "while x do\n   break\nend"},
   {"return;", "return"},

   -- Empty blocks
   {"function f() end g(function() end)", "function f() end\ng(function () end)"},
   {"while x do end for i = 1, 2 do end repeat until x", "while x do end\nfor i = 1, 2 do end\nrepeat until x"},
   {"if x then end if x then else end", "if x then end\nif x then\nelse\nend"},
   {"if x then elseif y then else f() end", "if x then\nelseif y then\nelse\n   f()\nend"},
   {"do ; --[[a]] ; end", "do --[[a]]\nend"},

   -- Unary operators
   {"x = - a + # t - - b", "x = -a + #t - -b"},
   {"x = - - a, -(- a), - - a ^ 2, not not a, - not # a", "x = - -a, -(-a), - -a ^ 2, not not a, -not #a"},

   -- Blank lines
   {"\n\na = 1\n\n\n\nb = 2\nc = 3\n\n", "a = 1\n\nb = 2\nc = 3"},
   {"do\n\na()\n \t\nb()\n\nend", "do\n   a()\n\n   b()\nend"},
   {"a()\r\n\r\nb()", "a()\n\nb()"},
   {"a();\n\n;b()", "a()\n\nb()"},
   {"a = b\n\n;(f)()", "a = b;\n\n(f)()"},
   {"if x then\n\na()\n\nelse\n\nb()\n\nend", "if x then\n   a()\nelse\n   b()\nend"},
   {"f(a,\n\nb)\n\ng()", "f(a, b)\n\ng()"},
   {"-- a\n\n-- b\n\n\nx = 1\n\n-- c", "-- a\n\n-- b\n\nx = 1\n\n-- c"},
   {"do -- a\n\nf()\n\n-- b\n\nend", "do -- a\n   f()\n\n   -- b\nend"},
   {"t = {\n\n1, -- a\n\n2\n\n}", "t = {\n   1, -- a\n\n   2\n}"},

   -- Tables which don't fit on a line
   {"t = {a = '"..("x"):rep(66).."'}", "t = {a = '"..("x"):rep(66).."'}"},
   {"t = {a = '"..("x"):rep(67).."'}", "t = {\n   a = '"..("x"):rep(67).."'\n}"},
   {"t = {a = '"..("\195\169"):rep(66).."'}", "t = {a = '"..("\195\169"):rep(66).."'}"},
   {"t = {a = {1, 2}, '"..("x"):rep(70).."'}", "t = {\n   a = {1, 2},\n   '"..("x"):rep(70).."'\n}"},
   {"t = {f = function() return end}", "t = {\n   f = function ()\n      return\n   end\n}"},
   {"t = {"..("1234567, "):rep(12).."}",
    "t = {\n   "..("1234567, "):rep(7).."1234567,\n   "..("1234567, "):rep(3).."1234567\n}"},

   -- Comments
   {"-- only", "-- only"},
   {"#!/bin/lua\n-- a\n\nx = 1 -- b\n-- c", "#!/bin/lua\n-- a\n\nx = 1 -- b\n-- c"},
   {"\239\187\191#!/bin/lua\nx = 1", "#!/bin/lua\nx = 1"},
   {"if x then -- a\n-- b\nf() -- c\n-- d\nelse -- e\nend -- f",
    "if x then -- a\n   -- b\n   f() -- c\n   -- d\nelse -- e\nend -- f"},
   {"do\n-- a\nend", "do\n   -- a\nend"},
   {"do --[[a]] end", "do --[[a]]\nend"},
   {"--[[a]] f() --[[b]] g()", "--[[a]] f() --[[b]]\ng()"},
   {"f(--[[a]] 1, --[=[b\n]]]=] 2)", "f( --[[a]] 1, --[=[b\n]]]=] 2)"},
   {"do\nf(1, -- a\n2 -- b\n)\nend", "do\n   f(1, -- a\n      2 -- b\n   )\nend"},
   {"t = {1, -- a\n{2; 3;}, -- b\n-- c\nx = {4 -- d\n};} -- e",
    "t = {\n   1, -- a\n   {2, 3}, -- b\n   -- c\n   x = {\n      4 -- d\n   }\n} -- e"},
   {"t = { -- a\n}", "t = { -- a\n}"},
   {"a = b -- c\n; -- d\n(f)()", "a = b; -- c\n-- d\n(f)()"},
   {"x = a - -- b\n-c", "x = a - -- b\n   -c"},
}

-- Every kind of statement and expression, with no brackets inside strings
local all = [[
function a.b:c(x, ...) return ... end
function a.b() return end
local function f() end
local x, y
local z = {}, {1, k = 2, [3] = 4; 'five'}
a.b, a[1] = not x, -y ^ #z
f() f'x' f{1} a:b(1) (f)(nil, true)
::top:: goto top
do local t = function(p) end end
while x do break end
repeat f() until x
if x then f() end
if x then f() else f() end
if x then f() elseif y then f() end
if x then f() elseif y then f() else f() end
for i = 1, 2 do f() end
for i = 1, 2, 3 do f() end
for k, v in pairs(z) do f() end
]]

-- Code which must be rejected, with the start of the error message
local bad = {
   {"x = = 1", "1:5: unexpected '=', expected an expression\n  x = = 1\n      ^\n"},
   {"x = )", "1:5: unexpected ')', expected an expression"},
   {"x y", "1:3: unexpected name 'y', expected '=' or a function call"},
   {"x = 1 2", "1:7: unexpected number '2'\n"},
   {"f() = 1", "1:5: unexpected '='\n"},
   {"local end = 1", "1:7: unexpected 'end', expected 'function' or a name"},
   {"x = 1 end", "1:7: unexpected 'end', there is no block to close"},
   {"return 1 end", "1:10: unexpected 'end', there is no block to close"},
   {"return;;", "1:8: unexpected ';', expected end of file"},
   {"return 1; x = 1", "1:11: unexpected name 'x', expected end of file"},
   {"if x = 1 then end", "1:6: unexpected '=', expected 'then' (use '==' to compare)"},
   {"while x f() end", "1:9: unexpected name 'f', expected 'do'"},

   -- What was left open
   {"f(a b)", "1:5: unexpected name 'b', expected ',' or ')' to close '('"},
   {"f(1,\n  2\n", "2:4: unexpected end of file, expected ')' to close '(' at line 1\n    2\n     ^\n"},
   {"if x then\nwhile y do\nf()\nend\n\n", "4:4: unexpected end of file, expected 'end' to close 'if' at line 1"},
   {"while x do\nif y then\nuntil z", "3:1: unexpected 'until', expected 'end' to close 'if' at line 2"},
   {"repeat for i = 1, 2 do end end", "1:28: unexpected 'end', expected 'until' to close 'repeat'"},

   -- Bad tokens
   {"x = 1 @ y = 2", "1:7: unexpected character '@'\n"},
   {"x = \226\128\156hi", "1:5: unexpected character '\226\128\156'\n"},
   {"x = 1 \1", "1:7: unexpected control character\n"},
   {"x != 1", "1:3: unexpected '!=' (use '~=')\n"},
   {"x = 1\n#!misplaced\ny = 2", "2:1: unexpected '#'\n"},
   {"x = 0x", "1:5: malformed number '0x'\n"},
   {"x = 0x.p1", "1:5: malformed number '0x.p1'\n"},
   {"x = 0x1p", "1:5: malformed number '0x1p'\n"},
   {"x = 3y = 4", "1:5: malformed number '3y'\n"},
   {"x = 1.5LL", "1:5: malformed number '1.5LL'\n"},
   {"x = 1L", "1:5: malformed number '1L'\n"},
   {"x = 0b12", "1:5: malformed number '0b12'\n"},
   {"x = 0b1.1", "1:5: malformed number '0b1.1'\n"},
   {"x = 1..2", "1:5: malformed number '1..2'\n"},
   {"x = 'abc\ny = 1", "1:5: unfinished string\n  x = 'abc\n      ^\n"},
   {"x = \"abc", "1:5: unfinished string\n"},
   {"x = 1\ny = [[abc\n", "2:5: unfinished long string\n  y = [[abc\n      ^\n"},
   {"x = [==[abc]=]", "1:5: unfinished long string\n"},
   {"x = 1 --[[ abc\ny = 2\n", "1:7: unfinished comment\n"},

   -- Positions
   {"x = [[a\nb]] )", "2:5: unexpected ')'\n  b]] )\n      ^\n"},
   {"x = [=[a]]=] )", "1:14: unexpected ')'\n"},
   {"x = 'a\\\nb' )", "2:4: unexpected ')'\n"},
   {"--[=[ a\n]]=] x = )", "2:10: unexpected ')'"},
   {"x = 1 -- a\n\tx = )", "2:6: unexpected ')', expected an expression\n  \tx = )\n  \t    ^\n"},
   {"x = 1\r\ny = 1\r\nz = )", "3:5: unexpected ')', expected an expression\n  z = )\n      ^\n"},
   {"\239\187\191x = )", "1:5: unexpected ')', expected an expression\n  x = )\n      ^\n"},
   {"x = '\195\169' )", "1:10: unexpected ')'\n  x = '\195\169' )\n          ^\n"},
}

local function read(path)
   local f = assert(io.open(path, "rb"))
   local str = f:read("*a")
   f:close()
   return str
end

local function write(path, str)
   local f = assert(io.open(path, "wb"))
   f:write(str)
   f:close()
end

local function quote(s)
   return "'"..s:gsub("'", "'\\''").."'"
end

-- Run a shell command, returning its exit status and output
local function sh(cmd)
   local p = io.popen("{ "..cmd.."\n} </dev/null 2>&1; echo $?")
   local res = p:read("*a")
   p:close()
   local msg, status = res:match("^(.-)(%d+)\n$")
   return tonumber(status), msg
end

-- Print a file as "lua" or "sexp", returning the exit status and any errors
local function pretty(from, to, format)
   return sh(quote(run).." -"..format.." "..quote(from).." >"..quote(to))
end

local function bytecode(path)
   local f, err = loadfile(path)
   return f and string.dump(f, "sd"), err  -- stripped and deterministic
end

-- Record a check, which failed if there is an err
local function report(name, err)
   total = total + 1
   if err then
      failed = failed + 1
      color.fail(name..": "..err)
   end
end

-- All of the comments in some code, and any "#" line at the start
local function comments(str)
   local res, pos = {}, 1
   str = str:gsub("^\239\187\191", "")
   if str:sub(1, 1) == "#" then
      res[1] = str:match("^[^\r\n]*")
      pos = #res[1]+1
   end
   while true do
      pos = str:find("[-%['\"]", pos)
      if not pos then
         return table.concat(res, "\n")
      end
      local dash = str:match("^%-%-", pos) or ""
      local level = str:match("^%[(=*)%[", pos+#dash)
      local c, last = str:sub(pos, pos), pos
      if level then
         last = select(2, str:find("]"..level.."]", pos+#dash, true))
      elseif dash ~= "" then
         last = select(2, str:find("^[^\r\n]*", pos))
      elseif c == "'" or c == '"' then
         repeat
            last = str:find("[\\"..c.."]", last+1)
            local esc = str:sub(last, last) == "\\"
            last = esc and last+1 or last
         until not esc
      end
      if dash ~= "" then
         res[#res+1] = str:sub(pos, last)
      end
      pos = last+1
   end
end

-- Check that printed code has the same comments, and is unchanged by printing again
local function stable(from, to)
   if comments(read(from)) ~= comments(read(to)) then
      return "comments differ"
   end
   local again = dir.."/again.out"
   local status, msg = pretty(to, again, "lua")
   if status ~= 0 then
      return "can't print output again: "..msg
   end
   return read(to) ~= read(again) and "output changes if printed again" or nil
end

local function roundtrip(name, from, to)
   local want = assert(bytecode(from))
   local status, msg = pretty(from, to, "lua")
   if status ~= 0 then
      return report(name, "exit status "..status.." "..msg)
   end
   local got, err = bytecode(to)
   if not got then
      return report(name, "output does not compile: "..err)
   end
   report(name, got ~= want and "bytecode differs" or stable(from, to))
end

-- Run a snippet through the printer, returning the exit status, output and errors
local function snippet(code, format)
   write(src, code)
   local status, msg = pretty(src, out, format or "lua")
   return status, read(out), msg
end

local function name(code)
   return string.format("%q", code)
end

assert(sh("rm -rf "..dir.." && mkdir "..dir) == 0, "can't create "..dir)

-- Print every program before running any, as some require others
local programs = {}
for i = 2, #arg do
   programs[#programs+1] = arg[i]:match("[^/]+$")
   roundtrip(arg[i], arg[i], dir.."/"..programs[#programs])
end
for _, file in ipairs(programs) do
   local args = special[file]
   if args == nil then
      args = file
   end
   if args then
      local status, msg = sh("cd "..dir.." && "..quote(luajit).." "..args)
      report("running "..file, status ~= 0 and msg:sub(-500) or nil)
   end
end

for _, code in ipairs(good) do
   write(src, code)
   roundtrip(name(code), src, out)
end
-- These once overflowed the stack
for _, link in ipairs {" + x", ".x", "()", ":x()"} do
   write(src, "local x = 1; return x"..link:rep(300000))
   roundtrip("long chain of "..link, src, out)
   local status, msg = pretty(src, out, "sexp")
   report("s-expression of a long chain of "..link, status ~= 0
          and "exit status "..status.." "..msg or nil)
end
for _, case in ipairs(printed) do
   local status, got = snippet(case[1])
   report(name(case[1]), (status ~= 0 or got ~= case[2].."\n")
          and "exit status "..status..", output: "..got or stable(src, out))
end
for _, case in ipairs(bad) do
   local status, got, msg = snippet(case[1])
   local want = src..":"..case[2]
   report(name(case[1]), (status ~= 1 or got ~= "")
          and "should be rejected, got status "..status..", output: "..got
          or msg:sub(1, #want) ~= want and "wrong message: "..msg or nil)
end

local status, sexp = snippet(all, "sexp")
report("s-expressions", (status ~= 0 or not sexp:find("^%b()")
                         or sexp:gsub("%b()", ""):find("[()]"))
       and "unbalanced parentheses, status "..status or nil)
report("missing file", pretty(dir.."/missing.lua", out, "lua") ~= 1
       and "should exit with status 1" or nil)

local status, msg = pretty(dir, out, "lua")
report("reading a directory", (status ~= 1 or not msg:find(dir..":1:1: read error: ", 1, true))
       and "exit status "..status..", message: "..msg or nil)
local full = io.open("/dev/full", "w")  -- not on every system
if full then
   full:close()
   status, msg = pretty("check/roundtrip.lua", "/dev/full", "lua")
   report("writing to a full device", (status ~= 1 or not msg:find("error writing output", 1, true))
          and "exit status "..status..", message: "..msg or nil)
end

color.totals("round trip", total, failed)
os.exit(failed == 0 and 0 or 1)
