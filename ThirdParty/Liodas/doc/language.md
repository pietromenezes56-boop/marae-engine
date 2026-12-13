# Liodas Language Reference

Liodas is a small, class-based, dynamically-typed scripting language. It is a
fork of [Wren](https://github.com/wren-lang/wren); this document covers the
whole language, with the Liodas additions highlighted.

- Files use the `.liodas` extension.
- Statements are terminated by newlines or `;`.
- Blocks use `{ }`.
- Comments: `//` line, `/* */` block.

## Values and variables

```liodas
var x = 10        // mutable variable
let y = 20        // immutable binding (Rust/Swift-style)
const PI = 3.14   // immutable; alias of let, idiomatic for constants
```

Both `let` and `const` create immutable bindings — assignment is a
compile-time error, including through captured upvalues. `const` is kept as
a familiar alias, especially for module-level constants.

## Type annotations

Annotations are **runtime-checked**, not static. They document intent and
catch mismatches early:

```liodas
var age: Num = 20
var name: String = "Ana"

fn add(a: Num, b: Num): Num {
  return a + b
}

class Pessoa {
  _nome: String
  _idade: Num
}

var f = (x: Num) => x * 2
```

A mismatch aborts with a runtime error at the point of assignment/call.
The type name resolves as a normal class, so user classes work too.

## Lambdas and functions

```liodas
var double = (x) => x * 2          // expression lambda
var triple = fn(x) { x * 3 }       // block lambda ('func' also works)

fn named(a, b) { return a + b }    // module-level function
```

Recursive lambdas need a named binding:

```liodas
var fib = Fn.new {|n| n < 2 ? n : fib.call(n-1) + fib.call(n-2) }
```

### Default parameters

```liodas
fn greet(name, punct = "!") { "hi %(name)%(punct)" }
fn connect(host, port = 8080, timeout = 30.0) { ... }
```

Defaults are **evaluated on every call** (unlike Python, where they're
evaluated once). Works on methods, constructors, and static methods.
Trailing-only: `f(a=1, b)` is an error. Defaults cannot capture local
variables of enclosing functions.

## Control flow

```liodas
if a { } elif b { } else { }       // elif = else-if

while cond { }                     // while
for x in seq { }                   // iterate sequences/ranges
repeat { } until cond              // do-while (body runs >= once)

for i in 1..10 { }                 // range iteration
for i in 0...10 { }                // exclusive range

while cond { } else { }            // else runs if NO break occurred
for x in seq { } else { }          // same for for-loops

break / continue                   // work in all loops incl. repeat
pass                               // no-op placeholder
```

## Operators and aliases

Both syntaxes work everywhere:

| Classic | Python-style |
|---|---|
| `&&` | `and` |
| `||` | `or` |
| `!` | `not` |
| `true` / `false` / `null` | `True` / `False` / `None` |

`in` is membership: `x in list`, `"bc" in "abc"`, `k in map`, `2 in 1..5`.
It desugars to `contains`.

String interpolation: `"value: \(expr)"` and `"value: %(expr)"`.

## Subscripts

```liodas
list[0] = value          // fast opcode path for List/Map
list[-1]                 // negative index
list[1..3]               // range slice -> new List
map["key"]               // missing key -> null
str[0]                   // 1-char string
```

## Core types

`Num` (double), `Bool`, `Null`, `String`, `List`, `Map`, `Range`, `Fn`,
`Fiber`, `Class`, `Module`.

```liodas
var list = [1, 2, 3]
var map = {"a": 1, "b": 2}
var range = 1..10        // inclusive; 1...10 exclusive
```

### List / Sequence

`add`, `addAll`, `insert`, `removeAt`, `clear`, `count`, `isEmpty`,
`contains`, `indexOf`, `join(sep)`, `sort`, `pop`, `shift`, `reverse`,
`fill`, `flatten`, `chunked(n)`, iteration, `+`, `*`.

Sequences also have: `all(f)`, `any(f)`, `find(f)`, `first`, `last`,
`map(f)`, `flatMap(f)`, `where(f)`, `skip(n)`, `take(n)`, `reduce`,
`sum`, `min`, `max`, `sorted()`, `sorted(comparer)`, `toList`.

`join` uses an O(n) C fast path when all elements are strings.

### String

`split`, `replace`, `trim`/`trimStart`/`trimEnd` (+ `chars` variants),
`strip`, `contains`, `indexOf`, `startsWith`, `endsWith`, `toLower`,
`toUpper`, `capitalize`, `padLeft(w, pad)`, `padRight(w, pad)`,
`reverse`, `removeAt(i)`, `isEmpty`, `isBlank`, `*` (repeat),
`bytes`/`codePoints` sequences.

### Num

Arithmetic, comparison, bitwise, `abs`, `sqrt`, `floor`, `ceil`,
`truncate`, `round`, `min`, `max`, `clamp`, `pow`, `sign`,
`isInteger`, `isNan`, `isInfinity`, `fraction`, `atan2`, trig,
`isEven`, `isOdd`, `toRadians`, `toDegrees`.

### Map

`{key: value}` literals, `[key]` access, `addAll`, `clear`, `count`,
`containsKey`, `remove`, `merge(other)`, `getOrDefault(key, fallback)`,
`keys`, `values`, `toString`. Iterating a map yields `MapEntry`
objects (`.key` / `.value`).

### StringBuilder

For incremental string building (avoids O(n²) `s = s + part`):

```liodas
var sb = StringBuilder.new()
sb.add(obj)          // appends obj.toString
sb.addString(str)    // appends raw string
sb.join(sep)         // join parts
sb.toString          // join with ""
sb.count             // number of parts
sb.clear()
```

### Map (continued)

Keys must be value types (num, bool, null, string, range, class).

### Fiber (coroutines)

```liodas
var f = Fiber.new { Fiber.yield(1); Fiber.yield(2) }
f.call()        // -> 1, then 2, then null when done
f.isDone
var err = f.try()   // resumes; returns the error object, or null
```

## Classes

```liodas
class Dog is Animal {
  construct new(name) { _name = name }
  speak() { "woof" }
  static create() { new("rex") }
}
```

- Single inheritance via `is`.
- Fields: `_name` (private-ish convention) or `name`.
- Methods: `foo()`, getters `foo`, setters `foo=(v)`, statics `static foo()`.
- `this`, `super.method()`.
- Field type annotations: `_x: Num`.

## Modules

```liodas
import "io" for File
import "engine" for Vec3       // may resolve to a native plugin!
```

Built-in modules: `io`, `os`, `timer`, `scheduler`, `worker`, `random`,
`meta`, `json`. Foreign/native classes come from plugins — see
[plugins.md](plugins.md).

```liodas
import "json" for Json
var data = Json.parse("{\"a\": 1}")
System.print(Json.stringify(data))
```

## Foreign classes (native plugins)

```liodas
foreign class Vec3 {
  foreign static new_(x, y, z)
  foreign dot(other)
  foreign length()
  foreign toString
}
```

The matching `vec3.dll`/`.so` is loaded on demand. Full docs:
[plugins.md](plugins.md).

## Differences from Wren (summary)

Added: `let`, `const`, `=>`/`fn`/`func` lambdas, `: Type` annotations,
`elif`, `pass`, `repeat...until`, `for/while...else`, `in`, default
parameters, Python aliases, `StringBuilder`, O(n) `join`, native plugins,
`io`/`os`/`timer`/`scheduler`/`worker` modules, WASM build.

Removed/renamed: `.wren` → `.liodas`, `WrenVM` → `LiodasVM`, all `wren*`
symbols → `liodas*`.
