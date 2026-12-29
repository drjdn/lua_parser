-- Prints the results of checks and benchmarks, in color if possible.  See use_color in color.h

local ffi = require("ffi")
ffi.cdef("int isatty(int fd);")

local function is_set(name)
   return (os.getenv(name) or "") ~= ""
end

local term = os.getenv("TERM")
local color = not is_set("NO_COLOR") and
              (is_set("CLICOLOR_FORCE") or (ffi.C.isatty(1) == 1 and term and term ~= "dumb"))

local function paint(code, s)
   return color and "\27["..code.."m"..s.."\27[0m" or s
end

local M = {paint = paint}

function M.fail(msg)
   print(paint(31, "FAIL").." "..msg)
end

function M.totals(name, total, failed)
   print(("%s: %d checks, %s"):format(name, total,
                                      paint(failed > 0 and 31 or 32, failed.." failed")))
end

return M
