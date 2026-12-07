;; Predicates for the Rocket88.
;; Copyright (C) 2026 Free Software Foundation, Inc.
;;
;; This file is part of GCC.
;;
;; GCC is free software; you can redistribute it and/or modify it
;; under the terms of the GNU General Public License as published
;; by the Free Software Foundation; either version 3, or (at your
;; option) any later version.
;;
;; GCC is distributed in the hope that it will be useful, but WITHOUT
;; ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
;; or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
;; License for more details.
;;
;; You should have received a copy of the GNU General Public License
;; along with GCC; see the file COPYING3.  If not see
;; <http://www.gnu.org/licenses/>.

;; A pseudo-register (__r0-__r15), or a pseudo that will become one: what
;; operations other than moves take.  Never A, BC, DD or EE, which the
;; printed sequences use as scratch.
(define_predicate "r88_gpr_operand"
  (and (match_code "reg,subreg")
       (match_test "r88_gpr_operand_p (op)")))

(define_predicate "r88_gpr_or_const_operand"
  (ior (match_operand 0 "r88_gpr_operand")
       (match_code "const_int")))

;; A constant that fits an instruction's immediate bytes: a number, or a
;; symbol's address (lo() and hi())
(define_predicate "r88_imm_operand"
  (match_code "const_int,symbol_ref,label_ref,const"))

(define_predicate "r88_gpr_or_imm_operand"
  (ior (match_operand 0 "r88_gpr_operand")
       (match_operand 0 "r88_imm_operand")))

(define_predicate "r88_call_operand"
  (ior (match_code "symbol_ref")
       (match_operand 0 "r88_gpr_operand")))
