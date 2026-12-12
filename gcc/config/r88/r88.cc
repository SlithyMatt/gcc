/* Subroutines for the Rocket88 (ROCKET88) 8-bit CPU.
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

/* Every instruction pattern is printed by a routine here as a sequence of
   real instructions.  Values live in the pseudo-registers __r0-__r15
   (memory), so each operation goes through A, and pointers through BC.

   A and BC are scratch, except where they hold an argument or a result
   around a call, at function entry or at a return.  A sequence that needs
   one of them while it is live saves it on the stack first, and allows
   for the bytes pushed in any offset from SP.  The flags are never live
   from one instruction to the next.  */

#define IN_TARGET_CODE 1

#include "config.h"
#include "system.h"
#include "coretypes.h"
#include "backend.h"
#include "target.h"
#include "rtl.h"
#include "tree.h"
#include "stringpool.h"
#include "attribs.h"
#include "df.h"
#include "regs.h"
#include "memmodel.h"
#include "tm_p.h"
#include "optabs.h"
#include "insn-config.h"
#include "flags.h"
#include "opts.h"
#include "emit-rtl.h"
#include "diagnostic-core.h"
#include "output.h"
#include "debug.h"
#include "stor-layout.h"
#include "varasm.h"
#include "calls.h"
#include "explow.h"
#include "expr.h"
#include "builtins.h"
#include "insn-attr.h"
#include "recog.h"
#include "tm-constrs.h"
#include "rtl-error.h"

/* This file should be included last.  */
#include "target-def.h"

/* ------------------------------------------------------------------------
   Options and attributes */

/* Per function: whether it reads the SP it was entered with (r88_entry_sp) */
struct GTY(()) machine_function
{
  bool entry_sp_used;
};

static struct machine_function *
r88_init_machine_status (void)
{
  return ggc_cleared_alloc<machine_function> ();
}

static void
r88_option_override (void)
{
  init_machine_status = r88_init_machine_status;
  /* Every function and object in its own section, for the bank packer
     and --gc-sections (DESIGN.md 7.2) */
  if (!OPTION_SET_P (flag_function_sections))
    flag_function_sections = 1;
  if (!OPTION_SET_P (flag_data_sections))
    flag_data_sections = 1;
  /* Static frames use R15 as their frame base. */
  flag_omit_frame_pointer = !flag_r88_static_frames;
  /* Address 0 is the program's first byte */
  flag_delete_null_pointer_checks = 0;
  flag_unwind_tables = 0;
  flag_asynchronous_unwind_tables = 0;
}

static tree
r88_handle_fndecl_attribute (tree *node, tree name, tree args,
			     int, bool *no_add_attrs)
{
  if (TREE_CODE (*node) != FUNCTION_DECL)
    {
      warning (OPT_Wattributes, "%qE attribute only applies to functions",
	       name);
      *no_add_attrs = true;
      return NULL_TREE;
    }
  if (is_attribute_p ("bank", name))
    {
      tree page = TREE_VALUE (args);
      if (TREE_CODE (page) != INTEGER_CST || tree_int_cst_sgn (page) < 0)
	{
	  error ("the argument of %qE must be a page number", name);
	  *no_add_attrs = true;
	}
    }
  return NULL_TREE;
}

static const struct attribute_spec::exclusions r88_fixed_exclusions[] =
{
  { "bank", true, false, false },
  { NULL, false, false, false }
};

static const struct attribute_spec::exclusions r88_bank_exclusions[] =
{
  { "fixed", true, false, false },
  { NULL, false, false, false }
};

TARGET_GNU_ATTRIBUTES (r88_attribute_table,
{
  /* { name, min_len, max_len, decl_req, type_req, fn_type_req,
       affects_type_identity, handler, exclude } */
  { "fixed", 0, 0, true, false, false, false, r88_handle_fndecl_attribute,
    r88_fixed_exclusions },
  { "bank", 1, 1, true, false, false, false, r88_handle_fndecl_attribute,
    r88_bank_exclusions },
});

static bool r88_decl_has_stack_arguments (tree);

/* fixed and bank(P) put a function in .text.fixed.<name> or
   .text.bank<P>.<name>, which the bank packer reads (DESIGN.md 7.2).  A
   function with stack arguments is fixed as well: a bank stub, between its
   caller and it, would move them (ABI.md 3.1).  */
static void
r88_unique_section (tree decl, int reloc)
{
  if (TREE_CODE (decl) == FUNCTION_DECL)
    {
      const char *name
	= targetm.strip_name_encoding (IDENTIFIER_POINTER
				       (DECL_ASSEMBLER_NAME (decl)));
      tree attr = lookup_attribute ("bank", DECL_ATTRIBUTES (decl));
      bool stack_args = r88_decl_has_stack_arguments (decl);
      if (attr && stack_args)
	error_at (DECL_SOURCE_LOCATION (decl),
		  "%qD has arguments on the stack, so it cannot be in a code "
		  "bank", decl);
      if (lookup_attribute ("fixed", DECL_ATTRIBUTES (decl)) || stack_args)
	{
	  set_decl_section_name (decl, ACONCAT ((".text.fixed.", name, NULL)));
	  return;
	}
      if (attr)
	{
	  char page[24];
	  sprintf (page, "%d",
		   (int) TREE_INT_CST_LOW (TREE_VALUE (TREE_VALUE (attr))));
	  set_decl_section_name (decl, ACONCAT ((".text.bank", page, ".",
						 name, NULL)));
	  return;
	}
    }
  default_unique_section (decl, reloc);
}

/* Names that gas would read as a register or an operator are quoted */
void
r88_output_labelref (FILE *f, const char *name)
{
  static const char *const reserved[] =
    { "a", "b", "c", "p", "bc", "dd", "ee", "lo", "hi", "page" };
  name = targetm.strip_name_encoding (name);
  for (const char *r : reserved)
    if (!strcasecmp (name, r))
      {
	fprintf (f, "\"%s\"", name);
	return;
      }
  fputs (name, f);
}

/* ------------------------------------------------------------------------
   Registers */

static unsigned int
r88_hard_regno_nregs (unsigned int regno, machine_mode mode)
{
  if (regno >= R88_SP)
    return 1;
  return GET_MODE_SIZE (mode);
}

static bool
r88_hard_regno_mode_ok (unsigned int regno, machine_mode mode)
{
  unsigned int size = GET_MODE_SIZE (mode);
  if (regno >= R88_SP)
    return mode == Pmode;
  if (regno == R88_A)
    return size == 1;
  if (R88_ARG_REG_P (regno))
    return regno % 2 == 0 && regno + size <= R88_A;
  if (size == 1)
    return true;
  return (regno - R88_R0) % 2 == 0 && regno + size <= R88_A;
}

static bool
r88_modes_tieable_p (machine_mode, machine_mode)
{
  return true;
}

static bool
r88_class_likely_spilled_p (reg_class_t rclass)
{
  return rclass != GENERAL_REGS && rclass != POINTER_REGS
	 && rclass != ALL_REGS;
}

static reg_class_t
r88_preferred_reload_class (rtx, reg_class_t rclass)
{
  if (reg_class_subset_p (GENERAL_REGS, rclass))
    return GENERAL_REGS;
  return rclass;
}

/* A pseudo-register, or a pseudo: not A, BC, DD, EE or SP */
bool
r88_gpr_operand_p (rtx op)
{
  if (SUBREG_P (op))
    op = SUBREG_REG (op);
  if (!REG_P (op))
    return false;
  unsigned int r = REGNO (op);
  return r >= FIRST_PSEUDO_REGISTER || R88_GPR_P (r);
}

/* ------------------------------------------------------------------------
   Addresses and constants */

static bool
r88_base_reg_p (rtx x, bool strict)
{
  if (!REG_P (x) || GET_MODE (x) != Pmode)
    return false;
  unsigned int r = REGNO (x);
  if (strict)
    return REGNO_OK_FOR_BASE_P (r);
  return r >= FIRST_PSEUDO_REGISTER || R88_BASE_REGNO_P (r);
}

static bool
r88_legitimate_address_p (machine_mode, rtx x, bool strict, code_helper)
{
  if (CONSTANT_ADDRESS_P (x))
    return true;
  if (r88_base_reg_p (x, strict))
    return true;
  if (GET_CODE (x) == PLUS && r88_base_reg_p (XEXP (x, 0), strict)
      && CONST_INT_P (XEXP (x, 1)))
    return true;
  return false;
}

/* __far (ADDR_SPACE_FAR): 32-bit linear addresses (DESIGN.md 7.3), which
   no instruction takes: r88_expand_far_move turns a far load or store into
   a call to a __far_read or __far_write helper, which takes the address in
   a register pair.  */

static scalar_int_mode
r88_addr_space_pointer_mode (addr_space_t as)
{
  return as == ADDR_SPACE_FAR ? SImode : HImode;
}

static bool
r88_addr_space_valid_pointer_mode (scalar_int_mode mode, addr_space_t as)
{
  return mode == r88_addr_space_pointer_mode (as);
}

static bool
r88_addr_space_legitimate_address_p (machine_mode mode, rtx x, bool strict,
				     addr_space_t as, code_helper ch)
{
  if (as == ADDR_SPACE_FAR)
    return REG_P (x) && GET_MODE (x) == SImode
	   && (!strict || r88_base_reg_p (x, true));
  return r88_legitimate_address_p (mode, x, strict, ch);
}

static rtx
r88_addr_space_legitimize_address (rtx x, rtx, machine_mode, addr_space_t as)
{
  if (as == ADDR_SPACE_FAR)
    return force_reg (SImode, x);
  return x;
}

/* A near pointer is a far one to the same place in the first 64 KB */
static bool
r88_addr_space_subset_p (addr_space_t subset, addr_space_t superset)
{
  return subset == superset
	 || (ADDR_SPACE_GENERIC_P (subset) && superset == ADDR_SPACE_FAR);
}

/* Near to far: zero-extend; far to near: the low 16 bits (as Clang) */
static rtx
r88_addr_space_convert (rtx op, tree from_type, tree to_type)
{
  addr_space_t from = TYPE_ADDR_SPACE (TREE_TYPE (from_type));
  addr_space_t to = TYPE_ADDR_SPACE (TREE_TYPE (to_type));
  if (from == to)
    return op;
  if (to == ADDR_SPACE_FAR)
    return convert_modes (SImode, HImode, op, true);
  return convert_modes (HImode, SImode, op, true);
}

