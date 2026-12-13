# Liodas for VS Code

Syntax highlighting, snippets and editor configuration for the
[Liodas](https://github.com/pietromenezes56-boop/Liodas) programming language.

## Features

- Full TextMate grammar covering Liodas syntax:
  - keywords: `let`, `const`, `fn`, `func`, `class`, `construct`, `static`,
    `foreign`, `var`, `if`/`elif`/`else`, `while`, `for`, `repeat`/`until`,
    `break`, `continue`, `return`, `pass`, `import`, `is`, `as`, `in`,
    `super`, `this`
  - literals: `True`, `False`, `None`, `null`, `true`, `false`
  - operators: `=>` fat arrow, `..`/`...` ranges, `?` ternary, `and`/`or`/`not`
  - `#` attributes (including `#!` runtime access)
  - `: Type` annotations and `_field`/`__static` field declarations
  - strings: `"..."` with `\(...)` interpolation, `"""..."""` raw strings,
    `%(...)` interpolation
- Snippets for class, function, foreign method, for loop, module import
- Comments (`//`, `/* */`), bracket matching, auto-closing pairs

## Install

From source (no marketplace listing yet):

1. `git clone https://github.com/pietromenezes56-boop/Liodas`
2. In VS Code: **Extensions → ... → Install from VSIX** or open the
   `editors/vscode` folder and press **F5** to launch an Extension
   Development Host.

Files using the `.liodas` extension are automatically associated with the
`liodas` language.
