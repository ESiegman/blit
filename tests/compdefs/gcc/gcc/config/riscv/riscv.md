;; Machine description for RISC-V.

(define_c_enum "unspec" [
  UNSPEC_AUIPC
  UNSPEC_FLT_QUIET
])

(define_attr "type" "unknown,arith,fadd" (const_string "unknown"))

(include "predicates.md")
(include "iterators.md")

;;  ADDITION

(define_insn "add<mode>3"
  [(set (match_operand:ANYF            0 "register_operand" "=f")
	(plus:ANYF (match_operand:ANYF 1 "register_operand" " f")
		   (match_operand:ANYF 2 "arith_operand"    " f")))]
  "TARGET_HARD_FLOAT"
  "fadd.<fmt>\t%0,%1,%2"
  [(set_attr "type" "fadd")])

(define_insn "*addsi3_extended"
  [(set (match_operand:DI               0 "register_operand" "=r,r")
	(sign_extend:DI
	     (plus:SI (match_operand:SI 1 "register_operand" " r,r")
		      (match_operand:SI 2 "arith_operand"    " r,I"))))]
  "TARGET_64BIT"
{
  /* The immediate has an instruction of its own.  */
  return which_alternative == 0 ? "addw\t%0,%1,%2" : "addiw\t%0,%1,%2";
}
  [(set_attr "type" "arith")])

(define_split
  [(set (match_operand:DI 0 "register_operand")
	(match_operand:DI 1 "arith_operand"))]
  "reload_completed"
  [(set (match_dup 0) (match_dup 1))]
  "operands[1] = force_reg (DImode, operands[1]);")
