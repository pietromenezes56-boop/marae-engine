import time

start = time.perf_counter()

parts = [str(i) for i in range(200000)]
s = ",".join(parts)

print(len(s))
print(f"elapsed: {time.perf_counter() - start:.6f}")
