// `_name: Type` in a class body declares a field with a runtime type check.
class Point {
  _x: Num
  _y: Num

  construct new(x: Num, y: Num) {
    _x = x
    _y = y
  }

  sum() { _x + _y }
}

var p = Point.new(19, 23)
System.print(p.sum()) // expect: 42
