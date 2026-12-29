-- Describes values for the REPL, which includes this file in the program.
-- Returns a function which takes the width to fit into, whether to use color, then the
-- values.

local MAX_DEPTH = 4     -- Of nested tables
local MAX_ITEMS = 100   -- Of the array part of a table, and of its other fields
local MAX_LINES = 500

-- The user may change any of these later
local next, rawget, select, tostring, type = next, rawget, select, tostring, type
local byte, find, format, gsub, rep, sub = string.byte, string.find, string.format,
                                           string.gsub, string.rep, string.sub
local concat, sort, floor, min = table.concat, table.sort, math.floor, math.min
local getmetatable = debug.getmetatable

jit.off(true, true)  -- So that Ctrl-C always works

local keywords = {}
for word in ([[and break do else elseif end false for function goto if in local nil not
               or repeat return then true until while]]):gmatch("%a+") do
   keywords[word] = true
end

local escapes = {["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t", ["\\"] = "\\\\", ['"'] = '\\"'}

local function escape(c)
   return escapes[c] or format("\\%03d", byte(c))
end

local function quote(s)
   s = gsub(s, '[%z\1-\31\127\\"]', escape)
   -- Keep UTF-8, other than control characters
   if find(gsub(s, "[\194-\244][\128-\191]+", ""), "[\128-\255]") or
      find(s, "\194[\128-\159]") then
      s = gsub(s, "[\128-\255]", escape)
   end
   return '"'..s..'"'
end

local color = false
local codes = {string = 32, number = 36, boolean = 35, ["nil"] = 35, more = 2}

local function paint(kind, s)
   return color and "\27["..(codes[kind] or 33).."m"..s.."\27[0m" or s
end

-- The number of characters in some UTF-8, other than any colors
local function columns(s)
   return #gsub(gsub(s, "\27%[%d+m", ""), "[\128-\191]", "")
end

-- Describe anything but a table to be shown in full, for which this returns nil
local function scalar(v)
   if type(v) == "string" then
      return paint("string", quote(v))
   end
   local mt = getmetatable(v)
   if type(v) == "table" and not (type(mt) == "table" and rawget(mt, "__tostring")) then
      return nil
   end
   local s = tostring(v)
   return paint(type(v), type(s) == "string" and s or "<"..type(v)..">")
end

local function key_text(k)
   if type(k) == "string" and find(k, "^[%a_][%w_]*$") and not keywords[k] then
      return k.." = "
   end
   return "["..(scalar(k) or paint("table", format("table: %p", k))).."] = "
end

local ranks = {number = 1, string = 2, boolean = 3}

local function before(a, b)
   local ra, rb = ranks[type(a)] or 4, ranks[type(b)] or 4
   if ra ~= rb then
      return ra < rb
   end
   return ra < 3 and a < b
end

local function show(width, v)
   local parents, cache = {}, {}
   local lines = {}

   -- The length of the array part, and a sorted list of the other keys
   local function contents(t)
      local c = cache[t]
      if not c then
         local n, keys = 0, {}
         while rawget(t, n+1) ~= nil do
            n = n + 1
         end
         for k in next, t do
            if not (type(k) == "number" and k >= 1 and k <= n and k == floor(k)) then
               keys[#keys+1] = k
            end
         end
         sort(keys, before)
         c = {n = n, keys = keys}
         cache[t] = c
      end
      return c.n, c.keys
   end

   -- Describe a value on one line, or return nil if it is a table which doesn't fit
   local function flat(v, depth, room)
      local s = scalar(v)
      if s then
         return s
      elseif parents[v] then
         return paint("more", "<cycle>")
      elseif next(v) == nil then
         return "{}"
      elseif depth > MAX_DEPTH then
         return "{"..paint("more", "...").."}"
      end
      local n, keys = contents(v)
      if 3*(n + #keys) > room then
         return nil
      end
      local res, used = {}, 2
      parents[v] = true
      for i = 1, n + #keys do
         local k = i
         if i > n then
            k = keys[i-n]
         end
         local key = i > n and key_text(k) or ""
         local item = flat(rawget(v, k), depth+1, room-used)
         used = used + (item and columns(key..item) or room) + (i > 1 and 2 or 0)
         if used > room then
            parents[v] = nil
            return nil
         end
         res[i] = key..item
      end
      parents[v] = nil
      return "{"..concat(res, ", ").."}"
   end

   local function add(depth, s)
      lines[#lines+1] = rep("  ", depth)..s
   end

   local function full(v, depth, key, comma)
      local s = flat(v, depth+1, width - 2*depth - columns(key..comma))
      if s then
         return add(depth, key..s..comma)
      end
      local n, keys = contents(v)
      local shown, nkeys = min(n, MAX_ITEMS), min(#keys, MAX_ITEMS)
      local row, used = {}, 0
      local function end_row()
         if #row > 0 then
            add(depth+1, concat(row, " "))
            row, used = {}, 0
         end
      end
      parents[v] = true
      add(depth, key.."{")
      for i = 1, shown + nkeys do
         if #lines > MAX_LINES then
            end_row()
            add(depth+1, paint("more", "..."))
            break
         end
         local sep = (i < shown + nkeys or shown < n or nkeys < #keys) and "," or ""
         if i > shown then
            end_row()
            local k = keys[i-shown]
            full(rawget(v, k), depth+1, key_text(k), sep)
         else
            -- Put as many simple items as possible on each line
            local item = scalar(rawget(v, i))
            if item then
               local size = columns(item..sep) + 1
               if used + size > width - 2*depth - 1 then
                  end_row()
               end
               row[#row+1] = item..sep
               used = used + size
            else
               end_row()
               full(rawget(v, i), depth+1, "", sep)
            end
         end
         if i == shown and shown < n then
            end_row()
            add(depth+1, paint("more", format("... %d more", n - shown))..(nkeys > 0 and "," or ""))
         end
      end
      end_row()
      if nkeys < #keys and #lines <= MAX_LINES then
         add(depth+1, paint("more", format("... %d more", #keys - nkeys)))
      end
      add(depth, "}"..comma)
      parents[v] = nil
   end

   full(v, 0, "", "")
   return concat(lines, "\n")
end

return function(width, use_color, ...)
   color = use_color
   local res, sep = {}, "\t"
   for i = 1, select("#", ...) do
      res[i] = show(width, (select(i, ...)))
      if find(res[i], "\n", 1, true) then
         sep = "\n"
      end
   end
   return concat(res, sep)
end
