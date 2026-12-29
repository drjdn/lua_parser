-- Tests the bytecode compiler.  Each test program is compiled and run, and the
-- snippets below must give the same results as when LuaJIT compiles them.
-- Usage: luajit check/bytecode.lua ./run file.lua ...

local color = dofile(arg[0]:match("^(.-)[^/]*$").."color.lua")
local run, luajit = arg[1], arg[-1]
local dir = "check/out/bytecode"
local src, out = dir.."/snippet.in", dir.."/snippet.out"
local total, failed = 0, 0

-- Programs which need more than "luajit name.lua" to run
local special = {
   ["dis_x86.lua"] = "-e 'require \"dis_x86\"'",  -- a module
   ["string.lua"] = false,                        -- needs stdlib, so isn't run
   ["xd.lua"] = "xd.lua <xd.lua",                 -- reads stdin
}

-- These are run several times over, so that they are also compiled by the JIT
local snippets = {
   -- Constants
   "return 1, -1, 0, -0, 32767, 32768, -32768, -32769, 1e300, 0.1, 0x7fffffff, -2^31, 2^53",
   "return 1+2, 7/2, 2*3-1, -(3), 0/0 ~= 0/0, 1/0, -1/0, 5%3, -5%3, 2^10, 1/(-0)",
   "return 'a\\n\\65\\x41\\z \n b\\\"\\'\\\\\\0c', \"\\u{48}\\u{20AC}\\u{10FFFF}\", 'x\\\ny'",
   "return [[\nab\\n\n]], [==[]]]==], [[\r\na\r\nb]], ''",
   "return nil, true, false",
   "return 'a\0b', #'a\0b'",
   -- LuaJIT's numbers
   "return 1LL, 0xffULL, 9223372036854775807ll, 18446744073709551615uLL, 9223372036854775808LL, 0b101, 0B11LL, 0b1ull",
   "return 2i, 1.5I, 0x10i, 0b11i, -2i, -(2i), - -2i, -0i, 0i",
   "return -1LL, - -1LL, -9223372036854775808LL, -1ULL, 1LL + 1, 2LL * 3, 7LL / 2, 1LL == 1, 1LL < 2, not 1LL, 1LL and 2, 5 - 1LL",
   "local t = {1LL, x = 2LL, 3, k = 'v', [4LL] = 5}; return t[1], t.x, t[2], t.k, t[1LL]",
   "local function f(x) return x + 1LL, function() return x * 2ULL end end local a, b = f(3) return a, b(), type(1i)",
   "local r = 0LL; for i = 1, 200 do r = r + i * 2LL end return r, r == 40200LL, r ~= 1ULL and 'y' or 'n'",
   "local a = 1LL; local function f() a = 5LL end f(); a = a + a return a",
   -- Operators
   "local a, b = 5, 3; return a+b, a-b, a*b, a/b, a%b, a^b, 1+a, 1-a, 2*a, 2/a, 7%a, 2^a, a+1, a-1, a*2, a/2, a%2",
   "local a, b = 1, 2; return a<b, a>b, a<=b, a>=b, a==b, a~=b, a==1, 1==a, a~=1, a=='1', a==nil, nil~=a, true==a",
   "local n = 0/0; return n<n, n>n, n<=n, n>=n, n==n, n~=n, not (n<1), not (n>=1)",
   "local a, b = 'x', 1; return a..b, b..a..b, 1 ..2, (a..b)..a, #a, -b, not a, not not a",
   "local a = 1; return (1 == 1), 1 == a, 'a' < 'b', not nil, not 1, not (a and nil), not (a == 1)",
   "local f = function(x) return x end; local a = 2; return a + f(3), a - f(1) * f(2), f(a) + f(a), 1 - f(a), a .. f(a)",
   -- Logic
   [[local t = {}
     for _, a in ipairs{false, true, 0} do for _, b in ipairs{false, 1} do for _, c in ipairs{false, 2} do
       t[#t+1] = tostring(a and b or c)..tostring((a or b) and c)..tostring(a and b and c)..tostring(a or b or c)
         ..tostring(not (a and b) or c)..tostring((a == b) or c)..tostring(a and (b == c))..tostring((a or b) == c)
       if (a and b) or not c then t[#t+1] = 'y' elseif a or not b then t[#t+1] = 'z' end
       if not (a or b) and c then t[#t+1] = 'n' end
       while (a or b) and not c do t[#t+1] = 'w' break end
     end end end
     return table.concat(t, ' ')]],
   "local a, b = 1; a = b or a; b = a and b; return a, b",
   "local a, b = 1, 2; a = b and a; b = (a or b) and (b or a); return a, b",
   "local a; a = a == nil and {a} or a; return #a, type(a)",
   "return nil or 1, false and 1, true or f(), 1 and 2, nil and 1 or 3, (1 or 2) and nil",
   -- A register without a value here crashed the JIT compiler
   "local t, r = {k = 1}, 0; for i = 1, 100 do r = r + select('#', (({i, 2})[i % 3] and t.k or (t.x or i)), 1) end return r",
   -- Calls and varargs
   "local function f(...) return ... end return f(), 1, f(1, 2), f(3, 4)",
   "local function f(...) return (...), select('#', ...), {...}, (f == nil) end local a, b, c = f(1, nil, 3) return a, b, #c",
   "local function f(...) local a, b, c = ... return c, b, a, ... end return (f(1, 2)), f(1, 2, 3, 4)",
   "local s = 'abc'; return s:upper(), ('x'):rep(3), s:sub(2):len(), #s:rep(2)",
   "local t = {f = function(self, x) return self.v + x end, v = 5}; return t:f(1), t.f(t, 2), t['f'](t, 3)",
   "local function f(a) return function(b) return a .. b end end return f'a''b', f[[c]](1), type(f{})",
   "local function sum(n, a) if n == 0 then return a end return sum(n-1, a+n) end return sum(100000, 0)",
   "return select('#', (function() end)()), select('#', ((function() end)())), type((next))",
   "return pcall(function(...) return ... end, 1, 2, 3)",
   -- Assignment
   "local a, b, c = 1, 2, 3; a, b, c = c, a, b; return a, b, c",
   "local i, t = 1, {}; i, t[i], t[i+1] = i+1, 20, 30; return i, t[1], t[2]",
   "local t = {1}; local u = t; t, t[1] = {5}, 7; return u[1], t[1]",
   "local a, b, c = (function() return 1, 2 end)(); local d, e = 1, 2, 3; return a, b, c, d, e",
   "x, y = 1; x = x + 1; return x, y",
   "local a = {}; a.b = {}; a.b.c = 1; a['b'].d = 2; a.b[1.5], a.b[300] = 3, 4; return a.b.c, a.b.d, a.b[1.5], a.b[300]",
   "local t = {}; function t.f(x) return x end function t:g() return self == t end return t.f(3), t:g()",
   "local t = {u = {v = {}}}; function t.u.v:w(...) return self == t.u.v, ... end function t.u.x() return 1 end return t.u.x(), t.u.v:w(2)",
   -- Tables
   "local t = {1, 2, nil, 4, x = 1, ['y'] = 2, z = nil, [10] = 3, [2.5] = 4, [true] = 5}; return t[1], t[2], t[4], t.x, t.y, t.z, t[10], t[2.5], t[true]",
   "local function f() return 1, 2, 3 end local t = {f(), f()} local u = {f(), (f())} local v = {x = 1, f()} return #t, #u, #v, v.x",
   "local t = {}; for i = 1, 3 do local u = {1, 2, {}, k = 'v'} u[1] = u[1] + i; t[i] = u end return t[1][1], t[2][1], t[3][1], t[1][3] == t[2][3]",
   "local x = 5; local t = {x = x, y = 1, x, -0, 'a', 1e100, -3, 70000}; return t.x, t.y, t[1], t[2], t[3], t[4], t[5], t[6]",
   "return pcall(function() return {[nil] = 1} end)",
   "return next({}), #{}, #{nil}, #{n = 1}",
   -- Loops
   "local r = 0; for i = 1, 100 do r = r + i end for i = 10, 1, -3 do r = r * i end for i = 1, 0 do r = 0 end return r",
   "local r = {}; for k, v in pairs{a = 1} do r[#r+1] = k..v end for i, v in ipairs{5, 6} do r[#r+1] = i..v end for k in next, {7} do r[#r+1] = k end return table.concat(r, ',')",
   "local pairs = function(n) return function(s, c) if c < s then return c + 1, 'v' end end, n, 0 end local r = '' for i, v in pairs(3) do r = r..i..v end return r",
   "local i = 0; while i < 10 do i = i + 1; if i == 5 then break end end repeat local j = i; i = i + 1 until j >= 8 return i",
   "local n = 0; while true do n = n + 1; if n > 60 then break end end return n",
   "local n = 0; for i = 1, 3 do for j = 1, 3 do if j == 2 then break end n = n + 1 end end return n",
   -- Closures
   "local f = {}; for i = 1, 3 do local j = i; f[i] = function() j = j + i; return j end end return f[1](), f[1](), f[2](), f[3]()",
   "local f = {}; local i = 0; while i < 3 do i = i + 1; local j = i; f[i] = function() j = j + 1; return j end end return f[1](), f[2](), f[1]()",
   "local f = {}; local i = 0; repeat local j = i; i = i + 1; f[i] = function() j = j + 1; return j end until j >= 2 return f[1](), f[3](), f[1](), i",
   "local f; for i = 1, 5 do local j = i; f = function() return j end if i == 3 then break end end return f()",
   "local a, b = 1, 2; local function f() return function() a = a + b; return a end end local g = f(); g(); return g(), a",
   "local a, b, c; local function f() a, b = 1, 'x'; c = nil; b = b .. a; return c end a = f(); return a, b",
   "local function f(n) return n < 2 and 1 or n * f(n-1) end return f(10)",
   "local f = {}; do local x = 1; f[1] = function() return x end; f[2] = function(y) x = y end end f[2](7); return f[1]()",
   "local function f(...) local a = ...; return function() return a end, a end return (f(3))()",
   -- Goto
   "local n = 0; for i = 1, 10 do if i % 2 == 0 then goto continue end n = n + i ::continue:: end return n",
   "local i = 0; ::top:: i = i + 1; if i < 100 then goto top end return i",
   "do goto l; ::l:: end ::l:: do goto l; ::l:: end return 1",
   "local f, i = {}, 0; do ::top:: local j = i; f[i] = function() j = j + 1; return j end; i = i + 1; if i < 3 then goto top end end return f[0](), f[1](), f[0](), f[2]()",
   "local f = {}; for i = 1, 3 do do local j = i; f[i] = function() return j end; if j > 1 then goto next end end f[i] = nil; ::next:: end return f[1], f[2](), f[3]()",
   -- Metatables
   "local t = setmetatable({}, {__index = function(_, k) return k end, __add = function(a, b) return type(a)..type(b) end, __call = function(_, ...) return ... end}); return t.x, t[1], t+1, 1+t, t(5, 6)",
   -- Errors, with the names of variables
   "local t; return pcall(function() return t.x end)",
   "local t = {}; return pcall(function() t.a.b = 1 end)",
   "return pcall(function() local a = 'x'; return 1\n+ a end)",
   "return pcall(function() undefined() end)",
   "return pcall(function() local s = 'x'; s:nope() end)",
   "local function f() local a, b = 1; for i = 1, 2 do local c end return debug.getlocal(1, 1), debug.getlocal(1, 2) end return f()",
   "local a, b = 1, 2; local function f(x) if x then a = b end end return debug.getupvalue(f, 1), debug.getupvalue(f, 2)",
   "\n\nreturn debug.getinfo(1, 'l').currentline, debug.getinfo(1, 'S').linedefined, debug.getinfo(function()\n\nend, 'S').lastlinedefined",
}

-- Lua 5.2 code which LuaJIT may not compile, with the results
local lua52 = {
   {"local n = 0; while true do n = n + 1; if n > 2 then break; n = 0 end end; ; return n;", 3},
   {"local t = {x = tostring(1), x = 'a'}; return t.x", "a"},
}

-- Code which can be parsed but not compiled
local bad = {
   {"break", "1:1: no loop to break"},
   {"while x do f(function() break end) end", "1:25: no loop to break"},
   {"x = 1\ngoto l", "2:1: no visible label 'l' for goto\n  goto l\n  ^\n"},
   {"do ::l:: end goto l", "1:14: no visible label 'l' for goto"},
   {"::l:: ::l::", "1:7: duplicate label 'l'"},
   {"goto l; local a ::l:: print(a)", "1:1: goto 'l' jumps into the scope of local 'a'"},
   {"repeat goto l; local a; ::l:: until a", "1:8: goto 'l' jumps into the scope of local 'a'"},
   {"function f() return ... end", "1:21: cannot use '...' outside of a vararg function"},
   {"x = 18446744073709551616LL", "1:5: integer doesn't fit in 64 bits"},
   {"x = 0b1"..("0"):rep(64), "1:5: integer doesn't fit in 64 bits"},
   {"x = '\\q'", "1:5: invalid escape sequence"},
   {"x = '\\300'", "1:5: invalid escape sequence"},
   {"x = '\\xg'", "1:5: invalid escape sequence"},
   {"x = '\\u{110000}'", "1:5: invalid escape sequence"},
   {"local x"..(", x"):rep(200), "1:1: function at line 0 has more than 200 local variables"},
   {"return "..("("):rep(1500).."1"..(")"):rep(1500), "1:"},
   {"while x do "..("x = 1 "):rep(40000).."end", "1:1: control structure is too long"},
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

local function compile(from, to, format)
   return sh(quote(run).." -"..format.." "..quote(from).." >"..quote(to))
end

local function report(name, err)
   total = total + 1
   if err then
      failed = failed + 1
      color.fail(name:sub(1, 200)..": "..err)
   end
end

local function show(...)
   local t = {}
   for i = 1, select("#", ...) do
      local v = select(i, ...)
      t[i] = type(v) == "string" and string.format("%q", v) or type(v) == "number"
             and string.format("%.17g", v) or tostring(v)
   end
   return table.concat(t, ", ")
end

-- Run a function a number of times, returning a description of the results
local function results(f)
   local res
   for i = 1, 5 do
      -- With its own globals
      res = show(pcall(setfenv(f, setmetatable({}, {__index = _G}))))
   end
   return res
end

local function check(code, want)
   write(src, code)
   for _, format in ipairs{"bc", "bcs"} do
      local status, msg = compile(src, out, format)
      if status ~= 0 then
         return report(code, "exit status "..status.." "..msg)
      end
      local f, err = loadfile(out)
      if not f then
         return report(code, "can't load bytecode: "..err)
      end
      -- Without debug info errors are different
      if format == "bc" or not (code:find("pcall") or code:find("debug")) then
         local got = results(f)
         report(code, got ~= want and "gives "..got.." rather than "..want or nil)
      end
   end
end

assert(sh("rm -rf "..dir.." && mkdir -p "..dir) == 0, "can't create "..dir)

-- Compile every program before running any, as some require others
local programs = {}
for i = 2, #arg do
   local name = arg[i]:match("[^/]+$")
   programs[#programs+1] = name
   local status, msg = compile(arg[i], dir.."/"..name, "bc")
   report("compiling "..arg[i], status ~= 0 and msg or nil)
end
for _, file in ipairs(programs) do
   local args = special[file]
   if args == nil then
      args = file
   end
   for _, jit in ipairs(args and {"", "-Ohotloop=2 -Ohotexit=2 "} or {}) do
      local status, msg = sh("cd "..dir.." && "..quote(luajit).." "..jit..args)
      report("running "..jit..file, status ~= 0 and msg:sub(-500) or nil)
   end
end

require("jit.opt").start("hotloop=2", "hotexit=1")
for _, code in ipairs(snippets) do
   local f = assert(loadstring(code, "@"..src))
   check(code, results(f))
end
for _, case in ipairs(lua52) do
   check(case[1], show(true, case[2]))
end

-- More constants than fit in some instructions, and long chains
local many = {"local t, x, n = {}, 1, 0"}
for i = 1, 400 do
   many[#many+1] = ("t.k%d = %d.5; n = n + t.k%d * %d.25; t[%d] = x; x = t[%d]"):format(i, i, i, i, i, i)
end
many[#many+1] = "return n, t.k400, t[300], #t, t:k400x and 1"
many = table.concat(many, "\n"):gsub(", t:k400x and 1", "")
check(many, results(assert(loadstring(many))))
check("local x = 1; return x"..(" + x"):rep(100000), show(true, 100001))
check("local x = {}; x.x = x; return x == x"..(".x"):rep(100000), show(true, true))

for _, case in ipairs(bad) do
   write(src, case[1])
   local status, msg = compile(src, out, "bc")
   local want = src..":"..case[2]
   report(case[1], (status ~= 1 or read(out) ~= "") and "should be rejected, got status "..status
          or msg:sub(1, #want) ~= want and "wrong message: "..msg:sub(1, 300) or nil)
end

color.totals("bytecode", total, failed)
os.exit(failed == 0 and 0 or 1)
