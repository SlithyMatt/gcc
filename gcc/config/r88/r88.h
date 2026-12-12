/* Target definitions for the Rocket88 (ROCKET88) 8-bit CPU.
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

/* The design (r88-backends docs/DESIGN.md 10) and the C ABI (docs/ABI.md).

   Values live in the pseudo-registers __r0-__r15: 32 bytes of memory at
   $FF00 that the ABI treats as registers.  GCC sees each of their bytes as
   a hard register.  The real registers A, BC, DD and EE are fixed: GCC
   uses them only to pass arguments and results, and every instruction
   pattern is printed as a sequence that works through A and BC, saving
   them first when they hold an argument or a result (r88.cc).  */

#ifndef GCC_R88_H
#define GCC_R88_H

/* Startup, libraries and the board's linker script: the driver links with
   r88-ld (r88-backends' bsp/r88-ld, in the tool directory's bin), which
   packs code banks with r88-bank and runs ld with the board's script.  It
   takes ld's options and --board.

   The libraries are the C library (picolibc, with libm in libc.a), the
   board's library (libmisterocket, whose __r88_putc and __r88_board_init
   take the place of libr88rt's and the scripts' defaults), r88rt and
   libgcc, in a group, since libc and libgcc's soft float need r88rt's
   helpers.  -DPICOLIBC_FLOAT_PRINTF_SCANF and the like pick a printf and
   scanf, as picolibc's own specs do.  */
#define LINKER_NAME "r88-ld"

/* A switch's jump table goes in its function's section, so that it moves
   with the function when r88-bank puts the function in a code bank (a
   table in .rodata would point into the bank from the main bank).  */
#undef JUMP_TABLES_IN_TEXT_SECTION
#define JUMP_TABLES_IN_TEXT_SECTION 1
#undef STARTFILE_SPEC
#define STARTFILE_SPEC "%{!nostartfiles:%{!nostdlib:crt0.o%s}}"
#undef ENDFILE_SPEC
#define ENDFILE_SPEC ""
#undef LIB_SPEC
#define LIB_SPEC \
  "--start-group -lc %{!mboard=*:-lmisterocket} %{mboard=misterocket:-lmisterocket} " \
  "-lr88rt -lgcc --end-group"
#undef LIBGCC_SPEC
#define LIBGCC_SPEC "-lgcc"
#define R88_PRINTF_SPEC(V, F) \
  "%{DPICOLIBC_" V "_PRINTF_SCANF:--defsym=vfprintf=__" F "_vfprintf " \
  "--defsym=vfscanf=__" F "_vfscanf} "
#undef LINK_SPEC
#define LINK_SPEC "%{mboard=*:--board %*} %{!r:--gc-sections} " \
  R88_PRINTF_SPEC ("DOUBLE", "d") R88_PRINTF_SPEC ("FLOAT", "f") \
  R88_PRINTF_SPEC ("LONG_LONG", "l") R88_PRINTF_SPEC ("INTEGER", "i") \
  R88_PRINTF_SPEC ("MINIMAL", "m")

#define TARGET_CPU_CPP_BUILTINS()					\
  do									\
    {									\
      builtin_define ("__R88__");					\
      builtin_define ("__rocket88__");					\
      builtin_assert ("cpu=r88");					\
      builtin_assert ("machine=r88");					\
      if (r88_board == R88_BOARD_MISTEROCKET)				\
	builtin_define ("__MISTEROCKET__");				\
      else if (r88_board == R88_BOARD_R88COMPUTER)			\
	builtin_define ("__R88COMPUTER__");				\
      else								\
	builtin_define ("__R88ROM__");					\
    }									\
  while (0)

/* Data.  */
#define BITS_BIG_ENDIAN 0
#define BYTES_BIG_ENDIAN 0
#define WORDS_BIG_ENDIAN 0
#define UNITS_PER_WORD 2
#define MIN_UNITS_PER_WORD 2

#define SHORT_TYPE_SIZE 16
#define INT_TYPE_SIZE 16
#define LONG_TYPE_SIZE 32
#define LONG_LONG_TYPE_SIZE 64
#define DEFAULT_SIGNED_CHAR 0

