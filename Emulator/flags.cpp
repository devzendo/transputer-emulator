//------------------------------------------------------------------------------
//
// File        : flags.cpp
// Description : Definition of the emulator flags and routines to use them.
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 05/12/2026
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include "flags.h"

// Global flags variable
WORD32 flags;

bool IS_FLAG_SET(WORD32 test) {
    return (flags & (test));
}

bool IS_FLAG_CLEAR(WORD32 test) {
    return (!(flags & (test)));
}

void SET_FLAGS(WORD32 set) {
    flags |= (set);
}

void CLEAR_FLAGS(WORD32 clear) {
    flags &= (~(clear));
}

