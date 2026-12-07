/* The libgcc2.c functions for a 16-bit word: the HImode bit-counting
   functions and the SImode shifts and comparisons.  libgcc2.c's own build
   gives the SImode and DImode bit counts and the DImode shifts, as
   LIBGCC2_UNITS_PER_WORD is 4 there.
   Copyright (C) 2026 Free Software Foundation, Inc.

This file is part of GCC.

GCC is free software; you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free
Software Foundation; either version 3, or (at your option) any later
version.

GCC is distributed in the hope that it will be useful, but WITHOUT ANY
WARRANTY; without even the implied warranty of MERCHANTABILITY or
FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License
for more details.

Under Section 7 of GPL version 3, you are granted additional
permissions described in the GCC Runtime Library Exception, version
3.1, as published by the Free Software Foundation.

You should have received a copy of the GNU General Public License and
a copy of the GCC Runtime Library Exception along with this program;
see the files COPYING3 and COPYING.RUNTIME respectively.  If not, see
<http://www.gnu.org/licenses/>.  */

#undef LIBGCC2_UNITS_PER_WORD
#define LIBGCC2_UNITS_PER_WORD 2

#define L_clzsi2
#define L_ctzsi2
#define L_ffssi2
#define L_paritysi2
#define L_popcountsi2
#define L_clrsbsi2
#define L_ashldi3
#define L_ashrdi3
#define L_lshrdi3
#define L_cmpdi2
#define L_ucmpdi2
#define L_negdi2

#include "libgcc2.c"
