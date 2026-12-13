local start = os.clock()

local parts = {}
for i = 0, 199999 do
  parts[i + 1] = tostring(i)
end

local s = table.concat(parts, ",")

print(#s)
print(string.format("elapsed: %.6f", os.clock() - start))
