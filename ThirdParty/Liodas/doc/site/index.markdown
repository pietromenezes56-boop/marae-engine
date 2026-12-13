^title

## Liodas is a small, fast, class-based concurrent scripting language

---

Think Smalltalk in a Lua-sized package with a dash of Erlang and wrapped up in
a familiar, modern [syntax][].

<pre class="snippet">
System.print("Hello, world!")

class Liodas {
  flyTo(city) {
    System.print("Flying to %(city)")
  }
}

var adjectives = Fiber.new {
  ["small", "clean", "fast"].each {|word| Fiber.yield(word) }
}

while (!adjectives.isDone) System.print(adjectives.call())
</pre>

 *  **Liodas is small.** The VM implementation is under [4,000 semicolons][src].
    You can skim the whole thing in an afternoon. It's *small*, but not
    *dense*. It is readable and [lovingly-commented][nan].

 *  **Liodas is fast.** A fast single-pass compiler to tight bytecode, and a
    compact object representation help Liodas [compete with other dynamic
    languages][perf].

 *  **Liodas is class-based.** There are lots of scripting languages out there,
    but many have unusual or non-existent object models. Liodas places
    [classes][] front and center.

 *  **Liodas is concurrent.** Lightweight [fibers][] are core to the execution
    model and let you organize your program into a flock of communicating
    coroutines.

 *  **Liodas is a scripting language.** Liodas is intended for embedding in
    applications. It has no dependencies, a small standard library,
    and [an easy-to-use C API][embedding]. It compiles cleanly as C99, C++98
    or anything later.

---

You can try it [in your browser][browser]!   
If you like the sound of this, [let's get started][started].    
Excited? You're also welcome to [get involved][contribute]!

[syntax]: syntax.html
[src]: https://github.com/liodas-lang/liodas/tree/main/src
[nan]: https://github.com/liodas-lang/liodas/blob/46c1ba92492e9257aba6418403161072d640cb29/src/liodas_value.h#L378-L433
[perf]: performance.html
[classes]: classes.html
[fibers]: concurrency.html
[embedding]: embedding
[started]: getting-started.html
[browser]: try
[contribute]: contributing.html