#undef SIZE_TYPE
#define SIZE_TYPE "unsigned int"
#undef PTRDIFF_TYPE
#define PTRDIFF_TYPE "int"
#undef WCHAR_TYPE
#define WCHAR_TYPE "int"
#undef WCHAR_TYPE_SIZE
#define WCHAR_TYPE_SIZE 16
#undef WINT_TYPE
#define WINT_TYPE "int"

#define POINTER_SIZE 16
#define Pmode HImode

/* __far: 32-bit linear addresses (DESIGN.md 7.3) */
#define ADDR_SPACE_FAR 1
#define REGISTER_TARGET_PRAGMAS() r88_register_pragmas ()
#define FUNCTION_MODE HImode
#define CASE_VECTOR_MODE HImode

#define PARM_BOUNDARY 8
#define STACK_BOUNDARY 8
#define FUNCTION_BOUNDARY 8
#define BIGGEST_ALIGNMENT 8
#define EMPTY_FIELD_BOUNDARY 8
#define STRUCTURE_SIZE_BOUNDARY 8
#define STRICT_ALIGNMENT 0
#undef PCC_BITFIELD_TYPE_MATTERS
#define PCC_BITFIELD_TYPE_MATTERS 0
#define MAX_FIXED_MODE_SIZE 64

#define MOVE_MAX 2
#define SLOW_BYTE_ACCESS 0
#define STORE_FLAG_VALUE 1
#define DEFAULT_PCC_STRUCT_RETURN 0
#define NO_FUNCTION_CSE 1

/* Registers.

     0-5    C, B, DL, DH, EL, EH: BC, DD and EE, the first argument places
     6-37   the bytes of __r0-__r15, low byte first (__rN is 6 + 2N)
     38     A
     39     SP
     40-41  the frame and argument pointers, always eliminated

   So the 16-bit argument places BC, DD, EE, __r0, ... __r7 are registers
   0, 2, 4, ... 20, and a value of several words takes consecutive ones.  */

#define R88_C 0
#define R88_B 1
#define R88_DD 2
#define R88_EE 4
#define R88_R0 6
#define R88_R(N) (R88_R0 + 2 * (N))
#define R88_A 38
#define R88_SP 39
#define R88_FP 40
#define R88_AP 41
#define FIRST_PSEUDO_REGISTER 42

#define R88_ARG_REG_P(R) ((unsigned) (R) < R88_R0)
#define R88_GPR_P(R) ((unsigned) (R) - R88_R0 < 32)

#define REGISTER_NAMES							\
{ "c", "b", "dl", "dh", "el", "eh",					\
  "__r0", "__r0+1", "__r1", "__r1+1", "__r2", "__r2+1", "__r3", "__r3+1", \
  "__r4", "__r4+1", "__r5", "__r5+1", "__r6", "__r6+1", "__r7", "__r7+1", \
  "__r8", "__r8+1", "__r9", "__r9+1", "__r10", "__r10+1", "__r11", "__r11+1",\
  "__r12", "__r12+1", "__r13", "__r13+1", "__r14", "__r14+1",		\
  "__r15", "__r15+1",							\
  "a", "sp", "?fp", "?ap" }

/* A, BC, DD, EE and the pointers are fixed; __r8-__r15 are callee-saved */
#define FIXED_REGISTERS							\
{ 1, 1, 1, 1, 1, 1,							\
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,			\
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,			\
  1, 1, 1, 1 }

#define CALL_USED_REGISTERS						\
{ 1, 1, 1, 1, 1, 1,							\
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,			\
  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,			\
  1, 1, 1, 1 }

/* Allocate the caller-saved pseudo-registers first, the highest first, so
   that the low ones, which carry arguments, are free longest.  */
#define REG_ALLOC_ORDER							\
{ 20, 21, 18, 19, 16, 17, 14, 15, 12, 13, 10, 11, 8, 9, 6, 7,		\
  22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37,	\
  0, 1, 2, 3, 4, 5, 38, 39, 40, 41 }

enum reg_class
{
  NO_REGS,
  BC_REGS,
  DD_REGS,
  EE_REGS,
  ARG_REGS,
  A_REG,
  GENERAL_REGS,
  SP_REG,
  POINTER_REGS,
  ALL_REGS,
  LIM_REG_CLASSES
};

