;; What every target's machine description has.
(define_register_constraint "r" "GENERAL_REGS"
  "Matches any general register.")

(define_memory_constraint "m"
  "Matches any valid memory."
  (match_code "mem"))
