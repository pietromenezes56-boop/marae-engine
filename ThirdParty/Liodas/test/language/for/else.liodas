// `else` after a for loop runs when the loop completes without `break`.
for (i in 1..3) {
  System.print(i)
} else {
  System.print("done")
}
// expect: 1
// expect: 2
// expect: 3
// expect: done

// `break` skips the else block.
for (i in 1..10) {
  if i == 2 break
} else {
  System.print("unreachable")
}
System.print("after")
// expect: after