#define N_REG_CLASSES (int) LIM_REG_CLASSES

#define REG_CLASS_NAMES							\
{ "NO_REGS", "BC_REGS", "DD_REGS", "EE_REGS", "ARG_REGS", "A_REG",	\
  "GENERAL_REGS", "SP_REG", "POINTER_REGS", "ALL_REGS" }

#define REG_CLASS_CONTENTS						\
{ { 0x00000000, 0x000 },	/* NO_REGS */				\
  { 0x00000003, 0x000 },	/* BC_REGS */				\
  { 0x0000000c, 0x000 },	/* DD_REGS */				\
  { 0x00000030, 0x000 },	/* EE_REGS */				\
  { 0x0000003f, 0x000 },	/* ARG_REGS */				\
  { 0x00000000, 0x040 },	/* A_REG */				\
  { 0xffffffc0, 0x03f },	/* GENERAL_REGS: __r0-__r15 */		\
  { 0x00000000, 0x080 },	/* SP_REG */				\
  { 0xffffffc0, 0x3bf },	/* POINTER_REGS: GENERAL_REGS, SP, FP, AP */ \
  { 0xffffffff, 0x3ff } }	/* ALL_REGS */

#define REGNO_REG_CLASS(R)						\
  ((R) < 2 ? BC_REGS : (R) < 4 ? DD_REGS : (R) < 6 ? EE_REGS		\
   : (R) < R88_A ? GENERAL_REGS : (R) == R88_A ? A_REG			\
   : (R) == R88_SP ? SP_REG : POINTER_REGS)

#define BASE_REG_CLASS POINTER_REGS
#define INDEX_REG_CLASS NO_REGS
#define MAX_REGS_PER_ADDRESS 1

#define R88_BASE_REGNO_P(R)						\
  ((R88_GPR_P (R) && ((R) - R88_R0) % 2 == 0)				\
   || (R) == R88_SP || (R) == R88_FP || (R) == R88_AP)

#define REGNO_OK_FOR_BASE_P(NUM)					\
  (R88_BASE_REGNO_P (NUM)						\
   || ((NUM) >= FIRST_PSEUDO_REGISTER && reg_renumber			\
       && reg_renumber[NUM] >= 0 && R88_BASE_REGNO_P (reg_renumber[NUM])))
#define REGNO_OK_FOR_INDEX_P(NUM) 0

/* The stack and frame.  SP points at the last byte pushed.  Below the
   locals is the outgoing argument area, at SP + 0 (ABI.md 3.2).  */
#define STACK_GROWS_DOWNWARD 1
#define FRAME_GROWS_DOWNWARD 0
#define ACCUMULATE_OUTGOING_ARGS 1
#define FIRST_PARM_OFFSET(F) 0
#define STACK_POINTER_REGNUM R88_SP
#define FRAME_POINTER_REGNUM R88_FP
#define ARG_POINTER_REGNUM R88_AP
/* For alloca and variable-length arrays: __r15 (ABI.md 3.4) */
#define HARD_FRAME_POINTER_REGNUM R88_R (15)
#define STATIC_CHAIN_REGNUM R88_R (7)

#define ELIMINABLE_REGS							\
{ { ARG_POINTER_REGNUM, STACK_POINTER_REGNUM },				\
  { ARG_POINTER_REGNUM, HARD_FRAME_POINTER_REGNUM },			\
  { FRAME_POINTER_REGNUM, STACK_POINTER_REGNUM },			\
  { FRAME_POINTER_REGNUM, HARD_FRAME_POINTER_REGNUM } }

#define INITIAL_ELIMINATION_OFFSET(FROM, TO, OFFSET)			\
  (OFFSET) = r88_initial_elimination_offset ((FROM), (TO))

/* Arguments: the places (ABI.md 3.1) */
typedef struct
{
  int place;	/* The next free 16-bit place: 0 (BC) ... 10 (__r7) */
  bool a_used;	/* A has an argument */
  bool stack;	/* An argument didn't fit: the rest go on the stack */
} CUMULATIVE_ARGS;

