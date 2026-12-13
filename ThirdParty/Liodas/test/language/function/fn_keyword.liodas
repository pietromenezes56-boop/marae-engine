// `fn`/`func` introduce lambdas with `=>` or `{ }` bodies.

// Single parameter without parentheses.
var double = fn x => x * 2
System.print(double.call(21)) // expect: 42

// `func` is an alias.
var triple = func n => n * 3
System.print(triple.call(14)) // expect: 42

// Parenthesized parameter lists.
var add = fn (a, b) => a + b
System.print(add.call(19, 23)) // expect: 42

// Zero parameters.
var answer = func () => 42
System.print(answer.call()) // expect: 42

// Type annotations on parameters.
var typed = fn (n: Num) => n + 1
System.print(typed.call(41)) // expect: 42

// Brace bodies allow statements.
var block = fn (x) {
  var y = x * 2
  return y + 1
}
System.print(block.call(20)) // expect: 41
