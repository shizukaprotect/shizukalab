-- A bit of everything that all three Lua versions accept.
local M = { "first", [10] = "ten", name = "corpus"; nested = { {}, { 1, 2, 3 } } }

--[[ A comment
     over lines ]] local after = 1

function M.add(a, b) return a + b end
function M:label(...)
      local n = select("#", ...)
  return self.name .. ":" .. n
      end

local function classify(n)
  if n < 0 then return "negative"
  elseif n == 0 then return "zero"
  elseif n % 2 == 0 and n ~= 4 then return 'even'
  else
    return "odd or four" -- why not
  end
end

--[==[ does not close with ]] or ]=] ]==]
local text = [[
  indented

    more]]

for i = 3, -1, -1 do print(i, classify(i)) end
for _, v in ipairs { 0x1F, 1e2, .5, 3., 7E-1 } do print(v * 2) end

local i = 0
while true do
  i = i + 1
  repeat
    local skip = i % 2 == 1
  until not skip or i > 4
  if i > 4 then break end
end



print(M.add(1, 2), M:label(nil, nil), M:label "one", #text, -2 ^ 2, not nil == true)
print((M.label)(M), M["name"]:upper(), text:sub(1, 3) .. "|", "tab\tquote\"\065", 2 - -after)
print(pcall(function(...) error({ ... }, 0) end, 1) == false)
return M.add(i, after), "done"
