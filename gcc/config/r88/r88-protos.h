/* Prototypes for the Rocket88 port.
   Copyright (C) 2026 Free Software Foundation, Inc.

   This file is part of GCC.

   GCC is free software; you can redistribute it and/or modify it
   under the terms of the GNU General Public License as published
   by the Free Software Foundation; either version 3, or (at your
   option) any later version.

   GCC is distributed in the hope that it will be useful, but WITHOUT
   ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
   or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
   License for more details.

   You should have received a copy of the GNU General Public License
   along with GCC; see the file COPYING3.  If not see
   <http://www.gnu.org/licenses/>.  */

extern HOST_WIDE_INT r88_initial_elimination_offset (int, int);
extern rtx r88_entry_sp (void);
extern void r88_expand_prologue (void);
extern void r88_expand_epilogue (void);
extern void r88_output_labelref (FILE *, const char *);

extern void r88_register_pragmas (void);

#ifdef RTX_CODE
extern bool r88_gpr_operand_p (rtx);
extern const char *r88_output_move (rtx_insn *, rtx *, machine_mode);
extern void r88_final_prescan_insn (rtx_insn *, rtx *, int);
extern const char *r88_output_alu (rtx_insn *, rtx *, machine_mode, enum rtx_code);
extern const char *r88_output_unary (rtx_insn *, rtx *, machine_mode, enum rtx_code);
extern const char *r88_output_shift (rtx_insn *, rtx *, machine_mode, enum rtx_code);
extern const char *r88_output_extend (rtx_insn *, rtx *, bool);
extern const char *r88_output_cbranch (rtx_insn *, rtx *, machine_mode);
extern const char *r88_output_call (rtx_insn *, rtx);
extern const char *r88_output_sp_add (rtx_insn *, rtx *);
extern const char *r88_output_add_gpr_sp (rtx_insn *, rtx *);
extern bool r88_expand_alu (rtx *, machine_mode, enum rtx_code);
extern const char *r88_output_adjust_sp (rtx_insn *, HOST_WIDE_INT);
extern const char *r88_output_indirect_jump (rtx);
extern void r88_expand_far_move (rtx *, machine_mode);
extern bool r88_near_move_p (rtx *);
unsigned int r88_debugger_regno (unsigned int);
#ifdef RTX_CODE
bool r88_dwarf_whole_reg_p (const_rtx);
#endif

#endif
