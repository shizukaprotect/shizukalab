-- Neighbours that would become another token without the space between them.
local t = {x = 1, ["[["] = 2}
print(t[ [[x]] ], t[ [=[[[]=] ])
print(1. and 2, 0x10 .. 3, 1 .. .5, 7 - -1, - - 2)
print(1. or nil, 3 .. "e", not(t)or 4)