/* A far address in data (a far pointer's initializer, or one in the
   constant pool) is 4 bytes: R_R88_32.  default_assemble_integer takes
   nothing wider than a word or a near pointer.  */
static bool
r88_assemble_integer (rtx x, unsigned int size, int aligned_p)
{
  if (size == 4 && (GET_CODE (x) == SYMBOL_REF || GET_CODE (x) == LABEL_REF
		    || GET_CODE (x) == CONST))
    {
      assemble_integer_with_op ("\t.4byte\t", x);
      return true;
    }
  return default_assemble_integer (x, size, aligned_p);
}

static bool
r88_far_mem_p (rtx x)
{
  return MEM_P (x) && MEM_ADDR_SPACE (x) == ADDR_SPACE_FAR;
}

/* Whether a move's operands are ones the move patterns take: not far */
bool
r88_near_move_p (rtx *operands)
{
  return !r88_far_mem_p (operands[0]) && !r88_far_mem_p (operands[1]);
}

/* Far variables go in .far.rodata or .far.data (each in its own with
   -fdata-sections), which the board's linker script places at linear
   addresses past the first 64 KB */
static void
r88_encode_section_info (tree decl, rtx rtl, int first)
{
  default_encode_section_info (decl, rtl, first);
  if (first && VAR_P (decl) && (TREE_STATIC (decl) || DECL_EXTERNAL (decl))
      && TYPE_ADDR_SPACE (TREE_TYPE (decl)) == ADDR_SPACE_FAR
      && !DECL_SECTION_NAME (decl) && !DECL_EXTERNAL (decl))
    {
      const char *name
	= targetm.strip_name_encoding (IDENTIFIER_POINTER
				       (DECL_ASSEMBLER_NAME (decl)));
      bool ro = TREE_READONLY (decl) && !TREE_THIS_VOLATILE (decl);
      const char *sec = ro ? ".far.rodata" : ".far.data";
      set_decl_section_name (decl, flag_data_sections
				   ? ACONCAT ((sec, ".", name, NULL)) : sec);
    }
}

static bool
r88_legitimate_constant_p (machine_mode mode, rtx x)
{
  if (CONST_INT_P (x))
    return true;
  if (GET_CODE (x) == SYMBOL_REF || GET_CODE (x) == LABEL_REF
      || GET_CODE (x) == CONST)
    return GET_MODE_SIZE (mode) <= 2;
  return false;
}

/* ------------------------------------------------------------------------
   Arguments and results (ABI.md 3) */

static int
r88_arg_size (const function_arg_info &arg)
{
  return arg.type ? int_size_in_bytes (arg.type) : GET_MODE_SIZE (arg.mode);
}

/* Aggregates of 3 bytes or more go by reference (ABI.md 3.1); so do the
   rare small ones without an integer mode */
static bool
r88_pass_by_reference (cumulative_args_t, const function_arg_info &arg)
{
  int size = r88_arg_size (arg);
  return size < 0 || (arg.aggregate_type_p () && size > 2)
	 || (arg.mode == BLKmode && size > 0);
}

/* A complex char in the place at REGNO: a 16-bit integer, the real part in
   its low byte, as one HImode piece, since a place can't hold the imaginary
   part's byte alone */
static rtx
r88_complex_char (unsigned int regno)
{
  rtx piece = gen_rtx_EXPR_LIST (VOIDmode, gen_rtx_REG (HImode, regno),
				 const0_rtx);
  return gen_rtx_PARALLEL (CQImode, gen_rtvec (1, piece));
}

/* Where ARG goes: A, a 16-bit place, or the stack (NULL). *PLACES is the
   number of 16-bit places it takes.  */
static rtx
r88_arg_place (CUMULATIVE_ARGS *cum, const function_arg_info &arg,
	       bool *in_a, int *places)
{
  *in_a = false;
  *places = 0;
  if (arg.end_marker_p () || !arg.named || cum->stack)
    return NULL_RTX;
  int size = r88_arg_size (arg);
  if (size <= 0)
    return NULL_RTX;
  machine_mode mode = arg.mode;
  if (size == 1 && !cum->a_used)
    {
      *in_a = true;
      return gen_rtx_REG (mode, R88_A);
    }
  int need = (size + 1) / 2;
  if (cum->place + need > R88_PLACES)
    return NULL_RTX;
  *places = need;
  if (mode == CQImode)
    return r88_complex_char (2 * cum->place);
  return gen_rtx_REG (mode, 2 * cum->place);
}

static rtx
r88_function_arg (cumulative_args_t cum_v, const function_arg_info &arg)
{
  bool in_a;
  int places;
  return r88_arg_place (get_cumulative_args (cum_v), arg, &in_a, &places);
}

static void
r88_function_arg_advance (cumulative_args_t cum_v,
			  const function_arg_info &arg)
{
  CUMULATIVE_ARGS *cum = get_cumulative_args (cum_v);
  bool in_a;
  int places;
  if (!arg.named || cum->stack)
    return;
  rtx reg = r88_arg_place (cum, arg, &in_a, &places);
  if (!reg)
    cum->stack = true;
  else if (in_a)
    cum->a_used = true;
  else
    cum->place += places;
}

/* Whether FNDECL has arguments on the stack: it is variadic, or they don't
   all fit in the places, as the hooks above give them out (with the hidden
   first argument for a result in memory, and by reference what goes by
   reference).  Known before its parameters are laid out.  */
static bool
r88_decl_has_stack_arguments (tree fndecl)
{
  tree fntype = TREE_TYPE (fndecl);
  if (stdarg_p (fntype))
    return true;
  CUMULATIVE_ARGS cum = {};
  cumulative_args_t cum_v = pack_cumulative_args (&cum);
  auto place = [&] (function_arg_info &arg)
    {
      bool on_stack = r88_arg_size (arg) > 0
		      && !r88_function_arg (cum_v, arg);
      r88_function_arg_advance (cum_v, arg);
      return on_stack;
    };
  if (aggregate_value_p (TREE_TYPE (fntype), fntype))
    {
      function_arg_info ret (build_pointer_type (TREE_TYPE (fntype)), true);
      if (place (ret))
	return true;
    }
  for (tree parm = DECL_ARGUMENTS (fndecl); parm; parm = DECL_CHAIN (parm))
    if (TREE_CODE (parm) == PARM_DECL)
      {
	function_arg_info arg (DECL_ARG_TYPE (parm), true);
	apply_pass_by_reference_rules (&cum, arg);
	if (place (arg))
	  return true;
      }
  return false;
}

/* Structs and unions of more than 4 bytes are returned through a pointer
   (sret); scalars of up to 8 bytes in BC, DD, EE and __r0 (ABI.md 4) */
static bool
r88_return_in_memory (const_tree type, const_tree)
{
  HOST_WIDE_INT size = int_size_in_bytes (type);
  if (size < 0)
    return true;
  /* A vector without an integer mode (of floating-point elements, or too
     big) is a struct of its size, as it is when it is an argument
     (ABI.md 3.3) */
  if (AGGREGATE_TYPE_P (type) || TYPE_MODE (type) == BLKmode)
    return size > 4;
  return size > 8;
}

static rtx
r88_value (machine_mode mode, int size)
{
  if (size == 1)
    return gen_rtx_REG (mode == BLKmode ? QImode : mode, R88_A);
  if (mode == BLKmode)
    mode = size <= 2 ? HImode : SImode;
  if (mode == CQImode)
    return r88_complex_char (R88_C);
  return gen_rtx_REG (mode, R88_C);
}

static rtx
r88_function_value (const_tree type, const_tree, bool)
{
  return r88_value (TYPE_MODE (type), int_size_in_bytes (type));
}

static rtx
r88_libcall_value (machine_mode mode, const_rtx)
{
  return r88_value (mode, GET_MODE_SIZE (mode));
}

static bool
r88_function_value_regno_p (const unsigned int regno)
{
  return regno == R88_A || regno == R88_C;
}

/* ------------------------------------------------------------------------
   Frames.  From SP up: the outgoing arguments, the locals, the saved
   callee-saved pseudo-registers, the return address, the incoming stack
   arguments (where the argument pointer points).  */

static bool
r88_save_reg_p (int n)
{
  int r = R88_R (n);
  if (n == 15 && frame_pointer_needed)
    return true;
  return n >= 8 && (df_regs_ever_live_p (r) || df_regs_ever_live_p (r + 1));
}

static int
r88_saved_size (void)
{
  int size = 0;
  for (int n = 8; n < 16; n++)
    if (r88_save_reg_p (n))
      size += 2;
  return size;
}

static bool
r88_function_has_stack_arguments (void)
{
  return r88_decl_has_stack_arguments (current_function_decl);
}

static bool
r88_static_frame_active (void)
{
  return flag_r88_static_frames && !cfun->calls_alloca
    && !lookup_attribute ("interrupt", DECL_ATTRIBUTES (current_function_decl))
    && !r88_function_has_stack_arguments ()
    && !cfun->machine->entry_sp_used;
}

/* The CFA, the value SP had before the JSR, for __builtin_frame_address and
   __builtin_return_address (r88.h): the argument pointer.  A static frame
   needs the frame pointer, which keeps the argument pointer from being
   eliminated to SP, so a function that uses it has a dynamic frame, as one
   with stack arguments does.  */
rtx
r88_entry_sp (void)
{
  cfun->machine->entry_sp_used = true;
  return arg_pointer_rtx;
}

static HOST_WIDE_INT
r88_frame_size (void)
{
  return crtl->outgoing_args_size + get_frame_size () + r88_saved_size ();
}

HOST_WIDE_INT
r88_initial_elimination_offset (int from, int to)
{
  if (from == FRAME_POINTER_REGNUM)
    {
      if (r88_static_frame_active () && to == HARD_FRAME_POINTER_REGNUM)
	return 0;
      return crtl->outgoing_args_size;
    }
  if (r88_static_frame_active () && to == STACK_POINTER_REGNUM)
    {
      return crtl->outgoing_args_size.to_constant () + 2;
    }
  /* The argument pointer: past the frame and the return address */
  return r88_frame_size () + 2;
}

