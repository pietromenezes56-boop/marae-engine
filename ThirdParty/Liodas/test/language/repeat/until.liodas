// repeat ... until runs the body at least once, then loops while the
// condition is falsy (Lua-style do-while).
var i = 0
repeat {
  i = i + 1
} until i >= 3
System.print(i)
// expect: 3

// Body runs once even when the condition is already true.
i = 10
repeat {
  i = i + 100
} until i > 0
System.print(i)
// expect: 110
