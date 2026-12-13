import time

start = time.perf_counter()

n = 500000
a = []
seed = 12345
for i in range(n):
    seed = (seed * 48271) % 2147483647
    a.append(seed % 1000000)

a.sort()

print(sum(a))
print(f"elapsed: {time.perf_counter() - start:.6f}")