static bool
r88_can_eliminate (const int from, const int to)
{
  if (r88_static_frame_active ())
    {
      bool can = (from == ARG_POINTER_REGNUM && to == STACK_POINTER_REGNUM)
	|| (from == FRAME_POINTER_REGNUM && to == HARD_FRAME_POINTER_REGNUM);
      return can;
    }
  return to == HARD_FRAME_POINTER_REGNUM || !frame_pointer_needed;
}

static const char *
r88_frame_symbol_name (void)
{
  char name[64];
  snprintf (name, sizeof (name), ".LR88_frame_%u",
	    DECL_UID (current_function_decl));
  return ggc_strdup (name);
}

static rtx
r88_frame_base (void)
{
  return gen_rtx_SYMBOL_REF (Pmode, r88_frame_symbol_name ());
}

static rtx
r88_saved_slot (int i)
{
  HOST_WIDE_INT off = crtl->outgoing_args_size + get_frame_size () + 2 * i;
  if (r88_static_frame_active ())
    return gen_frame_mem (HImode,
			  plus_constant (Pmode, r88_frame_base (), off));
  return gen_frame_mem (HImode, plus_constant (Pmode, stack_pointer_rtx, off));
}

/* Whether the CFA is from the frame pointer, from when the prologue sets it
   to the epilogue: alloca moves SP.  Other functions may have a frame
   pointer (all do with -mstatic-frames), but SP does as well for them, and
   it is right even if a static frame's function has saved __r15, which the
   call-frame information can't tell.  */
static bool
r88_cfa_from_fp_p (void)
{
  return frame_pointer_needed && cfun->calls_alloca;
}

/* ------------------------------------------------------------------------
   Registers in DWARF (r88.h) */

unsigned int
r88_debugger_regno (unsigned int regno)
{
  switch (regno)
    {
    case R88_C: return 2;
    case R88_B: return 1;
    case R88_DD: case R88_DD + 1: return 3;
    case R88_EE: case R88_EE + 1: return 4;
    case R88_A: return 0;
    case R88_SP: return 5;
    }
  if (R88_GPR_P (regno))
    return 16 + (regno - R88_R0) / 2;
  return regno;
}

/* Whether REG is all of a DWARF register, no more and no less */
bool
r88_dwarf_whole_reg_p (const_rtx reg)
{
  unsigned int regno = REGNO (reg);
  int size = GET_MODE_SIZE (GET_MODE (reg));
  if (regno == R88_A || regno == R88_B || regno == R88_C)
    return size == 1;
  if (regno == R88_DD || regno == R88_EE || regno == R88_SP)
    return size == 2;
  return R88_GPR_P (regno) && (regno - R88_R0) % 2 == 0 && size == 2;
}

/* How a value in hard registers from REG on lies in DWARF registers: C and
   B are a byte each, and DD, EE and __rN two, of which a value may have
   either byte.  NULL if REG is all of one register of one byte (A, B, C) or
   SP.  */
static rtx
r88_dwarf_register_span (rtx reg)
{
  unsigned int regno = REGNO (reg);
  if (regno >= FIRST_PSEUDO_REGISTER || regno == R88_A || regno >= R88_SP
      || ((regno == R88_B || regno == R88_C)
	  && GET_MODE_SIZE (GET_MODE (reg)) == 1))
    return NULL_RTX;
  rtx pieces[8];
  int n = 0;
  int size = GET_MODE_SIZE (GET_MODE (reg));
  for (int byte = 0; byte < size && n < 8; )
    {
      unsigned int r = regno + byte;
      bool word = (r == R88_DD || r == R88_EE
		   || (R88_GPR_P (r) && (r - R88_R0) % 2 == 0))
		  && byte + 2 <= size;
      pieces[n++] = gen_rtx_REG (word ? HImode : QImode, r);
      byte += word ? 2 : 1;
    }
  rtvec v = gen_rtvec_v (n, pieces);
  return gen_rtx_PARALLEL (VOIDmode, v);
}

/* Tell the call-frame information what INSN does, with a note */
static void
r88_frame_note (rtx_insn *insn, enum reg_note kind, rtx what)
{
  RTX_FRAME_RELATED_P (insn) = 1;
  add_reg_note (insn, kind, what);
}

void
r88_expand_prologue (void)
{
  HOST_WIDE_INT size = r88_frame_size ();
  HOST_WIDE_INT stack_size = size;
  if (r88_static_frame_active ())
    stack_size = crtl->outgoing_args_size.to_constant ();
  if (stack_size)
    {
      rtx_insn *insn = emit_insn (gen_r88_adjust_sp (GEN_INT (-stack_size)));
      RTX_FRAME_RELATED_P (insn) = 1;
    }
  int i = 0;
  for (int n = 8; n < 16; n++)
    if (r88_save_reg_p (n))
      {
	rtx slot = r88_saved_slot (i++);
	rtx reg = gen_rtx_REG (HImode, R88_R (n));
	rtx_insn *insn = emit_move_insn (slot, reg);
	/* A static frame's slots aren't anywhere from the CFA */
	if (!r88_static_frame_active ())
	  r88_frame_note (insn, REG_CFA_OFFSET, gen_rtx_SET (slot, reg));
      }
  if (frame_pointer_needed)
    {
      if (r88_static_frame_active ())
	emit_move_insn (hard_frame_pointer_rtx,
			plus_constant (Pmode, r88_frame_base (),
				       crtl->outgoing_args_size));
      else
	{
	  rtx_insn *insn = emit_move_insn (hard_frame_pointer_rtx,
					   stack_pointer_rtx);
	  if (r88_cfa_from_fp_p ())
	    r88_frame_note (insn, REG_CFA_DEF_CFA,
			    plus_constant (Pmode, hard_frame_pointer_rtx,
					   size + 2));
	}
    }
}

void
r88_expand_epilogue (void)
{
  HOST_WIDE_INT size = r88_frame_size ();
  bool Static = r88_static_frame_active ();
  if (frame_pointer_needed && !Static)
    {
      rtx_insn *insn = emit_move_insn (stack_pointer_rtx,
				       hard_frame_pointer_rtx);
      if (r88_cfa_from_fp_p ())
	r88_frame_note (insn, REG_CFA_DEF_CFA,
			plus_constant (Pmode, stack_pointer_rtx, size + 2));
    }
  int i = 0;
  for (int n = 8; n < 16; n++)
    if (r88_save_reg_p (n))
      {
	rtx reg = gen_rtx_REG (HImode, R88_R (n));
	rtx_insn *insn = emit_move_insn (reg, r88_saved_slot (i++));
	if (!Static)
	  r88_frame_note (insn, REG_CFA_RESTORE, reg);
      }
  HOST_WIDE_INT stack_size = size;
  if (Static)
    stack_size = crtl->outgoing_args_size.to_constant ();
  if (stack_size)
    {
      rtx_insn *insn = emit_insn (gen_r88_adjust_sp (GEN_INT (stack_size)));
      RTX_FRAME_RELATED_P (insn) = 1;
    }
  emit_jump_insn (gen_return_internal ());
}

static bool
r88_has_indirect_call (void)
{
  for (rtx_insn *insn = get_insns (); insn; insn = NEXT_INSN (insn))
    if (CALL_P (insn))
      {
	rtx call = get_call_rtx_from (insn);
	if (!call || !MEM_P (XEXP (call, 0))
	    || !SYMBOL_REF_P (XEXP (XEXP (call, 0), 0)))
	  return true;
      }
  return false;
}

static void
r88_asm_function_end_prologue (FILE *file)
{
  if (!flag_r88_static_frames)
    return;

  bool Static = r88_static_frame_active ();
  HOST_WIDE_INT size = Static ? r88_frame_size () : 0;
  unsigned int flags = Static ? 1 : 0;
  if (r88_has_indirect_call ())
    flags |= 2;
  tree attrs = DECL_ATTRIBUTES (current_function_decl);
  if (lookup_attribute ("interrupt", attrs))
    flags |= 4;

  if (size)
    {
      fprintf (file, "\t.pushsection .r88.frame.%u,\"aw\",@nobits\n",
	       DECL_UID (current_function_decl));
      assemble_name (file, r88_frame_symbol_name ());
      fputs (":\n", file);
      fprintf (file, "\t.space\t%ld\n", (long) size);
      fputs ("\t.popsection\n", file);
    }
  fputs ("\t.pushsection .r88.callgraph,\"\",@progbits\n", file);
  fputs ("\t.4byte\t", file);
  assemble_name (file, IDENTIFIER_POINTER (DECL_ASSEMBLER_NAME (current_function_decl)));
  fputc ('\n', file);
  fputs ("\t.4byte\t", file);
  if (size)
    assemble_name (file, r88_frame_symbol_name ());
  else
    fputc ('0', file);
  fprintf (file, "\n\t.4byte\t%ld\n\t.4byte\t%u\n\t.popsection\n",
	   (long) size, flags);
}

static bool
r88_frame_pointer_required (void)
{
  return r88_static_frame_active ();
}

/* ------------------------------------------------------------------------
   Printing.  The routines below print an insn as real instructions. */

static int r88_pushed;		/* Bytes the current sequence has pushed */
static int r88_label_count;

/* The call-frame information that final writes takes effect after a whole
   insn, which can be many instructions.  This adds to it in the middle of
   one: the instruction just printed moved SP down by N, so the CFA is N
   further from it.  An insn's adjustments must come to nothing at its end,
   as final may save the state there (.cfi_remember_state) before it makes
   its own change.

   While the CFA is from the frame pointer (see r88_cfa_from_fp_p), that
   is, outside the prologue and epilogue, SP doesn't matter.  */

static HOST_WIDE_INT r88_cfa_adjusted;

static void
r88_cfa_adjust (HOST_WIDE_INT n)
{
  r88_cfa_adjusted += n;
  if (n == 0 || !dwarf2out_do_frame () || !dwarf2out_do_cfi_asm ())
    return;
  if (r88_cfa_from_fp_p ()
      && !(current_output_insn && RTX_FRAME_RELATED_P (current_output_insn)))
    return;
  fprintf (asm_out_file, "\t.cfi_adjust_cfa_offset "
	   HOST_WIDE_INT_PRINT_DEC "\n", n);
}

