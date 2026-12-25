-- Syntax of Lua 5.4: attributes, goto and integer operators.
local limit <const> = 3
local log = {}
do
  local guard <close> = setmetatable({}, { __close = function() log[#log + 1] = "closed" end })
  for i = 1, 5 do
    if i > limit then goto done end
    log[#log + 1] = i << 1 | 1 ~ i // 2 & ~0 >> 60
  end
  ::done::
end
print(table.concat(log, " "))
