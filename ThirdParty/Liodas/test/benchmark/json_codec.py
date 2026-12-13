import json
import time

start = time.perf_counter()

obj = {
    "name": "liodas",
    "nums": [1, 2, 3, 4, 5],
    "nested": {"a": True, "b": None, "c": "text"},
    "deep": [[1, [2, [3, [4]]]], {"x": -1.5}],
}

s = ""
back = None
for i in range(2000):
    s = json.dumps(obj)
    back = json.loads(s)

print(back["name"])
print(str(back["nested"]["b"] is None).lower())
print(f"elapsed: {time.perf_counter() - start:.6f}")
