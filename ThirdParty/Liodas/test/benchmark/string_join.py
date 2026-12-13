import time

start = time.perf_counter()

parts = [f"key{i}" for i in range(100000)]
s = ",".join(parts)

print(len(s))
print(f"elapsed: {time.perf_counter() - start:.6f}")
