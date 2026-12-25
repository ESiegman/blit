-------------------------------- MODULE Fifo --------------------------------
(* A queue of a few words: one is put in at its end, one taken from its     *)
(* front, or both in one cycle.                                             *)
EXTENDS Integers, Sequences
CONSTANT Depth, Words
VARIABLES held, out

Byte == 0..255

Init == held = <<>> /\ out = 0
Push(w) == Len(held) < Depth /\ held' = Append(held, w) /\ UNCHANGED out
Pop == held /= <<>> /\ out' = Head(held) /\ held' = Tail(held)
Both(w) == held /= <<>> /\ out' = Head(held) /\ held' = Append(Tail(held), w)
Next == Pop \/ \E w \in Words : Push(w) \/ Both(w)
Spec == Init /\ [][Next]_<<held, out>>
NeverTooMany == Len(held) <= Depth
=============================================================================