static void ATTRIBUTE_PRINTF_1
emit (const char *fmt, ...)
{
  va_list ap;
  va_start (ap, fmt);
  fputc ('\t', asm_out_file);
  vfprintf (asm_out_file, fmt, ap);
  fputc ('\n', asm_out_file);
  va_end (ap);

  /* Pushes and pulls are all of one byte */
  if (startswith (fmt, "ph"))
    r88_cfa_adjust (1);
  else if (startswith (fmt, "pl"))
    r88_cfa_adjust (-1);
}

static int
new_label (void)
{
  return ++r88_label_count;
}

static void
place_label (int n)
{
  fprintf (asm_out_file, ".LR88_%d:\n", n);
}

/* One byte an instruction can name: memory (a pseudo-register byte, or an
   absolute address plus an offset), a constant, or A, B or C */
struct r88_byte
{
  enum kind { MEMORY, IMM, REG_A, REG_B, REG_C } k;
  int gpr;		/* MEMORY: the pseudo-register byte, 0-31, or -1 */
  rtx addr;		/* MEMORY: an absolute address; IMM: a symbol */
  int off;		/* Added to addr */
  int value;		/* IMM: a number's byte */
  bool hi;		/* IMM: hi() of the symbol rather than lo() */
};

static bool
r88_absolute_mem_p (rtx x)
{
  return MEM_P (x) && CONSTANT_ADDRESS_P (XEXP (x, 0));
}

static r88_byte
byte_of (rtx x, int i)
{
  r88_byte b = {};
  b.gpr = -1;
  if (SUBREG_P (x))
    x = simplify_gen_subreg (GET_MODE (x), SUBREG_REG (x),
			     GET_MODE (SUBREG_REG (x)), SUBREG_BYTE (x));
  switch (GET_CODE (x))
    {
    case REG:
      {
	unsigned int r = REGNO (x);
	if (R88_GPR_P (r))
	  {
	    b.k = r88_byte::MEMORY;
	    b.gpr = r - R88_R0 + i;
	    return b;
	  }
	if (r == R88_A)
	  {
	    gcc_assert (i == 0);
	    b.k = r88_byte::REG_A;
	    return b;
	  }
	if (r == R88_C || r == R88_B)
	  {
	    b.k = (r + i) == R88_C ? r88_byte::REG_C : r88_byte::REG_B;
	    return b;
	  }
	gcc_unreachable ();
      }
    case CONST_INT:
      b.k = r88_byte::IMM;
      b.value = (INTVAL (x) >> (8 * i)) & 0xff;
      return b;
    case SYMBOL_REF:
    case LABEL_REF:
    case CONST:
      b.k = r88_byte::IMM;
      b.addr = x;
      b.hi = i == 1;
      return b;
    case MEM:
      gcc_assert (r88_absolute_mem_p (x));
      b.k = r88_byte::MEMORY;
      b.addr = XEXP (x, 0);
      b.off = i;
      return b;
    default:
      gcc_unreachable ();
    }
}

static void
print_addr (rtx addr, int off)
{
  /* sym+K+OFF as sym+(K+OFF): the assembler takes one offset */
  if (GET_CODE (addr) == CONST && GET_CODE (XEXP (addr, 0)) == PLUS
      && CONST_INT_P (XEXP (XEXP (addr, 0), 1)))
    {
      off += INTVAL (XEXP (XEXP (addr, 0), 1));
      addr = XEXP (XEXP (addr, 0), 0);
    }
  output_addr_const (asm_out_file, addr);
  if (off < 0)
    fprintf (asm_out_file, "-%d", -off);
  else if (off)
    fprintf (asm_out_file, "+%d", off);
}

static void
print_gpr_byte (int gpr)
{
  fprintf (asm_out_file, "__r%d%s", gpr / 2, gpr % 2 ? "+1" : "");
}

/* MNEMONIC with B as its operand: "lda __r3+1", "add #$12", "ora b" */
static void
op (const char *mnemonic, const r88_byte &b)
{
  fprintf (asm_out_file, "\t%s\t", mnemonic);
  switch (b.k)
    {
    case r88_byte::MEMORY:
      if (b.gpr >= 0)
	print_gpr_byte (b.gpr);
      else
	print_addr (b.addr, b.off);
      break;
    case r88_byte::IMM:
      if (b.addr)
	{
	  fputs (b.hi ? "#hi(" : "#lo(", asm_out_file);
	  output_addr_const (asm_out_file, b.addr);
	  fputc (')', asm_out_file);
	}
      else
	fprintf (asm_out_file, "#$%02X", b.value);
      break;
    case r88_byte::REG_A:
      fputc ('a', asm_out_file);
      break;
    case r88_byte::REG_B:
      fputc ('b', asm_out_file);
      break;
    case r88_byte::REG_C:
      fputc ('c', asm_out_file);
      break;
    }
  fputc ('\n', asm_out_file);
}

static void
load_a (const r88_byte &b)
{
  if (b.k != r88_byte::REG_A)
    op ("lda", b);
}

static void
store_a (const r88_byte &b)
{
  switch (b.k)
    {
    case r88_byte::MEMORY:
      op ("sta", b);
      return;
    case r88_byte::REG_A:
      return;
    case r88_byte::REG_B:
      emit ("ldb\ta");
      return;
    case r88_byte::REG_C:
      emit ("ldc\ta");
      return;
    default:
      gcc_unreachable ();
    }
}

/* Whether REG is read on some path from START before it is set: the
   insns from START on, through labels, and into the targets of jumps.
   SEEN holds the labels already searched; BUDGET bounds the search, and
   an exhausted one, or a jump to a target that isn't known, answers
   true, which only costs a save.  */
static bool
r88_live_from (rtx_insn *start, rtx reg, hash_set<rtx_insn *> &seen,
	       int &budget)
{
  for (rtx_insn *x = start; x; x = NEXT_INSN (x))
    {
      if (--budget < 0)
	return true;
      if (LABEL_P (x))
	{
	  if (seen.add (x))
	    return false;
	  continue;
	}
      if (BARRIER_P (x))
	return false;
      if (NOTE_P (x) || DEBUG_INSN_P (x) || !INSN_P (x))
	continue;
      rtx pat = PATTERN (x);
      if (CALL_P (x))
	return find_reg_fusage (x, USE, reg) || reg_referenced_p (reg, pat);
      if (JUMP_P (x))
	{
	  if (reg_referenced_p (reg, pat))
	    return true;
	  if (reg_set_p (reg, x))
	    return false;
	  /* A return passes the result */
	  if (ANY_RETURN_P (pat) || returnjump_p (x))
	    return crtl->return_rtx
		   && reg_overlap_mentioned_p (reg, crtl->return_rtx);
	  rtx target = JUMP_LABEL (x);
	  if (!target || !LABEL_P (target) || JUMP_TABLE_DATA_P (x)
	      || tablejump_p (x, NULL, NULL) || computed_jump_p (x))
	    return true;
	  if (r88_live_from (as_a <rtx_insn *> (target), reg, seen, budget))
	    return true;
	  if (any_uncondjump_p (x))
	    return false;
	  continue;
	}
      if (GET_CODE (pat) == USE)
	{
	  if (reg_overlap_mentioned_p (reg, XEXP (pat, 0)))
	    return true;
	  continue;
	}
      if (GET_CODE (pat) == CLOBBER)
	{
	  if (reg_overlap_mentioned_p (reg, XEXP (pat, 0)))
	    return false;
	  continue;
	}
      if (reg_referenced_p (reg, pat))
	return true;
      if (reg_set_p (reg, x))
	return false;
    }
  return false;
}

/* Whether hard registers REGNO .. REGNO + N - 1 hold something an insn
   after INSN reads (or INSN itself, if it is a call that passes them),
   on any path: after INSN, and at its target if it is a jump.  */
static bool
r88_live_after_p (rtx_insn *insn, unsigned int regno, int n)
{
  rtx reg = gen_rtx_REG (n == 2 ? HImode : QImode, regno);
  if (CALL_P (insn) && find_reg_fusage (insn, USE, reg))
    return true;
  hash_set<rtx_insn *> seen;
  int budget = 4000;
  if (JUMP_P (insn))
    {
      rtx target = JUMP_LABEL (insn);
      if (target && LABEL_P (target))
	{
	  if (r88_live_from (as_a <rtx_insn *> (target), reg, seen, budget))
	    return true;
	}
      else if (!ANY_RETURN_P (PATTERN (insn)))
	return true;
      if (any_uncondjump_p (insn))
	return false;
    }
  return r88_live_from (NEXT_INSN (insn), reg, seen, budget);
}

/* Saving A and BC around a sequence that uses them, if they are live */
class scratch
{
public:
  scratch (rtx_insn *insn, bool need_a, bool need_bc)
  {
    m_a = need_a && r88_live_after_p (insn, R88_A, 1);
    m_bc = need_bc && r88_live_after_p (insn, R88_C, 2);
    if (m_bc)
      {
	emit ("phb");
	emit ("phc");
	r88_pushed += 2;
      }
    if (m_a)
      {
	emit ("pha");
	r88_pushed += 1;
      }
  }
  ~scratch ()
  {
    if (m_a)
      {
	emit ("pla");
	r88_pushed -= 1;
      }
    if (m_bc)
      {
	emit ("plc");
	emit ("plb");
	r88_pushed -= 2;
      }
  }
  bool m_a, m_bc;
};

/* BC += OFF (A is scratch for large offsets) */
static void
add_to_bc (HOST_WIDE_INT off)
{
  off &= 0xffff;
  if (off <= 4)
    {
      for (int i = 0; i < off; i++)
	emit ("inc\tbc");
      return;
    }
  if (off >= 0xfffc)
    {
      for (HOST_WIDE_INT i = off; i < 0x10000; i++)
	emit ("dec\tbc");
      return;
    }
  emit ("lda\tc");
  emit ("add\t#$%02X", (int) (off & 0xff));
  emit ("ldc\ta");
  emit ("lda\tb");
  emit ("adc\t#$%02X", (int) ((off >> 8) & 0xff));
  emit ("ldb\ta");
}

