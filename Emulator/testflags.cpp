//------------------------------------------------------------------------------
//
// File        : testflags.cpp
// Description : Tests for the flags manipulators
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 06/12/2026
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include <chrono>

#include "flags.h"
#include "gtest/gtest.h"

TEST(TestFlags, IsFlagSet) {
    ZERO_FLAGS();
    EXPECT_FALSE(IS_FLAG_SET(0x02));
    SET_FLAGS(0x02);
    EXPECT_TRUE(IS_FLAG_SET(0x02));
}

TEST(TestFlags, IsFlagClear) {
    ZERO_FLAGS();
    EXPECT_TRUE(IS_FLAG_CLEAR(0x02));
    SET_FLAGS(0x02);
    EXPECT_FALSE(IS_FLAG_CLEAR(0x02));
}

TEST(TestFlags, SetFlags) {
    ZERO_FLAGS();
    SET_FLAGS(0x1234);
    EXPECT_EQ(GET_FLAGS(), 0x1234);
    SET_FLAGS(0x8000);
    EXPECT_EQ(GET_FLAGS(), 0x9234);
}

TEST(TestFlags, SetOnlyFlags) {
    ZERO_FLAGS();
    SET_FLAGS(0x1234);
    SET_ONLY_FLAGS(0x0030);
    EXPECT_EQ(GET_FLAGS(), 0x0030);
}

TEST(TestFlags, ClearFlags) {
    ZERO_FLAGS();
    SET_ONLY_FLAGS(0x1234);
    CLEAR_FLAGS(0x0034);
    EXPECT_EQ(GET_FLAGS(), 0x1200);
}

TEST(TestFlags, MaskFlags) {
    ZERO_FLAGS();
    SET_ONLY_FLAGS(0x1234);
    MASK_FLAGS(0x0034);
    EXPECT_EQ(GET_FLAGS(), 0x0034);
}

TEST(TestFlags, FlagsMaskedWith) {
    ZERO_FLAGS();
    SET_ONLY_FLAGS(0x1234);
    EXPECT_EQ(FLAGS_MASKED_WITH(0xFF00), 0x1200);
}

TEST(TestFlags, ZeroFlags) {
    ZERO_FLAGS();
    EXPECT_EQ(GET_FLAGS(), 0);
}

// Plain version:   36043917ns
// Atomic version: 133882041ns
TEST(TestFlags, FlagsBenchmark) {
    ZERO_FLAGS();
    const auto start = std::chrono::high_resolution_clock::now();
    int counter = 0;
    for (int i = 0; i < 1000000; i++) {
        if (i % 16 == 0) {
            SET_FLAGS(0x1234);
        }
        if (IS_FLAG_SET(0x0001)) {
            counter++;
        }
        if (IS_FLAG_CLEAR(0x0020)) {
            counter++;
        }
        SET_FLAGS(GET_FLAGS() >> 1);
    }
    const auto finish = std::chrono::high_resolution_clock::now();
    std::cout << "Flags benchmark: " << std::chrono::duration_cast<std::chrono::nanoseconds>(finish-start).count() << "ns" << std::endl;
    std::cout << "Counter is " << counter << std::endl;
}
