-- Things that look like the mistakes lint knows, but are meant as written.
local input, other = ...
if not (input == other) then
  print("different", input ~= input) -- NaN
end
for i = #input, 1, -1 do
  print(i, input[i])
end
for _, name in ipairs({ "a", "b" }) do
  if name == "a" then
    print(string.format("%s is 100%% done, %-5d", name, 3))
  elseif name == "b" then
    print(input and other or false)
  end
end
local first, second = input()
while first do
  first, second = second, nil
  if type(first) == "table" then break end
end
local function rest(...)
  do return select("#", ...) end
  print("switched off")
end
return rest(first, second)
