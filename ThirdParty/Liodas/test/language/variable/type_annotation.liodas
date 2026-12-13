// Variable type annotations are checked at runtime.
var x: Num = 42
System.print(x) // expect: 42

var s: String = "hello"
System.print(s) // expect: hello

// Subclasses satisfy annotations of their base classes.
class Animal {
  construct new() {}
}
class Dog is Animal {
  construct new() { super() }
}
var d: Dog = Dog.new()
var a: Animal = d
System.print(d is Dog) // expect: true
System.print(a is Animal) // expect: true