/* BC = a base register's value */
static void
load_bc_from_reg (rtx reg)
{
  unsigned int r = REGNO (reg);
  if (r == R88_SP)
    {
      emit ("lbcs");
      add_to_bc (r88_pushed);
      return;
    }
  gcc_assert (R88_GPR_P (r));
  fputs ("\tldb\t", asm_out_file);
  print_gpr_byte (r - R88_R0 + 1);
  fputs ("\n\tldc\t", asm_out_file);
  print_gpr_byte (r - R88_R0);
  fputc ('\n', asm_out_file);
}

/* BC = ADDR, a memory operand's address */
static void
point_bc (rtx addr)
{
  if (REG_P (addr))
    {
      load_bc_from_reg (addr);
      return;
    }
  if (GET_CODE (addr) == PLUS && REG_P (XEXP (addr, 0))
      && CONST_INT_P (XEXP (addr, 1)))
    {
      load_bc_from_reg (XEXP (addr, 0));
      add_to_bc (INTVAL (XEXP (addr, 1)));
      return;
    }
  gcc_assert (CONSTANT_ADDRESS_P (addr));
  fputs ("\tldb\t#hi(", asm_out_file);
  output_addr_const (asm_out_file, addr);
  fputs (")\n\tldc\t#lo(", asm_out_file);
  output_addr_const (asm_out_file, addr);
  fputs (")\n", asm_out_file);
}

/* EXD or EXE to bring DD or EE into BC; nothing for BC */
static void
exchange (unsigned int r)
{
  if (r == R88_DD)
    emit ("exd");
  else if (r == R88_EE)
    emit ("exe");
}

static bool
arg_reg_p (rtx x)
{
  return REG_P (x) && R88_ARG_REG_P (REGNO (x));
}

static bool
a_reg_p (rtx x)
{
  return REG_P (x) && REGNO (x) == R88_A;
}

/* A 16-bit copy between BC, DD and EE: through the stack */
static void
copy_arg_regs (unsigned int d, unsigned int s)
{
  exchange (s);
  emit ("phb");
  emit ("phc");
  exchange (s);
  exchange (d);
  emit ("plc");
  emit ("plb");
  exchange (d);
}

/* Free bytes of __r0-__r7 after INSN, for keeping A and BC in while SP
   moves: N of them, or false */
static bool
free_bytes (rtx_insn *insn, int n, int *bytes)
{
  int found = 0;
  for (int b = 0; b < 16 && found < n; b++)
    if (!r88_live_after_p (insn, R88_R0 + b, 1))
      bytes[found++] = b;
  return found == n;
}

static void
print_byte_op (const char *mnemonic, int gpr)
{
  fprintf (asm_out_file, "\t%s\t", mnemonic);
  print_gpr_byte (gpr);
  fputc ('\n', asm_out_file);
}

/* SP = SP + N, keeping A and BC, which may hold arguments (prologue) or
   results (epilogue) */
static const char *
r88_output_adjust_sp_1 (rtx_insn *insn, HOST_WIDE_INT n)
{
  if (n == 0)
    return "";
  if (n < 0 && n >= -8)
    {
      /* PHP moves SP down without touching a register */
      for (HOST_WIDE_INT i = 0; i < -n; i++)
	emit ("php");
      return "";
    }
  bool live_a = r88_live_after_p (insn, R88_A, 1);
  bool live_bc = r88_live_after_p (insn, R88_C, 2);
  if (!live_a && !live_bc)
    {
      emit ("lbcs");
      add_to_bc (n);
      emit ("lds\tbc");
      r88_cfa_adjust (-n);
      return "";
    }
  int need = live_a + 2 * live_bc, bytes[3];
  if (free_bytes (insn, need, bytes))
    {
      int t = 0;
      int ta = live_a ? bytes[t++] : -1;
      int tb = live_bc ? bytes[t++] : -1;
      int tc = live_bc ? bytes[t++] : -1;
      if (ta >= 0)
	print_byte_op ("sta", ta);
      if (tb >= 0)
	{
	  print_byte_op ("stb", tb);
	  print_byte_op ("stc", tc);
	}
      emit ("lbcs");
      add_to_bc (n);
      emit ("lds\tbc");
      r88_cfa_adjust (-n);
      if (tb >= 0)
	{
	  print_byte_op ("ldb", tb);
	  print_byte_op ("ldc", tc);
	}
      if (ta >= 0)
	print_byte_op ("lda", ta);
      return "";
    }
  /* No free bytes (the arguments fill __r0-__r7): moving SP down, push A
     and BC, move SP, and fetch them back from where they now are */
  gcc_assert (n < 0);
  int k = need;
  if (live_a)
    emit ("pha");
  if (live_bc)
    {
      emit ("phb");
      emit ("phc");
    }
  emit ("lbcs");
  add_to_bc (n + k);
  emit ("lds\tbc");
  r88_cfa_adjust (-(n + k));
  /* From the new SP, A is at -n - 1, then B, then C */
  HOST_WIDE_INT pos_a = -n - 1, pos_b = -n - 1 - live_a;
  emit ("lbcs");
  if (live_bc)
    {
      add_to_bc (pos_b);
      emit ("lda\t(bc)");
      emit ("pha");
      emit ("dec\tbc");
      emit ("lda\t(bc)");
      emit ("pha");
      if (live_a)
	{
	  emit ("inc\tbc");
	  emit ("inc\tbc");
	}
    }
  else
    add_to_bc (pos_a);
  if (live_a)
    emit ("lda\t(bc)");
  if (live_bc)
    {
      emit ("plc");
      emit ("plb");
    }
  return "";
}

const char *
r88_output_adjust_sp (rtx_insn *insn, HOST_WIDE_INT n)
{
  r88_cfa_adjusted = 0;
  const char *rest = r88_output_adjust_sp_1 (insn, n);
  r88_cfa_adjust (-r88_cfa_adjusted);
  return rest;
}

/* D = S for QImode and HImode moves */
const char *
r88_output_move (rtx_insn *insn, rtx *operands, machine_mode mode)
{
  rtx d = operands[0], s = operands[1];
  int n = GET_MODE_SIZE (mode);
  if (rtx_equal_p (d, s))
    return "";
  r88_pushed = 0;

  /* The stack pointer */
  if (REG_P (d) && REGNO (d) == R88_SP)
    {
      bool live_a = r88_live_after_p (insn, R88_A, 1);
      bool live_bc = r88_live_after_p (insn, R88_C, 2);
      int bytes[3], t = 0;
      if (!free_bytes (insn, live_a + 2 * live_bc, bytes))
	gcc_unreachable ();
      int tb = live_bc ? bytes[t++] : -1, tc = live_bc ? bytes[t++] : -1;
      if (tb >= 0)
	{
	  print_byte_op ("stb", tb);
	  print_byte_op ("stc", tc);
	}
      load_bc_from_reg (s);
      emit ("lds\tbc");
      if (tb >= 0)
	{
	  print_byte_op ("ldb", tb);
	  print_byte_op ("ldc", tc);
	}
      return "";
    }
  if (REG_P (s) && REGNO (s) == R88_SP && arg_reg_p (d))
    {
      /* lbcs leaves A alone; an exchange keeps BC for DD and EE */
      exchange (REGNO (d));
      emit ("lbcs");
      exchange (REGNO (d));
      return "";
    }
  if (REG_P (s) && REGNO (s) == R88_SP)
    {
      scratch sc (insn, true, true);
      emit ("lbcs");
      add_to_bc (r88_pushed);
      op ("stc", byte_of (d, 0));
      op ("stb", byte_of (d, 1));
      return "";
    }

  /* BC, DD and EE */
  if (arg_reg_p (d) || arg_reg_p (s))
    {
      if (n == 2)
	{
	  if (arg_reg_p (d) && arg_reg_p (s))
	    copy_arg_regs (REGNO (d), REGNO (s));
	  else if (arg_reg_p (d))
	    {
	      exchange (REGNO (d));
	      op ("ldb", byte_of (s, 1));
	      op ("ldc", byte_of (s, 0));
	      exchange (REGNO (d));
	    }
	  else
	    {
	      exchange (REGNO (s));
	      op ("stb", byte_of (d, 1));
	      op ("stc", byte_of (d, 0));
	      exchange (REGNO (s));
	    }
	  return "";
	}
      /* A byte: the low byte, C */
      if (arg_reg_p (d) && arg_reg_p (s))
	{
	  scratch sc (insn, true, false);
	  exchange (REGNO (s));
	  emit ("lda\tc");
	  exchange (REGNO (s));
	  exchange (REGNO (d));
	  emit ("ldc\ta");
	  exchange (REGNO (d));
	}
      else if (arg_reg_p (d))
	{
	  exchange (REGNO (d));
	  if (a_reg_p (s))
	    emit ("ldc\ta");
	  else
	    op ("ldc", byte_of (s, 0));
	  exchange (REGNO (d));
	}
      else
	{
	  exchange (REGNO (s));
	  if (a_reg_p (d))
	    emit ("lda\tc");
	  else
	    op ("stc", byte_of (d, 0));
	  exchange (REGNO (s));
	}
      return "";
    }

  /* Memory through a pointer */
  if ((MEM_P (d) && !r88_absolute_mem_p (d))
      || (MEM_P (s) && !r88_absolute_mem_p (s)))
    {
      scratch sc (insn, true, true);
      rtx m = MEM_P (d) ? d : s;
      point_bc (XEXP (m, 0));
      for (int i = 0; i < n; i++)
	{
	  if (i)
	    emit ("inc\tbc");
	  if (MEM_P (s))
	    {
	      emit ("lda\t(bc)");
	      store_a (byte_of (d, i));
	    }
	  else
	    {
	      load_a (byte_of (s, i));
	      emit ("sta\t(bc)");
	    }
	}
      return "";
    }

  /* Bytes: pseudo-registers, absolute memory, constants, A */
  for (int i = 0; i < n; i++)
    {
      r88_byte db = byte_of (d, i), sb = byte_of (s, i);
      if (db.k == r88_byte::REG_A)
	load_a (sb);
      else if (sb.k == r88_byte::REG_A)
	store_a (db);
      else
	{
	  scratch sc (insn, true, false);
	  load_a (sb);
	  store_a (db);
	}
    }
  return "";
}

