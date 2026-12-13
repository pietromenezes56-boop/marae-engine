// `=>` lambdas support parameter type annotations.
var double = (n: Num) => n * 2
System.print(double.call(21)) // expect: 42

var add = (a: Num, b: Num) => a + b
System.print(add.call(19, 23)) // expect: 42

// `{| |}` block parameters can be annotated too.
var f = Fn.new {|a: Num, b: Num| a + b }
System.print(f.call(20, 22)) // expect: 42
