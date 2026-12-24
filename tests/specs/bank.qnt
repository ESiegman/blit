// Two clerks take money from one account: each looks at what is in it, and
// then takes 80 if there was that much. The bug: another may take it in
// between.
module bank {
  type Step = Look | Take | Done

  pure val CLERKS = Set("ann", "bob")

  var balance: int
  var seen: str -> int
  var phase: str -> Step

  action init = all {
    balance' = 100,
    seen' = CLERKS.mapBy(c => 0),
    phase' = CLERKS.mapBy(c => Look),
  }

  action look(c) = all {
    phase.get(c) == Look,
    seen' = seen.set(c, balance),
    phase' = phase.set(c, Take),
    balance' = balance,
  }

  action take(c) = all {
    phase.get(c) == Take,
    balance' = if (seen.get(c) >= 80) balance - 80 else balance,
    phase' = phase.set(c, Done),
    seen' = seen,
  }

  action step = {
    nondet c = CLERKS.oneOf()
    any { look(c), take(c) }
  }

  invariant neverBelowZero = balance >= 0

  run oneClerkTest = init.then(look("ann")).then(take("ann")).expect(balance == 20)
  run bothTest = init.then(look("ann")).then(look("bob")).then(take("ann")).then(take("bob")).expect(balance >= 0)
}