/* D = SP + K */
const char *
r88_output_sp_add (rtx_insn *insn, rtx *operands)
{
  r88_pushed = 0;
  scratch sc (insn, true, true);
  emit ("lbcs");
  add_to_bc (INTVAL (operands[1]) + r88_pushed);
  op ("stc", byte_of (operands[0], 0));
  op ("stb", byte_of (operands[0], 1));
  return "";
}

/* D = R + SP */
const char *
r88_output_add_gpr_sp (rtx_insn *insn, rtx *operands)
{
  r88_pushed = 0;
  scratch sc (insn, true, true);
  emit ("lbcs");
  add_to_bc (r88_pushed);
  op ("lda", byte_of (operands[1], 0));
  emit ("add\tc");
  op ("sta", byte_of (operands[0], 0));
  op ("lda", byte_of (operands[1], 1));
  emit ("adc\tb");
  op ("sta", byte_of (operands[0], 1));
  return "";
}

static bool
sp_reg_p (rtx x)
{
  return REG_P (x) && REGNO (x) == R88_SP;
}

/* Expand D = A CODE B (operands[0..2]) for the <alu>MODE3 expanders; true
   if it is emitted, false to emit the pattern with operands[] as they are
   left.  Sums with SP, which LRA makes, go to the patterns for them; other
   registers than the pseudo-registers are copied to and from them.  */
bool
r88_expand_alu (rtx *operands, machine_mode mode, enum rtx_code code)
{
  rtx d = operands[0], a = operands[1], b = operands[2];
  bool pseudos = can_create_pseudo_p ();
  if (code == PLUS && (sp_reg_p (a) || sp_reg_p (b)))
    {
      gcc_assert (mode == HImode);
      if (sp_reg_p (b))
	std::swap (a, b);
      if (sp_reg_p (d))
	{
	  gcc_assert (CONST_INT_P (b));
	  emit_insn (gen_r88_adjust_sp (b));
	  return true;
	}
      rtx t = r88_gpr_operand_p (d) || !pseudos ? d : gen_reg_rtx (mode);
      if (CONST_INT_P (b))
	emit_insn (gen_rtx_SET (t, gen_rtx_PLUS (mode, a, b)));
      else
	{
	  if (!r88_gpr_operand_p (b))
	    {
	      gcc_assert (pseudos);
	      b = copy_to_mode_reg (mode, b);
	    }
	  emit_insn (gen_rtx_SET (t, gen_rtx_PLUS (mode, b, a)));
	}
      if (t != d)
	emit_move_insn (d, t);
      return true;
    }
  if (!pseudos)
    return false;
  if (CONSTANT_P (a) && CONSTANT_P (b))
    a = force_reg (mode, a);
  if (!CONSTANT_P (a) && !r88_gpr_operand_p (a))
    a = copy_to_mode_reg (mode, a);
  if (!CONSTANT_P (b) && !r88_gpr_operand_p (b))
    b = copy_to_mode_reg (mode, b);
  if (!r88_gpr_operand_p (d))
    {
      rtx t = gen_reg_rtx (mode);
      emit_insn (gen_rtx_SET (t, gen_rtx_fmt_ee (code, mode, a, b)));
      emit_move_insn (d, t);
      return true;
    }
  operands[1] = a;
  operands[2] = b;
  return false;
}

/* D = A op B, a byte at a time through A */
const char *
r88_output_alu (rtx_insn *insn, rtx *operands, machine_mode mode,
		enum rtx_code code)
{
  const char *first, *next;
  switch (code)
    {
    case PLUS: first = "add", next = "adc"; break;
    case MINUS: first = "sub", next = "sbc"; break;
    case AND: first = next = "and"; break;
    case IOR: first = next = "ora"; break;
    case XOR: first = next = "xor"; break;
    default: gcc_unreachable ();
    }
  r88_pushed = 0;
  scratch sc (insn, true, false);
  for (int i = 0, n = GET_MODE_SIZE (mode); i < n; i++)
    {
      load_a (byte_of (operands[1], i));
      op (i ? next : first, byte_of (operands[2], i));
      store_a (byte_of (operands[0], i));
    }
  return "";
}

/* D = -S or ~S */
const char *
r88_output_unary (rtx_insn *insn, rtx *operands, machine_mode mode,
		  enum rtx_code code)
{
  r88_pushed = 0;
  scratch sc (insn, true, false);
  for (int i = 0, n = GET_MODE_SIZE (mode); i < n; i++)
    {
      if (code == NEG)
	{
	  emit ("ldaz");	/* Keeps C, the borrow */
	  op (i ? "sbc" : "sub", byte_of (operands[1], i));
	}
      else
	{
	  load_a (byte_of (operands[1], i));
	  emit ("xor\t#$FF");
	}
      store_a (byte_of (operands[0], i));
    }
  return "";
}

/* D = S << N, >> N (logical or arithmetic), N a constant or a byte */
const char *
r88_output_shift (rtx_insn *insn, rtx *operands, machine_mode mode,
		  enum rtx_code code)
{
  rtx d = operands[0], s = operands[1], cnt = operands[2];
  bool wide = mode == HImode, variable = !CONST_INT_P (cnt);
  r88_pushed = 0;
  scratch sc (insn, true, variable);

  r88_byte lo = byte_of (d, 0), hi = wide ? byte_of (d, 1) : lo;
  auto step = [&] ()
    {
      if (!wide)
	{
	  if (code == ASHIFT)
	    emit ("asl\ta");
	  else if (code == LSHIFTRT)
	    emit ("lsr\ta");
	  else
	    {
	      emit ("cpa\t#$80");	/* C = the sign */
	      emit ("ror\ta");
	    }
	  return;
	}
      if (code == ASHIFT)
	{
	  op ("asl", lo);
	  op ("rol", hi);
	}
      else
	{
	  if (code == LSHIFTRT)
	    op ("lsr", hi);
	  else
	    {
	      op ("lda", hi);
	      emit ("cpa\t#$80");
	      op ("ror", hi);
	    }
	  op ("ror", lo);
	}
    };

  if (variable)
    op ("ldb", byte_of (cnt, 0));	/* Before D, which may share its place */
  if (!wide)
    load_a (byte_of (s, 0));
  else
    for (int i = 0; i < 2; i++)
      {
	load_a (byte_of (s, i));
	store_a (byte_of (d, i));
      }

  if (!variable)
    {
      HOST_WIDE_INT k = INTVAL (cnt) & 0xff;
      if (wide && k >= 8)
	{
	  /* A whole byte at once */
	  if (code == ASHIFT)
	    {
	      op ("lda", lo);
	      op ("sta", hi);
	      emit ("ldaz");
	      op ("sta", lo);
	    }
	  else
	    {
	      op ("lda", hi);
	      op ("sta", lo);
	      if (code == LSHIFTRT)
		emit ("ldaz");
	      else
		{
		  emit ("cpa\t#$80");
		  emit ("ldaz");
		  emit ("sbcz");	/* 0 or $FF */
		}
	      op ("sta", hi);
	    }
	  k -= 8;
	}
      k = MIN (k, wide ? 15 : 8);
      for (HOST_WIDE_INT i = 0; i < k; i++)
	step ();
    }
  else
    {
      /* B times */
      int loop = new_label (), end = new_label ();
      emit ("cpbz");
      emit ("jpnz\t.LR88_%d", loop);
      emit ("jmpr\t.LR88_%d", end);
      place_label (loop);
      step ();
      emit ("dec\tb");
      emit ("jpnz\t.LR88_%d", loop);
      place_label (end);
    }
  if (!wide)
    store_a (lo);
  return "";
}

/* D = S, a byte, zero- or sign-extended to 16 bits */
const char *
r88_output_extend (rtx_insn *insn, rtx *operands, bool sign)
{
  r88_pushed = 0;
  scratch sc (insn, true, false);
  load_a (byte_of (operands[1], 0));
  store_a (byte_of (operands[0], 0));
  if (sign)
    {
      emit ("cpa\t#$80");	/* C = the sign */
      emit ("ldaz");
      emit ("sbcz");		/* 0 or $FF */
    }
  else
    emit ("ldaz");
  store_a (byte_of (operands[0], 1));
  return "";
}

/* FLAG_N: S set (minus) */
enum r88_flag { FLAG_Z, FLAG_NZ, FLAG_C, FLAG_NC, FLAG_N, FLAG_NN };

/* Set the flags for A CODE B, and say which one holds the answer.  A and
   B are scratch.  */
static r88_flag
compare (rtx a, rtx b, enum rtx_code code, bool wide)
{
  if (code == EQ || code == NE)
    {
      if (CONST_INT_P (a) && INTVAL (a) == 0
	  && !(CONST_INT_P (b) && INTVAL (b) == 0))
	std::swap (a, b);
      if (!wide)
	{
	  r88_byte lhs = byte_of (a, 0);
	  load_a (lhs);
	  if (!(CONST_INT_P (b) && INTVAL (b) == 0
		&& lhs.k != r88_byte::REG_A))
	    op ("sub", byte_of (b, 0));
	}
      else if (CONST_INT_P (b) && INTVAL (b) == 0)
	{
	  load_a (byte_of (a, 0));
	  op ("ora", byte_of (a, 1));
	}
      else
	{
	  load_a (byte_of (a, 0));
	  op ("xor", byte_of (b, 0));
	  emit ("ldb\ta");
	  load_a (byte_of (a, 1));
	  op ("xor", byte_of (b, 1));
	  emit ("ora\tb");
	}
      return code == EQ ? FLAG_Z : FLAG_NZ;
    }
  /* Signed against 0 (or -1, a >= 0 another way): the sign of a */
  if (CONST_INT_P (b)
      && (((code == LT || code == GE) && b == const0_rtx)
	  || ((code == GT || code == LE) && b == constm1_rtx)))
    {
      r88_byte h = byte_of (a, wide ? 1 : 0);
      if (h.k == r88_byte::REG_A)
	emit ("cpaz");		/* S from A */
      else
	load_a (h);
      return code == LT || code == LE ? FLAG_N : FLAG_NN;
    }
  /* a > b is b < a, and a <= b is b >= a */
  rtx l = a, r = b;
  if (code == GTU || code == LEU || code == GT || code == LE)
    std::swap (l, r);
  bool is_signed = code == LT || code == LE || code == GT || code == GE;
  bool less = code == LTU || code == LT || code == GTU || code == GT;
  int n = wide ? 2 : 1;
  /* The subtraction's borrow (C) is the unsigned l < r.  Signed, l < r is
     S xor V after it: where V is set, flipping bit 7 of the difference's
     high byte makes S the answer.  */
  for (int i = 0; i < n; i++)
    {
      load_a (byte_of (l, i));
      op (i ? "sbc" : "sub", byte_of (r, i));
    }
  if (!is_signed)
    return less ? FLAG_C : FLAG_NC;
  int no_overflow = new_label ();
  emit ("jpvc\t.LR88_%d", no_overflow);
  emit ("xor\t#$80");
  place_label (no_overflow);
  return less ? FLAG_N : FLAG_NN;
}

