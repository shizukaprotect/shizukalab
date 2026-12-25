-- Quoted and long strings that span lines. The line breaks and blanks inside them are content.
local joined = "one \z
                two \z


    three"
local broken = "one   \
   two\
   three"
local long = [[
  first   



    last]]

print(joined, broken, long)
print(string.format([[%s
%s]], "a", "b"), {
  1,
} ~= nil)
if #long > 0 then
      print([==[
 ]] ]==], 'quote \' and \\')
end
