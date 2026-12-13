local start = os.clock()

local parts = {}
for i = 0, 99999 do
  parts[i + 1] = string.format("key%d", i)
end

local s = table.concat(parts, ",")

print(#s)
print(string.format("elapsed: %.6f", os.clock() - start))