/* Jump to LABEL if the flag says so */
static void
branch_if (r88_flag f, rtx label)
{
  if (GET_CODE (label) == LABEL_REF)
    label = label_ref_label (label);
  switch (f)
    {
    case FLAG_Z:
    case FLAG_C:
    case FLAG_N:
      fputs (f == FLAG_Z ? "\tjmpz\t" : f == FLAG_C ? "\tjmpc\t" : "\tjmpn\t",
	     asm_out_file);
      output_asm_label (label);
      fputc ('\n', asm_out_file);
      return;
    case FLAG_NZ:
    case FLAG_NC:
    case FLAG_NN:
      {
	/* No absolute forms for these: skip over a jump instead */
	int skip = new_label ();
	emit ("%s\t.LR88_%d",
	      f == FLAG_NZ ? "jmpz" : f == FLAG_NC ? "jmpc" : "jmpn", skip);
	fputs ("\tjmpr\t", asm_out_file);
	output_asm_label (label);
	fputc ('\n', asm_out_file);
	place_label (skip);
	return;
      }
    }
}

const char *
r88_output_cbranch (rtx_insn *insn, rtx *operands, machine_mode mode)
{
  /* Nothing is passed from block to block in A or BC, so they are free */
  gcc_checking_assert (!r88_live_after_p (insn, R88_A, 1));
  r88_pushed = 0;
  r88_flag f = compare (operands[1], operands[2], GET_CODE (operands[0]),
			mode == HImode);
  branch_if (f, operands[3]);
  return "";
}

/* JMP (BC) jumps to the address stored at BC: point BC at the
   pseudo-register that holds the target */
const char *
r88_output_indirect_jump (rtx target)
{
  r88_byte b = byte_of (target, 0);
  fputs ("\tldb\t#hi(", asm_out_file);
  print_gpr_byte (b.gpr);
  fputs (")\n\tldc\t#lo(", asm_out_file);
  print_gpr_byte (b.gpr);
  fputs (")\n\tjmp\t(bc)\n", asm_out_file);
  return "";
}

/* A call: JSR, or through a pointer, by pushing the return address and
   the target and returning to the target */
const char *
r88_output_call (rtx_insn *insn, rtx target)
{
  r88_pushed = 0;
  if (!REG_P (target))
    {
      fputs ("\tjsr\t", asm_out_file);
      output_addr_const (asm_out_file, target);
      fputc ('\n', asm_out_file);
      return "";
    }
  bool live_a = r88_live_after_p (insn, R88_A, 1);
  bool live_bc = r88_live_after_p (insn, R88_C, 2);
  int ret = new_label ();
  /* Room for the target and the return address, then A and BC below */
  for (int i = 0; i < 4; i++)
    emit ("php");
  if (live_bc)
    {
      emit ("phb");
      emit ("phc");
    }
  if (live_a)
    emit ("pha");
  emit ("lbcs");
  add_to_bc (live_a + 2 * live_bc);
  r88_byte t0 = byte_of (target, 0), t1 = byte_of (target, 1);
  load_a (t0);
  emit ("sta\t(bc)");
  emit ("inc\tbc");
  load_a (t1);
  emit ("sta\t(bc)");
  emit ("inc\tbc");
  emit ("lda\t#lo(.LR88_%d)", ret);
  emit ("sta\t(bc)");
  emit ("inc\tbc");
  emit ("lda\t#hi(.LR88_%d)", ret);
  emit ("sta\t(bc)");
  if (live_a)
    emit ("pla");
  if (live_bc)
    {
      emit ("plc");
      emit ("plb");
    }
  /* The call-frame information at the RTS is also what a debugger looks up
     for the return address after it, when the callee has taken both words
     off the stack: that matters more than the RTS itself.  */
  r88_cfa_adjust (-4);
  emit ("rts");
  place_label (ret);
  return "";
}

/* Loads and stores through __far pointers: not yet */
/* A far load or store of MODE (QImode or HImode): operands[0] =
   operands[1], one or both of them far memory.  Each is a call:
   __far_readN (u32 address) and __far_writeN (u32 address, value).  */
void
r88_expand_far_move (rtx *operands, machine_mode mode)
{
  gcc_assert (can_create_pseudo_p ());
  rtx d = operands[0], s = operands[1];
  bool word = mode == HImode;
  if (r88_far_mem_p (s))
    {
      rtx addr = force_reg (SImode, XEXP (s, 0));
      rtx fn = init_one_libfunc (word ? "__far_read16" : "__far_read8");
      s = emit_library_call_value (fn, NULL_RTX, LCT_NORMAL, mode,
				   addr, SImode);
    }
  if (r88_far_mem_p (d))
    {
      rtx addr = force_reg (SImode, XEXP (d, 0));
      rtx fn = init_one_libfunc (word ? "__far_write16" : "__far_write8");
      if (!REG_P (s) && !CONST_INT_P (s))
	s = force_reg (mode, s);
      emit_library_call (fn, LCT_NORMAL, VOIDmode, addr, SImode, s, mode);
    }
  else
    emit_move_insn (d, s);
}

/* Inline asm memory operands (ABI.md 3.5).  One at a fixed address is
   that address, which instructions take as an absolute operand; any other
   is "(bc)", and BC holds its address when the asm starts.  An asm that
   may have one clobbers BC, which leaves it free for the address and lets
   the asm step through the bytes, and r88_final_prescan_insn loads it.  */

/* Whether constraint C allows memory */
static bool
r88_constraint_allows_mem_p (const char *c)
{
  for (; *c; c += CONSTRAINT_LEN (*c, c))
    {
      if (*c == 'g')
	return true;
      if (ISDIGIT (*c) || strchr ("=+&%*?!#,", *c))
	continue;
      if (insn_extra_memory_constraint (lookup_constraint (c)))
	return true;
    }
  return false;
}

/* Operand I's constraint, after its modifiers */
static const char *
r88_asm_constraint (vec<const char *> &constraints, unsigned int i)
{
  const char *c = constraints[i];
  while (*c == '=' || *c == '+' || *c == '&')
    c++;
  return c;
}

/* A hard register for an asm operand of MODE with constraint C ("a" or
   "x", alone) that isn't in USED, or -1 */
static int
r88_asm_fixed_reg (const char *c, machine_mode mode, HARD_REG_SET used)
{
  int size = GET_MODE_SIZE (mode);
  static const int arg_regs[] = { R88_C, R88_DD, R88_EE };
  if (!strcmp (c, "a"))
    return size == 1 && !TEST_HARD_REG_BIT (used, R88_A) ? R88_A : -1;
  if (strcmp (c, "x") || size > 2)
    return -1;
  /* A byte is in C: DD's and EE's low bytes aren't operands */
  for (int r : arg_regs)
    if (!TEST_HARD_REG_BIT (used, r) && !TEST_HARD_REG_BIT (used, r + 1)
	&& (size == 2 || r == R88_C))
      return r;
  return -1;
}

static rtx_insn *
r88_md_asm_adjust (vec<rtx> &outputs, vec<rtx> &inputs,
		   vec<machine_mode> &input_modes,
		   vec<const char *> &constraints,
		   vec<rtx> &, vec<rtx> &clobbers, HARD_REG_SET &clobbered_regs,
		   location_t)
{
  unsigned int nout = outputs.length (), n = nout + inputs.length ();
  for (unsigned int i = 0; i < n; i++)
    {
      rtx x = i < nout ? outputs[i] : inputs[i - nout];
      if (CONSTANT_P (x) || r88_absolute_mem_p (x)
	  || !r88_constraint_allows_mem_p (constraints[i]))
	continue;
      if (!TEST_HARD_REG_BIT (clobbered_regs, R88_C))
	{
	  clobbers.safe_push (gen_rtx_REG (HImode, R88_C));
	  SET_HARD_REG_BIT (clobbered_regs, R88_C);
	  SET_HARD_REG_BIT (clobbered_regs, R88_B);
	}
      break;
    }

  /* A, BC, DD and EE ("a" and "x") are fixed registers, which LRA can't
     load, so an operand that must be in one is given one here: an input is
     moved to it just before the asm, and an output from it just after, as
     a call's arguments and results are.  An input that matches such an
     output gets the same register.  */
  HARD_REG_SET used = clobbered_regs;
  auto_vec<rtx> hard (n);
  hard.safe_grow_cleared (n);
  for (unsigned int i = 0; i < n; i++)
    {
      machine_mode mode = i < nout ? GET_MODE (outputs[i])
				   : input_modes[i - nout];
      int r = r88_asm_fixed_reg (r88_asm_constraint (constraints, i), mode,
				 used);
      if (r < 0)
	continue;
      hard[i] = gen_rtx_REG (mode, r);
      add_to_hard_reg_set (&used, mode, r);
    }
  for (unsigned int i = nout; i < n; i++)
    {
      const char *c = r88_asm_constraint (constraints, i);
      char *end;
      unsigned long m = strtoul (c, &end, 10);
      if (end == c || *end || m >= nout || !hard[m]
	  || GET_MODE_SIZE (input_modes[i - nout])
	     != GET_MODE_SIZE (GET_MODE (hard[m])))
	continue;
      hard[i] = gen_rtx_REG (input_modes[i - nout], REGNO (hard[m]));
    }
  for (unsigned int i = nout; i < n; i++)
    if (hard[i])
      {
	emit_move_insn (hard[i], inputs[i - nout]);
	inputs[i - nout] = hard[i];
      }
  start_sequence ();
  for (unsigned int i = 0; i < nout; i++)
    if (hard[i])
      {
	emit_move_insn (outputs[i], hard[i]);
	outputs[i] = hard[i];
      }
  return end_sequence ();
}

