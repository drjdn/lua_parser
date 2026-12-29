-- Tests the printer and compiler with random programs.  For each one:
--
--   * the bytecode has to do the same as when LuaJIT compiles the program
--   * the printed program has to compile to the same bytecode as the original
--   * printing it again must not change it
--
-- Damaged copies of the files given are also tried.  Those must not crash anything, and if
-- they are still valid then the last two have to hold.  Programs which fail are made as
-- short as possible and kept in check/out/fuzz.
-- Usage: luajit check/fuzz.lua ./run seconds seed file.lua ...
-- The same seed gives the same programs, but how many depends on the time

jit.off()  -- Otherwise a loop which never ends couldn't be stopped
local color = dofile(arg[0]:match("^(.-)[^/]*$").."color.lua")
local run, luajit, seconds = arg[1], arg[-1], tonumber(arg[2])
local seed = tonumber(arg[3]) or os.time()
local dir = "check/out/fuzz"
local src, bc, out, again = dir.."/in.lua", dir.."/out.raw", dir.."/out.lua", dir.."/again.lua"
local MAX_FAILURES = 5
local SHRINK_TIME = 20  -- Most seconds to spend on each
local random = math.random

local function pick(t)
   return t[random(#t)]
end

local function chance(n)
   return random(n) == 1
end

-- ---- Generating programs

-- A program can use the local variables a to e, and the globals made by sandbox below
local names = {"a", "b", "c", "d", "e"}
local atoms = {"nil", "true", "false", "0", "1", "2", "-1", "0.5", "300", "70000", "1LL",
               "2ULL", "3i", "0b11", "'s'", "'10'", "''", "[[q]]", "[==[\n]]]==]", "'\\65\\n'",
               "a", "b", "c", "d", "e", "a", "b", "c", "t", "t.x", "t[1]", "t[a]", "#t",
               "...", "(...)"}
local operators = {"+", "-", "*", "/", "%", "..", "..", "and", "or", "and", "or", "==",
                   "~=", "<", ">=", ">", "<="}
local spaces = {" --[[c]] ", " --c\n", " --[==[x\ny]==] ", "\n--own\n", "\n\n", "\n \n\n"}
local spaced, labels  -- Add comments and new lines?  How many labels are there?

local function sp()
   return spaced and chance(12) and pick(spaces) or " "
end

local exp, block

local function list(max, depth)
   local t = {}
   for i = 1, random(0, max) do
      t[i] = exp(depth)
   end
   return table.concat(t, sp()..","..sp())
end

local function args(depth)
   return "("..list(3, depth-1)..")"
end

local function field(depth)
   local key = pick{"", "", "x = ", "y = ", "[1] = ", "['k'] = ", "[ [[l]] ] = ", false}
   return (key or "["..exp(depth-1).."] = ")..exp(depth-1)
end

local expressions = {
   {6, function(d) return exp(d-1)..sp()..pick(operators)..sp()..exp(d-1) end},
   {1, function(d) return "("..sp()..exp(d-1)..sp()..")" end},
   {1, function(d) return pick{"not ", "-", "not not ", "- -", "#"}..sp()..exp(d-1) end},
   {2, function(d) return pick{"f", "g", "id"}..args(d) end},
   {1, function(d) return "t:m"..args(d) end},
   {1, function(d)
      local t = {}
      for i = 1, random(0, 4) do
         t[i] = field(d)
      end
      return "{"..sp()..table.concat(t, pick{",", ";"}..sp())..sp().."}"
   end},
   {1, function(d)
      -- Inside of a function "..." is only allowed if it is a vararg one
      return "(function("..pick{"...", "a, ...", "b, a, ..."}..")"..sp()..block(1).." return "
             ..exp(d-1).." end)"..args(d)
   end},
   {3, function() return pick(atoms) end},
}

-- Choose from a list of {weight, function}
local function choose(t, depth)
   local n = 0
   for _, x in ipairs(t) do
      n = n + x[1]
   end
   n = random(n)
   for _, x in ipairs(t) do
      n = n - x[1]
      if n <= 0 then
         return x[2](depth)
      end
   end
end

function exp(depth)
   return depth <= 0 and pick(atoms) or choose(expressions, depth)
end

local simple = {
   {3, function() return pick{"a", "b", "c", "d", "e", "t.x", "t[1]", "t[a]", "G", "t[id(2)]"}
                         ..sp().."="..sp()..exp(2) end},
   {1, function() return pick(names)..","..sp()..pick{"a", "b", "t.x", "t[1]", "G"}.." = "..exp(2)
                         ..(chance(2) and ","..sp()..exp(2) or "") end},
   -- If the values changed the variable in an index then the result would be undefined
   {1, function() return pick(names)..", t["..pick(names).."] = "..pick(atoms)..", "..pick(atoms) end},
   {1, function() return "local "..pick(names)..sp().."= "..exp(2) end},
   {1, function() return "local "..pick(names)..", "..pick(names)
                         ..(chance(2) and " = "..exp(2) or "") end},
   {1, function() return "P"..args(2) end},
   {1, function() return ";("..pick{"f", "id"}..")"..args(1) end},
   {1, function() return "local function "..pick{"g", "h"}.."("..pick{"...", "a, ...", "a, b, ..."}
                         ..") a = "..pick{"a", "b", "1"}.." return "..exp(1).." end" end},
}

-- Those which contain others.  Every loop ends, and keeps a closure in fs to call later
local nested = {
   {2, function(d)
      return "if "..exp(2).." then "..sp()..block(d-1)
             ..(chance(2) and "\nelseif "..exp(2).." then "..block(d-1) or "")
             ..(chance(2) and "\nelse "..block(d-1) or "").."\nend"
   end},
   {1, function(d)
      return "for a = "..random(3)..", "..random(4).." do "..sp()..block(d-1)
             ..(chance(2) and "\nif "..exp(1).." then break end" or "")
             .."\nfs[#fs+1] = function() a = a P(a, b) return b end\nend"
   end},
   {1, function(d)
      return "for a, b in "..pick{"pairs{4, 5, 6}", "ipairs{7, 8}", "next, {1}"}.." do "
             ..block(d-1)..sp().."\nend"
   end},
   {1, function(d)
      return "do local n = 0 while n < 3 and "..exp(1).." do n = n + 1 "..block(d-1).."\nend end"
   end},
   {1, function(d)
      return "do local n = 0 repeat n = n + 1 local c = n "..block(d-1)
             .."\nfs[#fs+1] = function() c = (tonumber(c) or 0) + 1 P(c) return c end\n"
             .."until n > 2 or "..exp(1).." end"
   end},
   {1, function(d) return "do "..block(d-1).."\nend" end},
   {1, function()
      labels = labels + 1
      local name = "L"..labels
      return "do local n = 0 ::"..name.."::"..sp().." n = n + 1 local e = n "
             .."fs[#fs+1] = function() e = e P(e) end if n < 3 then goto "..name.." end end"
   end},
}

function block(depth)
   local t = {}
   for i = 1, random(3) do
      t[i] = choose(depth > 0 and chance(2) and nested or simple, depth)
   end
   return table.concat(t, spaced and pick{"\n", "\n\n", "\n\n\n"} or "\n")
end

local function program()
   spaced, labels = chance(2), 0
   return "local a, b, c, d, e = 1, 2, '3', nil, {}\n"..block(3).."\n"..block(2).."\nreturn "..exp(2)
end

-- Pieces to put in the middle of real code
local junk = {"end", "(", ")", "{", "}", "[[", "]]", "[=[", "--[[", "--", "\\", "'", '"', "\0",
              "\r", "\n", "\n\n", "...", "::", "goto x", "::x::", "function", "local", "=", "-",
              "1e999", "0x", "1LL", "0b1", "\\u{", "\\x", "\\z", "\255", "\195\169",
              "\239\187\191", "#!", "return", "break", ";", ",", "until", "repeat", "not"}

local function damage(code)
   local from = random(#code)
   code = code:sub(from, from + random(1500))
   for i = 1, random(0, 5) do
      local pos = random(0, #code)
      code = code:sub(1, pos)..pick(junk)..code:sub(pos+1+random(0, 3))
   end
   return code
end

-- ---- Running them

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

-- Do two files compile to the same bytecode?  LuaJIT doesn't always give the same result for
-- a table like {x = nil}, depending on what it did before, so each has its own process
local function same_alone(from, to)
   local cmd = quote(luajit).." -e "..quote(
      "io.write(string.dump(loadstring(io.open(%q, 'rb'):read('*a'), '=fuzz'), 'sd'))").." >%s && "
   return os.execute(cmd:format(from, bc..".1")..cmd:format(to, bc..".2")
                     ..("cmp -s %s.1 %s.2"):format(bc, bc)) == 0
end

local function describe(v)
   local kind = type(v)
   if kind == "number" then
      return string.format("%.14g", v)
   end
   return (kind == "table" or kind == "function") and kind or tostring(v)
end

-- Run a function, returning a description of everything it did
local function trace(f)
   local log, stopped = {}, false
   local function P(...)
      if #log > 300 then
         stopped = true
         error("too much output")
      end
      local t = {}
      for i = 1, select("#", ...) do
         t[i] = describe((select(i, ...)))
      end
      log[#log+1] = table.concat(t, ", ")
      return ...
   end
   local fs = {}  -- A program which has been cut down might assign something else to this
   local env = {P = P, pairs = pairs, ipairs = ipairs, next = next, tonumber = tonumber, fs = fs}
   env.f = function(...) P("f", ...) return ... end
   env.g = function(a, b) return b, a end
   env.id = function(x) return x end
   env.t = {5, 6, x = 1, m = function(self, ...) return ... end}
   setfenv(f, env)
   local function too_slow()
      stopped = true
      error("too slow")
   end
   local function call(...)
      local ok = pcall(function(...)
         debug.sethook(too_slow, "", 200000)
         P("returned", f(...))
      end, ...)
      debug.sethook()
      -- Error messages may name different variables, so only compare whether there is one
      log[#log+1] = ok and "ok" or "error"
   end
   call(3, "v", nil)
   for i = 1, math.min(#fs, 50) do
      f = fs[i]
      call()
   end
   return table.concat(log, "\n"), stopped
end

-- What is wrong with how some code is handled, if anything, as a kind of failure and the
-- details.  The last result is whether LuaJIT accepts it
local function check(code, generated)
   local f = loadstring(code, "=fuzz")
   if generated and not f then
      return nil, nil, false
   end
   write(src, code)
   local cmd = "%s -%s %s >%s 2>&1; echo $?\n"
   local exe = quote(run)
   local p = io.popen(cmd:format(exe, "bc", src, bc)..cmd:format(exe, "lua", src, out)
                      ..cmd:format(exe, "lua", out, again)
                      ..cmd:format(exe, "sexp", src, "/dev/null"))
   local compiled, printed, reprinted, sexp = p:read("*n", "*n", "*n", "*n")
   p:close()
   for what, status in pairs{["-bc"] = compiled, ["-lua"] = printed, ["-sexp"] = sexp} do
      if status > 1 or (status == 1 and generated) then
         return "exit status of "..what, status.."\n"..(what == "-bc" and read(bc) or read(out)), f
      end
   end
   if not f or printed ~= 0 then
      return nil, nil, f
   end

   local text = read(out)
   local g, err = loadstring(text, "=fuzz")
   if not g then
      return "printed code is not valid", err, f
   elseif string.dump(f, "sd") ~= string.dump(g, "sd") and not same_alone(src, out) then
      return "printed code is different", text, f
   elseif reprinted ~= 0 or read(again) ~= text then
      return "printing again changes it", text, f
   end
   if generated then
      g, err = loadfile(bc)
      if not g then
         return "can't load bytecode", err, f
      end
      local want, stopped = trace(f)
      local got, stopped2 = trace(g)
      -- They don't take the same number of instructions
      if want ~= got and not stopped and not stopped2 then
         return "bytecode is different", "wanted:\n"..want.."\ngot:\n"..got, f
      end
   end
   return nil, nil, f
end

local function split(code, by_line)
   local parts, pos = {}, 1
   while pos <= #code do
      local last = by_line and code:find("\n", pos, true) or #code
      if not by_line then
         last = select(2, code:find("^%s*[%w_]+", pos)) or select(2, code:find("^%s*%S", pos)) or last
      end
      parts[#parts+1] = code:sub(pos, last)
      pos = last+1
   end
   return parts
end

-- Remove as many lines as possible, then words and symbols, while the same thing goes wrong
local function shrink(code, generated, kind, valid)
   local limit = os.time() + SHRINK_TIME
   for _, by_line in ipairs{true, false} do
      local parts = split(code, by_line)
      local size = #parts-1
      while size > 0 do
         local i = 1
         while i+size-1 <= #parts do
            if os.time() >= limit then
               return code
            end
            local str = table.concat(parts, "", 1, i-1)..table.concat(parts, "", i+size)
            -- Most of these are not valid, which is much faster to find out here
            if (not valid or loadstring(str)) and check(str, generated) == kind then
               code = str
               for _ = 1, size do
                  table.remove(parts, i)
               end
            else
               i = i+1
            end
         end
         size = math.min(size-1, #parts-1)
      end
   end
   return code
end

-- ---- Main

if not seconds then
   print("Usage: luajit check/fuzz.lua ./run seconds seed file.lua ...")
   os.exit(2)
end
assert(os.execute("mkdir -p "..dir.." && rm -f "..dir.."/fail*.lua") == 0, "can't create "..dir)
math.randomseed(seed)
print("fuzz: seed "..seed)

local files = {}
for i = 4, #arg do
   files[#files+1] = read(arg[i])
end
local total, failed, generated, damaged = 0, 0, 0, 0
local finish = os.time() + seconds
while os.time() < finish and failed < MAX_FAILURES do
   local own = #files == 0 or not chance(4)
   local code = own and program() or damage(pick(files))
   local kind, details, valid = check(code, own)
   if own and valid then
      generated = generated + 1
   elseif not own then
      damaged = damaged + 1
   end
   if kind then
      failed = failed + 1
      local start = os.time()
      local short = shrink(code, own, kind, valid)
      details = select(2, check(short, own)) or details
      finish = finish + os.time() - start
      local path = ("%s/fail%d.lua"):format(dir, failed)
      write(path, short)
      color.fail(("%s: %s\n%s\n%s"):format(path, kind, short:sub(1, 1000), details:sub(1, 1000)))
   end
end
total = generated + damaged
print(("fuzz: %d random programs, %d damaged files"):format(generated, damaged))
color.totals("fuzz", total, failed)
os.exit(failed == 0 and total > 0 and 0 or 1)
