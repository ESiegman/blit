// Commands of every kind: with a name of their own, twice the same, expecting
// something, and a run of a model that varies.
sig A { r: A -> A, nxt: lone A }
one sig Root in A {}
var sig On {}
fact { no a: A | a in a.nxt and always On' != On }
assert Ok { all a: A | a.nxt != a }
assert Off { eventually always no On }
c1: check Ok for 3
check Ok for 4 expect 0
check Off for 2
run { some A and no A } for 2
run show { some r and #A > 1 } for 3 expect 1
pred few { some nxt }
run few for 2 expect 0
