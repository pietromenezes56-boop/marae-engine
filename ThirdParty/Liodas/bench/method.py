class Counter:
    def __init__(self): self._n = 0
    def inc(self): self._n += 1
    @property
    def value(self): return self._n
c = Counter()
for i in range(5000000): c.inc()
print(c.value)
