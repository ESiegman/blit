;; The modes and their names in assembly.
(define_mode_iterator ANYF [(SF "TARGET_HARD_FLOAT") (DF "TARGET_DOUBLE_FLOAT")])

(define_mode_attr fmt [(SF "s") (DF "d")])
