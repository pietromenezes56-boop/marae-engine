// 'const' declares an immutable variable.
const a = "const"
System.print(a) // expect: const

const b
System.print(b) // expect: null

// 'const' works in local scopes.
var f = Fn.new {
  const c = 1
  return c
}
System.print(f.call()) // expect: 1
