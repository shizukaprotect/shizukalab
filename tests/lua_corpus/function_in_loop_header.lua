-- The first "do" after "for" does not open this loop: it belongs to the function in its header.
for k, v in (function()
  local t = {}
  for i = 1, 3 do t[i] = i * i end
  repeat local done = true until done
  if #t > 9 then t = {} end
  return ipairs(t)
end)() do
  print(k, v)
end
local after = "still in scope"
print(after)
