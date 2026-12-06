//------------------------------------------------------------------------------
//
// File        : boot.cpp
// Description : Handles the peek/poke/boot protocol over the links to the
//               memory.
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 19/04/2026
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include <exception>
#include <thread>

#include "memloc.h"
using namespace std;

#include "boot.h"
#include "flags.h"
#include "log.h"

Boot::Boot() = default;

Boot::~Boot() = default;

bool Boot::initialise(Memory *memory, Link *links[4]) {
    myBootLen.store(0, std::memory_order_seq_cst);
    myBootLinkNumber.store(-1, std::memory_order_seq_cst);
    myMemory = memory;
    for (int i = 0; i < 4; i++) {
        myLinks[i] = links[i];
    }
    return true;
}

BYTE8 Boot::bootLen() const {
    return myBootLen.load(std::memory_order_seq_cst);
}

int Boot::bootLinkNumber() const {
    return myBootLinkNumber.load(std::memory_order_seq_cst);
}

// See TTH, p53
// Transputer Instruction Set - Appendix ("start") states that the first link to receive a
// byte handles the boot/peek/poke protocol, and that the links are polled in a
// repeating cycle starting at link 0. Any number of sequential peeks/pokes are allowed
// down any link before bootstrap takes place.
// Note that Parachute is not a microcode emulator, and does not have a reset or
// analyse 'pin' (yet).
void Boot::start() {
    myBootLen.store(0, std::memory_order_seq_cst);
    BYTE8 ctrl = 0;
    // Repeatedly read first byte:
    // 'poke': 0 => read address word, data word, store data word at address
    // 'peek': 1 => read word, output word at that address
    // 'boot': x where x>1, x is the length of boot code to read into MemStart onwards
    // CWG p74 states that the address does not need to be word-aligned.
    do {
        int bootLinkNumber = 0;
        Link *bootLink = nullptr;
        while (true) {
            bootLink = myLinks[bootLinkNumber];
            if (bootLink->readAvailable()) {
                logDebugF("Link %d has data available", bootLinkNumber);
                break;
            }
            if (IS_FLAG_SET(EmulatorState_Terminate)) {
                logInfo("Boot terminated");
                return;
            }
            bootLinkNumber = (bootLinkNumber + 1) & 3;
            std::this_thread::yield();
        }
        myBootLinkNumber.store(bootLinkNumber, std::memory_order_seq_cst);

        try {
            ctrl = bootLink->readByte();
            // Check for emulator termination and abandon boot.
            if (IS_FLAG_SET(EmulatorState_Terminate)) {
                logInfo("Boot terminated");
                return;
            }
            if (IS_FLAG_SET(DebugFlags_LinkComms)) {
                logDebugF("Boot ctrl byte = %02X", ctrl);
            }
            switch (ctrl) {
                case BOOT_PEEK: // peek
                    try {
                        WORD32 addr = bootLink->readWord();
                        WORD32 value = 0xDEADF00D;
                        if (myMemory->isLegalMemory(addr)) {
                            value = myMemory->getWord(addr);
                            if (IS_FLAG_SET(DebugFlags_LinkComms)) {
                                logDebugF("Boot-peek @ %08X = %08X", addr, value);
                            }
                        } else {
                            logWarnF("Boot-peek requested read from bad address %08X", addr);
                        }
                        bootLink->writeWord(value);
                    } catch (exception &e) {
                        logFatalF("I/O failure on link %d during boot-peek: %s", myBootLinkNumber.load(std::memory_order_seq_cst), e.what());
                        exit(1);
                    }
                    break;
                case BOOT_POKE:
                    try {
                        WORD32 addr = bootLink->readWord();
                        WORD32 value = bootLink->readWord();
                        if (myMemory->isLegalMemory(addr)) {
                            myMemory->setWord(addr, value);
                            if (IS_FLAG_SET(DebugFlags_LinkComms)) {
                                logDebugF("Boot-poke stored %08X @ %08X", value,  addr);
                            }
                        } else {
                            logWarnF("Boot-poke requested write to bad address %08X value %08X", addr, value);
                        }
                    } catch (exception &e) {
                        logFatalF("I/O failure on link %d during boot-poke: %s", myBootLinkNumber.load(std::memory_order_seq_cst), e.what());
                        exit(1);
                    }
                    break;
                default:
                    myBootLen.store(ctrl, std::memory_order_seq_cst);
                    try {
                        if (IS_FLAG_SET(DebugFlags_LinkComms)) {
                            logDebugF("Primary bootstrap contains 0x%02X bytes", myBootLen.load(std::memory_order_seq_cst));
                        }
                        WORD32 addr = MemStart;
                        for (int i = 0; i < ctrl; i++) {
                            BYTE8 value = bootLink->readByte();
                            // addr is going to be valid, always. There's always at least
                            // 0xff bytes of memory after MemStart.
                            myMemory->setByte(addr++, value);
                        }
                        if (IS_FLAG_SET(DebugFlags_LinkComms)) {
                            logDebugF("Primary bootstrap complete from link %d", myBootLinkNumber.load(std::memory_order_seq_cst));
                        }
                    } catch (exception &e) {
                        logFatalF("I/O failure on link %d during bootstrap: %s", myBootLinkNumber.load(std::memory_order_seq_cst), e.what());
                        exit(1);
                    }
                    break;
            }
        } catch (exception &e) {
            logFatalF("Boot failed to read control byte from link %d: %s", myBootLinkNumber.load(std::memory_order_seq_cst), e.what());
            exit(1);
        }
    } while (ctrl <= 1);
    logDebug("Boot done");
}
