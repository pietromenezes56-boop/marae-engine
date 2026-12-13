parts = ["x"] * 100000
s = "".join(parts)
print(len(s))

sb = []
for i in range(100000): sb.append("x")
print(len("".join(sb)))

t = ""
for i in range(10000): t += "y"
print(len(t))