/* Before an asm, BC = the address of its memory operand that isn't at a
   fixed address, if the asm has one (A is kept) */
void
r88_final_prescan_insn (rtx_insn *insn, rtx *ops, int n)
{
  rtx body = PATTERN (insn);
  if (asm_noperands (body) < 0)
    return;
  const char *tmpl = decode_asm_operands (body, NULL, NULL, NULL, NULL, NULL);
  if (!tmpl || !*tmpl)
    return;
  rtx mem = NULL_RTX;
  for (int i = 0; i < n; i++)
    {
      rtx x = ops[i];
      if (!MEM_P (x) || r88_absolute_mem_p (x))
	continue;
      if (!ADDR_SPACE_GENERIC_P (MEM_ADDR_SPACE (x)))
	{
	  error_for_asm (insn, "an %<asm%> memory operand can%'t be %<__far%>");
	  return;
	}
      /* "+m" is an output and an input, whose addresses can be in different
	 registers (at -O0) */
      if (mem && (rtx_equal_p (XEXP (mem, 0), XEXP (x, 0))
		  || (MEM_EXPR (mem) && MEM_OFFSET_KNOWN_P (mem)
		      && MEM_OFFSET_KNOWN_P (x)
		      && known_eq (MEM_OFFSET (mem), MEM_OFFSET (x))
		      && mem_expr_equal_p (MEM_EXPR (mem), MEM_EXPR (x)))))
	continue;
      if (mem)
	{
	  error_for_asm (insn, "an %<asm%> can have only one memory operand "
			 "that isn%'t at a fixed address");
	  return;
	}
      mem = x;
    }
  if (!mem)
    return;
  rtx addr = XEXP (mem, 0);
  /* r88_md_asm_adjust clobbers BC for any asm that can have one */
  bool bc_clobbered = false;
  if (GET_CODE (body) == PARALLEL)
    for (int i = 0; i < XVECLEN (body, 0); i++)
      {
	rtx x = XVECEXP (body, 0, i);
	if (GET_CODE (x) == CLOBBER && REG_P (XEXP (x, 0))
	    && REGNO (XEXP (x, 0)) == R88_C)
	  bc_clobbered = true;
      }
  gcc_assert (bc_clobbered);
  r88_pushed = 0;
  bool save_a = refers_to_regno_p (R88_A, body) || r88_live_after_p (insn, R88_A, 1);
  if (save_a)
    {
      emit ("pha");
      r88_pushed = 1;
    }
  point_bc (addr);
  if (save_a)
    emit ("pla");
  r88_pushed = 0;
}

static void
r88_print_operand (FILE *file, rtx x, int code)
{
  if (code == 0 && REG_P (x))
    {
      /* BC, DD and EE by their names, rather than their low bytes' */
      if (R88_ARG_REG_P (REGNO (x)) && GET_MODE_SIZE (GET_MODE (x)) == 2)
	fputs (REGNO (x) == R88_C ? "bc" : REGNO (x) == R88_DD ? "dd" : "ee",
	       file);
      else
	fputs (reg_names[REGNO (x)], file);
      return;
    }
  if (MEM_P (x))
    {
      if (CONST_INT_P (XEXP (x, 0)))
	fprintf (file, HOST_WIDE_INT_PRINT_DEC, INTVAL (XEXP (x, 0)) & 0xffff);
      else if (r88_absolute_mem_p (x))
	output_address (GET_MODE (x), XEXP (x, 0));
      else
	fputs ("(bc)", file);
      return;
    }
  if (CONST_INT_P (x))
    {
      fprintf (file, HOST_WIDE_INT_PRINT_DEC, INTVAL (x));
      return;
    }
  output_addr_const (file, x);
}

static void
r88_print_operand_address (FILE *file, machine_mode, rtx addr)
{
  if (REG_P (addr))
    fputs (reg_names[REGNO (addr)], file);
  else
    output_addr_const (file, addr);
}

/* ------------------------------------------------------------------------
   The target */

#undef TARGET_OPTION_OVERRIDE
#define TARGET_OPTION_OVERRIDE r88_option_override
#undef TARGET_ATTRIBUTE_TABLE
#define TARGET_ATTRIBUTE_TABLE r88_attribute_table
/* Mark the stack non-executable, as LLVM does, so ld doesn't warn */
#undef TARGET_ASM_FILE_END
#define TARGET_ASM_FILE_END file_end_indicate_exec_stack
#undef TARGET_ASM_FUNCTION_END_PROLOGUE
#define TARGET_ASM_FUNCTION_END_PROLOGUE r88_asm_function_end_prologue

#undef TARGET_ASM_UNIQUE_SECTION
#define TARGET_ASM_UNIQUE_SECTION r88_unique_section

#undef TARGET_ASM_ALIGNED_HI_OP
#define TARGET_ASM_ALIGNED_HI_OP "\t.2byte\t"
#undef TARGET_ASM_ALIGNED_SI_OP
#define TARGET_ASM_ALIGNED_SI_OP "\t.4byte\t"
#undef TARGET_ASM_UNALIGNED_HI_OP
#define TARGET_ASM_UNALIGNED_HI_OP "\t.2byte\t"
#undef TARGET_ASM_UNALIGNED_SI_OP
#define TARGET_ASM_UNALIGNED_SI_OP "\t.4byte\t"
#undef TARGET_MD_ASM_ADJUST
#define TARGET_MD_ASM_ADJUST r88_md_asm_adjust
#undef TARGET_PRINT_OPERAND
#define TARGET_PRINT_OPERAND r88_print_operand
#undef TARGET_PRINT_OPERAND_ADDRESS
#define TARGET_PRINT_OPERAND_ADDRESS r88_print_operand_address

#undef TARGET_HARD_REGNO_NREGS
#define TARGET_HARD_REGNO_NREGS r88_hard_regno_nregs
#undef TARGET_HARD_REGNO_MODE_OK
#define TARGET_HARD_REGNO_MODE_OK r88_hard_regno_mode_ok
#undef TARGET_MODES_TIEABLE_P
#define TARGET_MODES_TIEABLE_P r88_modes_tieable_p
#undef TARGET_CLASS_LIKELY_SPILLED_P
#define TARGET_CLASS_LIKELY_SPILLED_P r88_class_likely_spilled_p
#undef TARGET_PREFERRED_RELOAD_CLASS
#define TARGET_PREFERRED_RELOAD_CLASS r88_preferred_reload_class

#undef TARGET_LEGITIMATE_ADDRESS_P
#define TARGET_LEGITIMATE_ADDRESS_P r88_legitimate_address_p
#undef TARGET_ADDR_SPACE_POINTER_MODE
#define TARGET_ADDR_SPACE_POINTER_MODE r88_addr_space_pointer_mode
#undef TARGET_ADDR_SPACE_ADDRESS_MODE
#define TARGET_ADDR_SPACE_ADDRESS_MODE r88_addr_space_pointer_mode
#undef TARGET_ADDR_SPACE_VALID_POINTER_MODE
#define TARGET_ADDR_SPACE_VALID_POINTER_MODE r88_addr_space_valid_pointer_mode
#undef TARGET_ADDR_SPACE_LEGITIMATE_ADDRESS_P
#define TARGET_ADDR_SPACE_LEGITIMATE_ADDRESS_P \
  r88_addr_space_legitimate_address_p
#undef TARGET_ADDR_SPACE_LEGITIMIZE_ADDRESS
#define TARGET_ADDR_SPACE_LEGITIMIZE_ADDRESS r88_addr_space_legitimize_address
#undef TARGET_ADDR_SPACE_SUBSET_P
#define TARGET_ADDR_SPACE_SUBSET_P r88_addr_space_subset_p
#undef TARGET_ADDR_SPACE_CONVERT
#define TARGET_ADDR_SPACE_CONVERT r88_addr_space_convert
#undef TARGET_ASM_INTEGER
#define TARGET_ASM_INTEGER r88_assemble_integer
#undef TARGET_ENCODE_SECTION_INFO
#define TARGET_ENCODE_SECTION_INFO r88_encode_section_info
#undef TARGET_LEGITIMATE_CONSTANT_P
#define TARGET_LEGITIMATE_CONSTANT_P r88_legitimate_constant_p

#undef TARGET_PASS_BY_REFERENCE
#define TARGET_PASS_BY_REFERENCE r88_pass_by_reference
#undef TARGET_FUNCTION_ARG
#define TARGET_FUNCTION_ARG r88_function_arg
#undef TARGET_FUNCTION_ARG_ADVANCE
#define TARGET_FUNCTION_ARG_ADVANCE r88_function_arg_advance
#undef TARGET_STRICT_ARGUMENT_NAMING
#define TARGET_STRICT_ARGUMENT_NAMING hook_bool_CUMULATIVE_ARGS_true
#undef TARGET_RETURN_IN_MEMORY
#define TARGET_RETURN_IN_MEMORY r88_return_in_memory
#undef TARGET_FUNCTION_VALUE
#define TARGET_FUNCTION_VALUE r88_function_value
#undef TARGET_LIBCALL_VALUE
#define TARGET_LIBCALL_VALUE r88_libcall_value
#undef TARGET_FUNCTION_VALUE_REGNO_P
#define TARGET_FUNCTION_VALUE_REGNO_P r88_function_value_regno_p

#undef TARGET_CAN_ELIMINATE
#define TARGET_CAN_ELIMINATE r88_can_eliminate
#undef TARGET_FRAME_POINTER_REQUIRED
#define TARGET_FRAME_POINTER_REQUIRED r88_frame_pointer_required

#undef TARGET_DWARF_REGISTER_SPAN
#define TARGET_DWARF_REGISTER_SPAN r88_dwarf_register_span

struct gcc_target targetm = TARGET_INITIALIZER;

#include "gt-r88.h"
