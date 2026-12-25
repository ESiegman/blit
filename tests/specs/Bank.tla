------------------------------- MODULE Bank -------------------------------
(* Two clerks take money from one account: each looks at what is in it,   *)
(* and then takes 80 if there was that much. The bug: another may take it   *)
(* in between. (The types are for Apalache.)                                *)
EXTENDS Integers

CONSTANT
  \* @type: Set(Str);
  Clerks
VARIABLES
  \* @type: Int;
  balance,
  \* @type: Str -> Int;
  seen,
  \* @type: Str -> Str;
  step

vars == <<balance, seen, step>>

Init ==
  /\ balance = 100
  /\ seen = [c \in Clerks |-> 0]
  /\ step = [c \in Clerks |-> "look"]

Look(c) ==
  /\ step[c] = "look"
  /\ seen' = [seen EXCEPT ![c] = balance]
  /\ step' = [step EXCEPT ![c] = "take"]
  /\ UNCHANGED balance

Take(c) ==
  /\ step[c] = "take"
  /\ IF seen[c] >= 80 THEN balance' = balance - 80 ELSE UNCHANGED balance
  /\ step' = [step EXCEPT ![c] = "done"]
  /\ UNCHANGED seen

Next == \E c \in Clerks : Look(c) \/ Take(c)

Spec == Init /\ [][Next]_vars

NeverBelowZero == balance >= 0
Finishes == <>(\A c \in Clerks : step[c] = "done")
===========================================================================