#define INIT_CUMULATIVE_ARGS(CUM, FNTYPE, LIBNAME, FNDECL, N_NAMED_ARGS) \
  ((CUM).place = 0, (CUM).a_used = false, (CUM).stack = false)

#define R88_PLACES 11
#define FUNCTION_ARG_REGNO_P(R) ((R) <= R88_R (7) || (R) == R88_A)

#define EPILOGUE_USES(R) 0
#define EXIT_IGNORE_STACK 0
#define INCOMING_RETURN_ADDR_RTX gen_rtx_MEM (Pmode, stack_pointer_rtx)

/* __builtin_frame_address (0) is the CFA, the value SP had before the JSR,
   which is the argument pointer; __builtin_return_address (0) is the word
   the JSR pushed, just below it.  Frames keep no chain to their callers,
   so deeper frames are unsupported: NULL here gives 0 (ABI.md 3.4).  */
#define INITIAL_FRAME_ADDRESS_RTX r88_entry_sp ()
#define FRAME_ADDR_RTX(TEM) ((TEM) == arg_pointer_rtx ? (TEM) : NULL_RTX)
#define RETURN_ADDR_RTX(COUNT, FRAME)					\
  ((COUNT) == 0 ? gen_frame_mem (Pmode, plus_constant (Pmode, (FRAME), -2)) \
   : NULL_RTX)

#define FUNCTION_PROFILER(FILE, LABELNO) do { } while (0)
#define TRAMPOLINE_SIZE 0
#define TRAMPOLINE_ALIGNMENT 8

/* Assembly output: GNU as for r88 (docs/ASM.md) */
#define ASM_COMMENT_START ";"
#define ASM_APP_ON ""

/* BC for an asm memory operand (r88.cc) */
#define FINAL_PRESCAN_INSN(INSN, OPVEC, NOPERANDS)			\
  r88_final_prescan_insn (INSN, OPVEC, NOPERANDS)
#define ASM_APP_OFF ""
#define TEXT_SECTION_ASM_OP "\t.text"
#define DATA_SECTION_ASM_OP "\t.data"
#define BSS_SECTION_ASM_OP "\t.bss"
#define GLOBAL_ASM_OP "\t.globl\t"
#define ASM_OUTPUT_ALIGN(STREAM, POWER)					\
  do { if ((POWER) > 0) fprintf (STREAM, "\t.p2align\t%d\n", (int) (POWER)); } while (0)
#define ASM_OUTPUT_ADDR_VEC_ELT(STREAM, VALUE)				\
  fprintf (STREAM, "\t.2byte\t.L%d\n", VALUE)
#define ASM_OUTPUT_ADDR_DIFF_ELT(STREAM, BODY, VALUE, REL)		\
  fprintf (STREAM, "\t.2byte\t.L%d-.L%d\n", VALUE, REL)

/* Names that gas would take for a register or an operator are quoted */
#define ASM_OUTPUT_LABELREF(STREAM, NAME) r88_output_labelref (STREAM, NAME)

#define DWARF2_DEBUGGING_INFO 1
/* DWARF uses 32-bit addresses for unique load addresses of banked code.  */
#define DWARF2_ADDR_SIZE 4
/* DWARF register numbers (ABI.md): A, B, C are 0-2, DD and EE 3 and 4,
   SP 5, and __rN 16 + N.  Those of DD, EE and __rN are 16 bits, so a byte
   register is the whole of one only with others (r88_dwarf_register_span),
   and the high byte is 8 bits into it.  */
#define DEBUGGER_REGNO(REGNO) r88_debugger_regno (REGNO)
#define DWARF_REG_BIT_OFFSET(REGNO)					\
  ((REGNO) == R88_DD + 1 || (REGNO) == R88_EE + 1			\
   || (R88_GPR_P (REGNO) && ((REGNO) - R88_R0) % 2) ? 8 : 0)
#define DWARF_REG_WHOLE_P(REG) r88_dwarf_whole_reg_p (REG)
#define DWARF_FRAME_RETURN_COLUMN 7
#define INCOMING_FRAME_SP_OFFSET 2

#endif /* GCC_R88_H */
