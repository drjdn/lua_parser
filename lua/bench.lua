-- Compares the speed of the bytecode compiler and the code it generates with LuaJIT.
-- Each run is added to a history file, and compared with the one before.
-- Usage: luajit lua/bench.lua ./run ./repl history.csv

local ffi = require("ffi")
local color = dofile(arg[0]:match("^(.-)[^/]*$").."../check/color.lua")
local run, repl, history, luajit = arg[1], arg[2], arg[3], arg[-1]
local dir = "check/bench"

local RUNS = 10         -- The fastest of these is used
local NOTABLE = 0.05    -- Changes larger than this are pointed out
local REPL_LINES = 10000

-- Programs in tests, with their arguments when run with and without the JIT
local programs = {
   {"nbody", 1000000, 100000},
   {"spectral", 1500, 300},
   {"fasta", 800000, 200000},
   {"binarytrees", 13, 12},
   {"pidigits", 1200, 700},
   {"fib", 34, 31},
}

ffi.cdef[[
typedef struct { long sec, nsec; } bench_time;
int clock_gettime(int clock, bench_time *t);
]]

local CLOCK_MONOTONIC = jit.os == "OSX" and 6 or 1
local time = ffi.new("bench_time")

local function now()
   assert(ffi.C.clock_gettime(CLOCK_MONOTONIC, time) == 0)
   return tonumber(time.sec)*1e3 + tonumber(time.nsec)/1e6
end

local function quote(s)
   return "'"..s:gsub("'", "'\\''").."'"
end

local function sh(cmd)
   local status = os.execute(cmd)
   assert(status == 0 or status == true, "failed: "..cmd)
end

local function output(cmd)
   local p = io.popen(cmd)
   local res = p:read("*a")
   p:close()
   return (res:gsub("%s+$", ""))
end

local function read(path)
   local f = assert(io.open(path, "rb"))
   local s = f:read("*a")
   f:close()
   return s
end

local function write(path, s)
   local f = assert(io.open(path, "wb"))
   f:write(s)
   f:close()
end

-- The least time in ms which each command takes.  They take turns, so that anything
-- else the machine is doing affects them all
local function fastest(...)
   local best = {}
   for _ = 1, RUNS do
      for i, cmd in ipairs{...} do
         local start = now()
         sh(cmd)
         best[i] = math.min(best[i] or math.huge, now() - start)
      end
   end
   return unpack(best)
end

-- The ratios of the last run in the history
local function last_run()
   local f = io.open(history)
   local res, id = {}
   if f then
      for line in f:lines() do
         local date, commit, name, ratio = line:match("^([^,]+),([^,]+),([^,]+),[^,]+,[^,]+,([%d.]+)$")
         if ratio then
            if date ~= id then
               res, id = {commit = commit}, date
            end
            res[name] = tonumber(ratio)
         end
      end
      f:close()
   end
   return res, id
end

local last, last_date = last_run()
local results = {}

local function report(name, theirs, ours, unit)
   local ratio = ours / theirs
   local change = ""
   if last[name] then
      local diff = ratio / last[name] - 1
      change = ("%+.1f%%"):format(100*diff)
      if math.abs(diff) > NOTABLE then
         change = color.paint(diff > 0 and 31 or 32, change..(diff > 0 and " worse" or " better"))
      end
   end
   print(("%-24s %9.1f %9.1f %-3s %6.3f  %s"):format(name, theirs, ours, unit, ratio, change))
   io.stdout:flush()
   results[#results+1] = {name, theirs, ours, ratio}
end

sh("mkdir -p "..dir)
print(("%-24s %9s %9s %-3s %6s  %s"):format("", "LuaJIT", "ours", "", "ratio",
                                            last_date and "change" or ""))

-- The generated code
local means = {}
for mode, name in ipairs{"jit", "interpreter"} do
   local sum = 0
   for _, p in ipairs(programs) do
      local src, out = "tests/"..p[1]..".lua", dir.."/"..p[1]..".raw"
      sh(quote(run).." -bc "..src.." >"..out)
      local start = quote(luajit)..(mode == 2 and " -joff " or " ")
      local finish = " "..p[mode+1].." >/dev/null"
      local theirs, ours = fastest(start..src..finish, start..out..finish)
      report(name.." "..p[1], theirs, ours, "ms")
      sum = sum + math.log(ours/theirs)
   end
   means[mode] = ("%s %.3f"):format(name, math.exp(sum/#programs))
end

-- Compiling all of the tests, several times over
local parts = {}
for path in output("ls tests/*.lua"):gmatch("[^\n]+") do
   local src = read(path):gsub("^#", "--#")
   if loadstring(src) then
      parts[#parts+1] = "f = function(...)\n"..src.."\nend\n"
   end
end
local big = dir.."/big.lua"
write(big, table.concat(parts):rep(10))
local theirs, ours = dir.."/theirs.raw", dir.."/ours.raw"
local t1, t2 = fastest(quote(luajit).." -bg "..big.." "..theirs, quote(run).." -bc "..big.." >"..ours)
report("compile", t1, t2, "ms")
report("bytecode size", #read(theirs)/1024, #read(ours)/1024, "KB")

-- The REPL, compared with loadstring
local lines, empty = dir.."/lines.lua", dir.."/empty.lua"
write(lines, ("x = 1 + 2\n"):rep(REPL_LINES))
write(empty, "")
local loop = dir.."/loop.lua"
write(loop, [[for l in io.lines(arg[1]) do (loadstring("return "..l) or loadstring(l))() end]])
local a0, a1, b0, b1 = fastest(quote(luajit).." "..loop.." "..empty, quote(luajit).." "..loop.." "..lines,
                               quote(repl).." <"..empty, quote(repl).." <"..lines)
report("repl line", (a1-a0)*1e3/REPL_LINES, (b1-b0)*1e3/REPL_LINES, "us")

print("\nMean ratios: "..table.concat(means, ", ")..".  Below 1 is faster than LuaJIT")

local commit = output("git rev-parse --short HEAD 2>/dev/null")
commit = commit == "" and "unknown" or commit
if output("git status --porcelain --untracked-files=no 2>/dev/null") ~= "" then
   commit = commit.."+"  -- With uncommitted changes
end
if last_date then
   print(("Changes are since %s, at %s"):format(last_date, last.commit))
end
local f = assert(io.open(history, "a"))
if f:seek("end") == 0 then
   f:write("date,commit,name,luajit,ours,ratio\n")
end
local date = os.date("%Y-%m-%d %H:%M:%S")
for _, r in ipairs(results) do
   f:write(("%s,%s,%s,%.3f,%.3f,%.4f\n"):format(date, commit, unpack(r)))
end
f:close()
print("Added to "..history)
