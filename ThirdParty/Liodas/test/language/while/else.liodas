var i = 0
while i < 3 {
  i = i + 1
} else {
  System.print("completed %(i)")
}
// expect: completed 3

i = 0
while true {
  i = i + 1
  if i == 2 break
} else {
  System.print("unreachable")
}
System.print("broke %(i)")
// expect: broke 2
