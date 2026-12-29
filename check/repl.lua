-- Tests the REPL, by piping code to it.
-- Usage: luajit check/repl.lua ./repl

local color = dofile(arg[0]:match("^(.-)[^/]*$").."color.lua")
local repl = arg[1]
local total, failed = 0, 0

-- Input, and everything printed, or just the start of it if that ends with "..."
local cases = {
   {"1+1", "2\n"},
   {"1, nil, 'a'", "1\tnil\t\"a\"\n"},
   {"return 1", "1\n"},
   {"x = 5\nx", "5\n"},
   {"x = 5; x = x + 1\nx;", "6\n"},
   {"\n\n-- nothing\n1", "1\n"},
   {"print('a')", "a\n"},
   {"#'abc'\n# {1,\n2}", "3\n2\n"},
   {"'a\\0b' == 'a\\0' .. 'b'", "true\n"},
   -- Several lines
   {"for i = 1, 2 do\nprint(i)\nend", "1\n2\n"},
   {"x = {1,\n2}\n#x", "2\n"},
   {"1 +\n2", "3\n"},
   {"x =\n3\nx", "3\n"},
   {"[[a\nb]]", "\"a\\nb\"\n"},
   {"1 --[[ a\nb ]] + 1", "2\n"},
   {"'a\\\nb'", '"a\\nb"\n'},
   {"'a\\z\n  b'", '"ab"\n'},
   -- Results
   {"'q\"\\\\\\1\\200', '\195\169'", '"q\\"\\\\\\001\\200"\t"\195\169"\n'},
   {"{}, {{}}, {1, 'a', nil, true}", '{}\t{{}}\t{1, "a", [4] = true}\n'},
   {"{b = 1, a = {2}, ['end'] = 3, ['x y'] = 4, [1.5] = 5, [false] = 6}",
    '{[1.5] = 5, a = {2}, b = 1, ["end"] = 3, ["x y"] = 4, [false] = 6}\n'},
   {"t = {}; t.t = t\nt", "{t = <cycle>}\n"},
   {"{{{{{{}}}}}}, {{{{{1}}}}}", "{{{{{...}}}}}\t..."},
   {"setmetatable({}, {__tostring = function() return 'custom' end})", "custom\n"},
   {"setmetatable({1}, {__index = error, __len = error, __metatable = 1})", "{1}\n"},
   {"t = {}; for i = 1, 1000 do t[i] = i end t.x = 1\nt", "{\n  1, 2, 3, 4, 5, 6, 7, 8, 9, 10,..."},
   {"{a = ('x'):rep(40), b = {('y'):rep(40)}}", '{\n  a = "'..("x"):rep(40)..'",\n  b = {"'..("y"):rep(40)..'"}\n}\n'},
   {"string.format, require('ffi').new('int64_t', 1)", "function: ..."},
   -- Errors, after which it carries on
   {"1 + )\n2", "<stdin>:1:5: unexpected ')', expected an expression\n  1 + )\n      ^\n2\n"},
   {"foo bar", "<stdin>:1:5: unexpected name 'bar', expected '=' or a function call\n  foo bar\n      ^\n"},
   {"'abc\n1", "<stdin>:1:1: unfinished string\n  'abc\n  ^\n1\n"},
   {"'a\\\n\n1", "<stdin>:1:1: unfinished string..."},
   {"'\\q'", "<stdin>:1:1: invalid escape sequence in string\n  '\\q'\n  ^\n"},
   {"break\n1", "<stdin>:1:1: no loop to break\n  break\n  ^\n1\n"},
   {"do\nx = @\n1", "<stdin>:2:5: unexpected character '@'\n  x = @\n      ^\n1\n"},
   {"do", "<stdin>:1:3: unexpected end of file, expected 'end' to close 'do'..."},
   {"local z = 1; z()", "<stdin>:1: attempt to call local 'z' (a number value)\nstack traceback:..."},
   {"nope()", "<stdin>:1: attempt to call global 'nope' (a nil value)\nstack traceback:..."},
   {"error{}", "(error object is a table value)..."},
   {"error()", "(error object is a nil value)..."},
   {"error(setmetatable({}, {__tostring = function() return 'custom' end}))", "custom\n..."},
   {"error(setmetatable({}, {__tostring = function() error('x') end}))\n1", "..."},
   {"print = nil\n1\nx = 2", "1\n"},
}

-- As above, but in color
local colored = {
   {"1, 'a', nil", "\27[36m1\27[0m\t\27[32m\"a\"\27[0m\t\27[35mnil\27[0m\n"},
   {"{x = true}", "{x = \27[35mtrue\27[0m}\n"},
   -- This only just fits, as colors don't take up any space
   {"{"..("1, "):rep(25).."10}", "{"..("\27[36m1\27[0m, "):rep(25).."\27[36m10\27[0m}\n"},
   {"x = )", "\27[31m<stdin>:1:5: unexpected ')', expected an expression\27[0m\n  x = )\n\27[31m      ^\27[0m\n"},
   {"error('x', 0)", "\27[31mx\27[0m\n\27[2mstack traceback:\27[0m\n..."},
}
for _, case in ipairs(colored) do
   cases[#cases+1] = {case[1], case[2], "CLICOLOR_FORCE=1"}
end

for _, case in ipairs(cases) do
   local code, want, env = case[1], case[2], case[3] or "NO_COLOR=1"
   for _, last in ipairs{"", "\n"} do
      local name = os.tmpname()
      local f = assert(io.open(name, "wb"))
      f:write(code..last)
      f:close()
      local p = io.popen("env -u NO_COLOR "..env.." "..repl.." <"..name.." 2>&1; echo $?")
      local got, status = p:read("*a"):match("^(.-)(%d+)\n$")
      p:close()
      os.remove(name)
      local start = want:match("^(.*)%.%.%.$")
      total = total + 1
      if status ~= "0" or (start and got:sub(1, #start) ~= start) or (not start and got ~= want) then
         failed = failed + 1
         color.fail(("%q: status %s, got %q rather than %q"):format(code, status, got, want))
      end
   end
end

color.totals("repl", total, failed)
os.exit(failed == 0 and 0 or 1)
