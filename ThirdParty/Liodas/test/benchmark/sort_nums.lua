local start = os.clock()

local n = 500000
local a = {}
local seed = 12345
for i = 1, n do
  seed = (seed * 48271) % 2147483647
  a[i] = seed % 1000000
end

table.sort(a)

local sum = 0
for i = 1, n do sum = sum + a[i] end

print(sum)
print(string.format("elapsed: %.6f", os.clock() - start))
