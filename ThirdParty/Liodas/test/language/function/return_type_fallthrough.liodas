class Calc {
  construct new() {}
  maybe(): Num {
    if false {
      return 1
    }
  } // expect runtime error: Type mismatch: 'return value' must be Num
}

// Falling off the end returns null, which fails the Num check.
Calc.new().maybe()
