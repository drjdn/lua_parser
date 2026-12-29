-- Compares bytecode.spec with the LuaJIT which is running this, to find out what has to
-- change for a new version.  Usage: luajit check/spec.lua spec.lua, where spec.lua is
-- the output of "bcgen lua"

local bit = require("bit")
local util = require("jit.util")
local bcnames = require("jit.vmdef").bcnames
local color = dofile(arg[0]:match("^(.-)[^/]*$").."color.lua")
local spec = dofile(arg[1])
local const = spec.const
local total, failed = 0, 0

local function check(ok, ...)
   total = total + 1
   if not ok then
      failed = failed + 1
      color.fail(string.format(...))
   end
   return ok
end

local function field(ins, name)
   local shift, bits = unpack(spec.fields[name])
   return bit.band(bit.rshift(ins, shift), 2^bits-1)
end

-- The names of LuaJIT's instructions, from 0
local names = {}
for name in bcnames:gmatch("......") do
   names[#names+1] = name:match("%S+")
end

-- LuaJIT doesn't check bytecode when loading it, so this gets a function which has every
-- instruction.  It can't be run, but shows the types of their operands
local function all_instructions()
   local function uleb(n)
      return n < 128 and string.char(n) or string.char(n%128 + 128)..uleb(math.floor(n/128))
   end
   local proto = {string.char(0, 0, 2, 0), uleb(0), uleb(0), uleb(#names)}
   for i = 1, #names do
      proto[#proto+1] = string.char(i-1, 0, 0, 0)
   end
   proto = table.concat(proto)
   local header = "\27LJ"..string.char(const.DUMP_VERSION, const.DUMP_FR2 + const.DUMP_STRIP)
   return loadstring(header..uleb(#proto)..proto.."\0")
end

-- The file format
local dump = string.dump(loadstring("return 1"), true)
check(dump:sub(1, 3) == "\27LJ", "dumps don't start with ESC L J")
local version = check(dump:byte(4) == const.DUMP_VERSION,
                      "DUMP_VERSION is %d, LuaJIT's is %d. The format may have changed",
                      const.DUMP_VERSION, dump:byte(4))
local flags = const.DUMP_FR2 + const.DUMP_STRIP
version = check(dump:byte(5) == flags, "the flags of a dump are 0x%x, LuaJIT's are 0x%x",
                flags, dump:byte(5)) and version

-- The instructions
check(#spec.ops == #names, "there are %d instructions, LuaJIT has %d", #spec.ops, #names)
local all, err
if version then
   all, err = all_instructions()
   check(all, "can't load bytecode: %s", tostring(err))
end
for i = 1, math.max(#spec.ops, #names) do
   local ours, theirs = spec.ops[i], names[i]
   local want = theirs
   if all and theirs then
      local ins, modes = util.funcbc(all, i)
      assert(field(ins, "op") == i-1)
      local function mode(shift, bits)
         return spec.modes[bit.band(bit.rshift(modes, shift), 2^bits-1) + 1] or "?"
      end
      -- A, B, C or D, and the metamethod, as packed in lj_bc_mode
      want = table.concat({theirs, mode(0, 3), mode(3, 4), mode(7, 4),
                           spec.metas[bit.rshift(modes, 11) + 1] or "-"}, " ")
   end
   local got = ours and (all and table.concat(ours, " ") or ours[1])
   check(got == want, "instruction %d is '%s', LuaJIT has '%s'", i-1, got or "missing",
         want or "nothing")
end

-- Where the operands are, from code which LuaJIT has compiled
local function find(code, name)
   local f = loadstring(code)
   for pc = 1, math.huge do
      local ins = util.funcbc(f, pc)
      if not ins then
         break
      elseif names[bit.band(ins, 0xFF) + 1] == name then
         return ins, pc
      end
   end
end

local function operands(code, name, want)
   local ins = find(code, name)
   if check(ins, "LuaJIT doesn't use %s for '%s'", name, code) then
      for _, f in ipairs(want) do
         local got = field(ins, f[1])
         check(got == f[2], "%s of %s in '%s' is %d, not %d", f[1], name, code, got, f[2])
      end
   end
end

operands("local a, b; local c = b + a", "ADDVV", {{"a", 2}, {"b", 1}, {"c", 0}})
operands("local a, b = 1, 300", "KSHORT", {{"a", 0}, {"d", 1}})
operands("local f; f(1, 2)", "CALL", {{"a", 1}, {"b", 1}, {"c", 3}})
operands("local f; f(1, 2)", "KSHORT", {{"a", 1 + const.FRAME}, {"d", 1}})
operands("local a = {x()}", "TNEW", {{"a", 0}, {"d", const.TNEW_MIN}})
-- A loop which is never entered jumps to the return at the end
local ins, pc = find("while x do end", "LOOP")
local _, last = find("while x do end", "RET0")
local bias = ins and field(ins, "d") - (last - (pc+1))
check(bias == const.JUMP_BIAS, "JUMP_BIAS is %d, LuaJIT's is %s", const.JUMP_BIAS,
      tostring(bias))

-- Limits.  It is safe for these to be smaller than LuaJIT's
local function limit(name, code)
   check(loadstring(code(const[name])), "%s is larger than LuaJIT's", name)
   if loadstring(code(const[name]+1)) then
      print("note: "..name.." could be larger than "..const[name])
   end
end

local function list(n, sep)
   local t = {}
   for i = 1, n do
      t[i] = "x"..i
   end
   return table.concat(t, sep)
end

limit("MAX_LOCALS", function(n) return "local "..list(n, ", ") end)
limit("MAX_UPVALS", function(n)
   return "local "..list(n, ", ").." return function() return "..list(n, " + ").." end"
end)

color.totals("spec", total, failed)
if failed > 0 then
   print("bytecode.spec doesn't match "..jit.version)
end
os.exit(failed == 0 and 0 or 1)
