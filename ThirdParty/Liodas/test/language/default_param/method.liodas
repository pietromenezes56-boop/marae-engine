class Calc {
  construct new() {}

  add(a, b = 10) { a + b }
  greet(name, punct = "!", times = 1) {
    var s = "hi " + name + punct
    for (i in 1...times) s = s + " " + name
    return s
  }
}

var c = Calc.new()
System.print(c.add(5))
// expect: 15
System.print(c.add(5, 20))
// expect: 25
System.print(c.greet("bo"))
// expect: hi bo!
System.print(c.greet("bo", "?", 2))
// expect: hi bo? bo
