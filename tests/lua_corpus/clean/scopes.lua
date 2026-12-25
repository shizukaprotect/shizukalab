-- "self" of a method, locals read by "until", and fields of what already exists.
local Queue = {}
Queue.__index = Queue
function Queue.new() return setmetatable({ first = 1, last = 0 }, Queue) end
function Queue:push(value)
  self.last = self.last + 1
  self[self.last] = value
end
function Queue:pop()
  local value = self[self.first]
  self[self.first], self.first = nil, self.first + 1
  return value
end

local queue = Queue.new()
queue:push("a")
queue:push("b")
repeat
  local value = queue:pop()
  local seen = { value }
until not value or (function() for i = 1, #seen do if seen[i] == "b" then return true end end end)()
repeat local rest = queue:pop() until rest == nil print("empty")
string.trim = function(s) return s:match("^%s*(.-)%s*$") end
