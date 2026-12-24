// Two clerks take money from one account: each looks at what is in it, and
// then takes that. The bug: another may take it in between.
module bank

enum Step { Look, Take, Done }
sig Money {}
one sig Account { var holds: set Money }
some sig Clerk { var at: one Step, var seen: set Money }

pred init { Account.holds = Money and all c: Clerk | c.at = Look and no c.seen }

pred look[c: Clerk] {
  c.at = Look
  c.seen' = Account.holds and c.at' = Take
  all d: Clerk - c | d.seen' = d.seen and d.at' = d.at
  holds' = holds
}
pred take[c: Clerk] {
  c.at = Take
  some c.seen
  holds' = holds - Account->c.seen
  c.at' = Done
  c.seen' = c.seen
  all d: Clerk - c | d.seen' = d.seen and d.at' = d.at
}
pred idle { holds' = holds and at' = at and seen' = seen }

fact { init and always (idle or some c: Clerk | look[c] or take[c]) }

assert TakenOnce { always all disj a, b: Clerk | not (a.at = Done and b.at = Done and some a.seen & b.seen) }
check TakenOnce for 3 but exactly 2 Clerk, 5 steps
run { eventually Clerk.at = Done } for 3
