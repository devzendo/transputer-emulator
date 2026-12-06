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
// #include "log.h"

namespace {
    // Global flags variable
    WORD32 flags = 0;
}

bool IS_FLAG_SET(const WORD32 test) {
    return (flags & test) != 0;
}

bool IS_FLAG_CLEAR(const WORD32 test) {
    return (flags & test) == 0;
}

void SET_FLAGS(const WORD32 set) {
    flags |= set;
    // logFormat(LOGLEVEL_WARN, "SET_FLAGS(0X%08X) 0X%08X", set, flags);
}

void SET_ONLY_FLAGS(const WORD32 set) {
    flags = set;
    // logFormat(LOGLEVEL_WARN, "SET_ONLY_FLAGS 0X%08X", flags);
}

void CLEAR_FLAGS(const WORD32 clear) {
    // logFormat(LOGLEVEL_WARN, "CLEAR_FLAGS(0X%08X) pre 0X%08X", clear, flags);
    flags &= (~clear);
    // logFormat(LOGLEVEL_WARN, "CLEAR_FLAGS post 0X%08X", flags);
}

void MASK_FLAGS(const WORD32 mask) {
    // logFormat(LOGLEVEL_WARN, "MASK_FLAGS(0X%08X) pre 0X%08X", mask, flags);
    flags &= mask;
    // logFormat(LOGLEVEL_WARN, "MASK_FLAGS post 0X%08X", flags);
}

void ZERO_FLAGS() {
    flags = 0;
    // logFormat(LOGLEVEL_WARN, "ZERO_FLAGS 0X%08X", flags);
    // logFormat(LOGLEVEL_WARN, "FlagMask is 0X%08X", FlagMask);
}

WORD32 FLAGS_MASKED_WITH(const WORD32 test) {
    return (flags & test);
}

WORD32 GET_FLAGS() {
    return flags;
}