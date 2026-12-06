//------------------------------------------------------------------------------
//
// File        : cpu.cpp
// Description : CPU emulator
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 14/07/2005
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include <exception>

#include "gpioasynclink.h"
using namespace std;

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <string>

#include <iomanip>
#include <iostream>

#include "types.h"
#include "memloc.h"
#include "memory.h"
#include "log.h"
#include "cpu.h"
#include "constants.h"
#include "flags.h"
#include "link.h"
#include "linkfactory.h"
#include "nulllink.h"
#include "opcodes.h"
#include "disasm.h"
#include "symbol.h"
#include "boot.h"

#if defined(PLATFORM_PICO)
constexpr int CLOCK_PIN = 0;
#endif // PLATFORM_PICO

WORD32 HighestSetBit(WORD32 Register) {
	int bitno;
	// Set the 0th bit as a sentinel
	Register |= 0x01;
	for (bitno = 31; bitno != -1; bitno--) {
		if (Register & 0x80000000) {
			return bitno;
		}
		else {
			Register <<= 1;
		}
	}
	logBug("HighestSetBit: sentinel bit not found");
	return 0;
}



CPU::CPU() {
	logDebug("CPU CTOR");
	myBoot = nullptr;
#ifdef DESKTOP
	// Don't forget to initialise the symbol table to something! Client program is responsible for alloc/free of it.
#endif
#if defined(PLATFORM_PICO)
	clock = nullptr;
#endif // PLATFORM_PICO
}

bool CPU::initialise(Memory *memory, Link *links[4]) {
	int i;
	bool allLinksOK = true;
	myMemory = memory;
	for (i = 0; i < 4; i++) {
		if (links[i] == nullptr) {
			myLinks[i] = new NullLink(i, false);
		} else {
			myLinks[i] = links[i];
		}
		try {
			myLinks[i]->initialise();
#if defined(PLATFORM_PICO)
			if (myLinks[i]->getLinkType() == LinkType_GPIO) {
				logInfoF("Adding link %d to the clock handler", i);
				multipleClockableClocker.addClockable((Clockable *)myLinks[i]);
			}
#endif // PLATFORM_PICO
		} catch (exception &e) {
			logFatalF("Could not initialise link %d: %s", i, e.what());
			allLinksOK = false;
		}
	}

	if (!allLinksOK) {
		logFatal("Link initialisation failed");
		return false;
	}

#if defined(PLATFORM_PICO)
	logInfo("Initialising AsyncLinkClock");
	clock = new AsyncLinkClock(CLOCK_PIN, multipleClockableClocker);
	logInfo("Starting clock...");
	clock->start();
	logInfo("Clock started");
#endif // PLATFORM_PICO

	myBoot = new Boot();
	myBoot->initialise(myMemory, myLinks);
	return true;
}

bool CPU::initialise(Memory *memory, LinkFactory *linkFactory) {
	int i;
	Link *links[4];
	bool allLinksOK = true;
	for (i = 0; i < 4; i++) {
		if ((links[i] = linkFactory->createLink(i)) == nullptr) {
			logFatalF("Could not create link %d", i);
			allLinksOK = false;
			break;
		}
	}
	if (!allLinksOK) {
		logFatal("Link creation failed");
		return false;
	}
	return initialise(memory, links);
}

CPU::~CPU() {
	logDebug("CPU DTOR");
	for (auto & myLink : myLinks) {
		if (myLink != nullptr) {
			delete myLink;
			myLink = nullptr;
		}
	}

#if defined(PLATFORM_PICO)
	if (clock != nullptr) {
		logDebug("Stopping clock");
		clock->stop();
		logDebug("Destroying clock");
		delete clock;
	}
#endif // PLATFORM_PICO

	if (myBoot != nullptr) {
		delete myBoot;
		myBoot = nullptr;
	}
	logDebug("CPU DTOR done");
}

/*
 * The EMBEDDED variant just has the monitor with registers, dumps, disassembly,
 * and breakpoints (but no breakpoints set from the command line since there
 * isn't one).
 * The DESKTOP variant adds a symbol table (that can be loaded from a map file),
 * eForth stack address / colon-word / data and return stack diagnostics.
 */
#ifdef DESKTOP

void CPU::initialiseSymbolTable(SymbolTable *symbolTable) {
	mySymbolTable = symbolTable;
}

void CPU::seteForthStackAddresses(WORD32 aSPP, WORD32 aRPP) {
    SPP = aSPP;
    RPP = aRPP;
}

void CPU::DumpeForthDiagnostics(int logLevel) {
	// Shenanigans to build an idea of the currently nested word execution
	// based on colon words, code words, and words/sequences that have funky
	// pop action.
	if (mySymbolTable->addressExists(IPtr - 1)) {
		std::string symbol = mySymbolTable->getSymbolName(IPtr - 1);
		// Ignore jump labels that end in a digit
		char lastChar = symbol.at(symbol.size() - 1);
		if (!isdigit(lastChar)) {
			bool isCode = symbol == "BYE" || symbol == "QRX" ||
				symbol == "TXSTO" || symbol == "STOIO" ||
				symbol == "TDISASM" || symbol == "TERMINATE" ||
				symbol == "DOLIT" || symbol == "DOLST" ||
				symbol == "EXIT" || symbol == "EXECU" || 
				symbol == "DONXT" || symbol == "QBRAN" ||
				symbol == "BRAN" || symbol == "STORE" ||
				symbol == "AT" || symbol == "CSTOR" ||
				symbol == "CAT" || symbol == "RPAT" ||
				symbol == "RPSTO" || symbol == "RFROM" ||
				symbol == "RAT" || symbol == "TOR" ||
				symbol == "SPAT" || symbol == "SPSTO" ||
				symbol == "DROP" || symbol == "DUPP" ||
				symbol == "SWAP" || symbol == "OVER" ||
				symbol == "ZLESS" || symbol == "ANDD" ||
				symbol == "ORR" || symbol == "XORR" ||
				symbol == "UMPLUS" || symbol == "UMMOD";
			if (isCode) {
				CodeSymbol = symbol;
			}
			// DOUSE has a rapid double pop action :)
			if (!WordStack.empty() && WordStack.back() == "DOUSE" && CodeSymbol == "EXIT") {
				WordStack.pop_back();
			}
			if ((symbol == "EXIT" || symbol == "DOVAR" || symbol == "EXECU") && !WordStack.empty()) {
				WordStack.pop_back();
			} else {
				if (symbol == "DOLST") {
					WordStack.push_back(PossiblyColonWord);
				} else {
					PossiblyColonWord = symbol;
				}
			}
		}
	}
	if (WordStack.empty() && CodeSymbol == "") {
		logFormat(logLevel, "Words: empty");
	} else {
		std::string words;
		for (auto word: WordStack) {
			words += word + " ";
		}
		if (CodeSymbol != "") {
			words += "[" + CodeSymbol + "]";
		}
		logFormat(logLevel, "Words: %s", words.c_str());
	}

	// Turn off memory access diagnostics while we access memory...
	WORD32 oldflags = FLAGS_MASKED_WITH(DebugFlags_MemAccessDebugLevel);
	CLEAR_FLAGS(DebugFlags_MemAccessDebugLevel);

	// eForth registers from the workspace...
	WORD32 SPX = myMemory->getWord(Wdesc_WPtr(Wdesc) + 4); // Word[1]
	WORD32 IP = myMemory->getWord(Wdesc_WPtr(Wdesc) + 8);  // Word[2]
	WORD32 RP = myMemory->getWord(Wdesc_WPtr(Wdesc) + 12); // Word[3]
	logFormat(logLevel, "SP #%08X %c RP #%08X %c IP #%08X%s", SPX, (SPX == SPP ? 'E' : ' '), RP, (RP == RPP ? 'E' : ' '), IP, mySymbolTable->possibleSymbolString(IP).c_str());

	// Note: if the sizes of the stacks change, the i<XX will need changing in these loops:
	// Data stack...
	for (WORD32 i=0,a=SPP; SPX != 0 && a>SPX && i<176; i++,a-=4) {
       		WORD32 w = myMemory->getWord(a-4);
		logFormat(logLevel, "SP[%3d]@#%08X:#%08X%s", i, a-4, w, mySymbolTable->possibleSymbolString(w).c_str());
	}
	// Return stack...
	for (WORD32 i=0,a=RPP; RP != 0 && a>RP && i<64; i++,a-=4) {
		WORD32 w = myMemory->getWord(a-4);
		logFormat(logLevel, "RP[%3d]@#%08X:#%08X%s", i, a-4, w, mySymbolTable->possibleSymbolString(w).c_str());
	}

	// Restore memory access diagnostics.
	SET_FLAGS(oldflags);
}

#endif // DESKTOP

void CPU::addBreakpoint(const WORD32 breakpointAddress) {
	BreakpointAddresses.insert(breakpointAddress);
}

void CPU::removeBreakpoint(const WORD32 breakpointAddress) {
	if (BreakpointAddresses.erase(breakpointAddress) == 0) {
		logInfoF("Breakpoint not present: %08X", breakpointAddress);
	}
}

void CPU::showBreakpointAddresses() {
    if (BreakpointAddresses.empty()) {
        logInfo("No breakpoints are set");
    } else {
        for (set<WORD32>::const_iterator iter = BreakpointAddresses.begin();
             iter != BreakpointAddresses.end(); iter++) {
            logInfoF("Breakpoint %08X", *iter);
        }
    }
}

void CPU::DumpRegs(const int logLevel) const {
	logFormat(logLevel, "%c%c%c%c%c%c%c A #%08X B #%08X C #%08X W #%08X",
		(Wdesc_HiPriority(Wdesc) ? 'H' : 'L'),
		(IS_FLAG_SET(EmulatorState_ErrorFlag) ? 'E' : '-'),
		(IS_FLAG_SET(EmulatorState_FErrorFlag) ? 'F' : '-'),
		(IS_FLAG_SET(EmulatorState_HaltOnError) ? 'H' : '-'),
		(IS_FLAG_SET(EmulatorState_DescheduleRequired) ? 'D' :
		(IS_FLAG_SET(EmulatorState_DeschedulePending) ? 'd' : '-')),
		(IS_FLAG_SET(EmulatorState_Interrupt) ? 'I' : '-'),
		(IS_FLAG_SET(EmulatorState_Terminate) ? 'T' : '-'),
		Areg, Breg, Creg, Wdesc);
#ifdef DESKTOP
	const bool aSymbol = mySymbolTable->addressExists(Areg);
	const bool bSymbol = mySymbolTable->addressExists(Breg);
	const bool cSymbol = mySymbolTable->addressExists(Creg);
	const bool wSymbol = mySymbolTable->addressExists(Wdesc);
	if (aSymbol | bSymbol | cSymbol | wSymbol) {
		logFormat(logLevel, "        A %9s B %9s C %9s W %9s",
			mySymbolTable->symbolOrEmptyString(Areg).c_str(), mySymbolTable->symbolOrEmptyString(Breg).c_str(),
			mySymbolTable->symbolOrEmptyString(Creg).c_str(), mySymbolTable->symbolOrEmptyString(Wdesc).c_str());
	}
	const bool oSymbol = mySymbolTable->addressExists(Oreg);
	const bool iSymbol = mySymbolTable->addressExists(IPtr);
	logFormat(logLevel,   "        O #%08X I #%08X", Oreg, IPtr);
	if (oSymbol | iSymbol) {
		logFormat(logLevel, "        O %9s I %9s",
			mySymbolTable->symbolOrEmptyString(Oreg).c_str(), mySymbolTable->symbolOrEmptyString(IPtr).c_str());
	}
#endif // DESKTOP
}

void CPU::DumpQueueRegs(int logLevel) const {
	logFormat(logLevel, "        Hf#%08X Hb#%08X Lf#%08X Lb#%08X",
		HiHead, HiTail, LoHead, LoTail);
}

void CPU::DumpClockRegs(int logLevel, WORD32 instCycles) const {
	int qr;
	qr = LoClock - LoClockLastQuantumExpiry;
	if (qr >= MaxQuantum)
		qr = 0;
	else
		qr = MaxQuantum - qr;
	logFormat(logLevel, "        Hc#%08X Lc#%08X Qr#%08X C##%08X",
		HiClock, LoClock, qr, instCycles);
}

// Disassemble from addr all full instructions up to addr+maxlen
// return number of bytes actually disassembled, i.e. don't
// disassemble a part instruction.
// Coalesce pfix/nfix
WORD32 CPU::disassembleRange(WORD32 addr, WORD32 maxlen) {
	char line[256];
	char misc[256];
	WORD32 caddr;
	WORD32 clen = 0;
	WORD32 retval = 0;
	WORD32 cOreg = 0;
	WORD32 oprStart = addr;
	WORD32 i;
	line[0] = '\0';
#if defined(PLATFORM_WINDOWS)
	sprintf_s(line, 256, "%08X ", addr);
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_PICO)
	snprintf(line, 256, "%08X ", addr);
#endif
	for (caddr = addr; caddr < addr + maxlen; caddr++) {
		BYTE8 b = myMemory->getInstruction(caddr);
		// Decode it
		BYTE8 cInstruction = b & 0xf0;
		cOreg |= (b & 0x0f);
#if defined(PLATFORM_WINDOWS)
		sprintf_s(misc, 256, "%02X ", b);
		strcat_s(line, 256, misc); // TODO: fix potential BUFFER OVERFLOW
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_PICO)
		snprintf(misc, 256, "%02X ", b);
		strcat(line, misc); // TODO: fix potential BUFFER OVERFLOW
#endif
		clen++;
		switch (cInstruction) {
			case D_pfix:
				cOreg <<= 4;
				if (clen > 8) {
					logWarn("More than 8 prefixes disassembled: this is either not code, or badly optimised code");
				}
				break;
			case D_nfix:
				cOreg = (~cOreg) << 4;
				if (clen > 8) {
					logWarn("More than 8 prefixes disassembled: this is either not code, or badly optimised code");
				}
				break;
			case D_opr:
				// Unless we interpret the code before this, we
				// have no way of knowing what Areg might be
				// set to. This is only a problem when
				// cInstruction is fpentry, and Areg codes for
				// a floating point instruction. So just say 0,
				// for Areg, and this'll cause ?fp? to be used.
#if defined(PLATFORM_WINDOWS)
				for (i = 0; i < 8 - clen; i++) {
					strcat_s(line, 256, "   ");
				}
				strcat_s(line, 256, disassembleIndirectOperation(cOreg, 0)); // TODO: fix potential BUFFER OVERFLOW
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
				for (i = 0; i < 8 - clen; i++) {
					strcat(line, "   ");
				}
				strcat(line, disassembleIndirectOperation(cOreg, 0)); // TODO: fix potential BUFFER OVERFLOW
#endif
				logInfo(line);
				// initialise for next op
				oprStart = caddr + 1;
#if defined(PLATFORM_WINDOWS)
				sprintf_s(line, 256, "%08X ", oprStart);
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_PICO)
				snprintf(line, 256, "%08X ", oprStart);
#endif
				cOreg = 0;
				retval += clen;
				clen = 0;
				break;
			default: // another direct instruction
#if defined(PLATFORM_WINDOWS)
				for (i = 0; i < 8 - clen; i++) {
					strcat_s(line, 256, "   ");
				}
				strcat_s(line, 256, disassembleDirectOperation(cInstruction, cOreg)); // TODO: fix potential BUFFER OVERFLOW
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
				for (i = 0; i < 8 - clen; i++) {
					strcat(line, "   ");
				}
				strcat(line, disassembleDirectOperation(cInstruction, cOreg)); // TODO: fix potential BUFFER OVERFLOW
#endif
				logInfo(line);
				// initialise for next op
				oprStart = caddr + 1;
#if defined(PLATFORM_WINDOWS)
				sprintf_s(line, 256, "%08X ", oprStart);
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_PICO)
				snprintf(line, 256, "%08X ", oprStart);
#endif
				cOreg = 0;
				retval += clen;
				clen = 0;
				break;
		}
	}
	return retval;
}

void CPU::disassembleCurrInstruction(int logLevel) {
	switch (Instruction) {
		case D_pfix:
		case D_nfix:
			if (FLAGS_MASKED_WITH(DebugFlags_DebugLevel) >= Debug_OprCodes) {
				// The IPtr of this instruction is needed for prefixes
#ifdef DESKTOP
				logFormat(logLevel, "#%08X%s: %s", IPtr - 1, 
					mySymbolTable->possibleSymbol(IPtr - 1),
					disassembleDirectOperation(Instruction, Oreg));
#endif
#ifdef EMBEDDED
				logFormat(logLevel, "#%08X: %s", IPtr - 1, 
					disassembleDirectOperation(Instruction, Oreg));
#endif
			}
			break;
		case D_opr:
			if (FLAGS_MASKED_WITH(DebugFlags_DebugLevel) >= Debug_Disasm) {
				if (FLAGS_MASKED_WITH(DebugFlags_DebugLevel) >= Debug_OprCodes) {
#ifdef DESKTOP
					logFormat(logLevel, ">%08X%s: %s", IPtr - 1,
							mySymbolTable->possibleSymbol(IPtr - 1),
							disassembleIndirectOperation(Oreg, Areg));
#endif
#ifdef EMBEDEDD
					logFormat(logLevel, ">%08X: %s", IPtr - 1,
							disassembleIndirectOperation(Oreg, Areg));
#endif
				} else {
					logFormat(logLevel, "#%08X: %s",
							InstructionStartIPtr,
							disassembleIndirectOperation(Oreg, Areg));
				}
			}
			break;
		default: // another direct instruction
			if (FLAGS_MASKED_WITH(DebugFlags_DebugLevel) >= Debug_Disasm) {
				if (FLAGS_MASKED_WITH(DebugFlags_DebugLevel) >= Debug_OprCodes) {
#ifdef DESKTOP
					logFormat(logLevel, ">%08X%s: %s", IPtr - 1,
							mySymbolTable->possibleSymbol(IPtr - 1),
							disassembleDirectOperation(Instruction, Oreg));
#endif
#ifdef EMBEDDED
					logFormat(logLevel, ">%08X: %s", IPtr - 1,
							disassembleDirectOperation(Instruction, Oreg));
#endif
				} else {
					logFormat(logLevel, "#%08X: %s",
							InstructionStartIPtr,
							disassembleDirectOperation(Instruction, Oreg));
				}
			}
			break;
	}

}

void dumpFlags() {
	const WORD32 flags = GET_FLAGS();
	logInfoF("F %08X", flags);
	if (flags & EmulatorState_ErrorFlag)
		logInfo("-- ERROR");
	if (flags & EmulatorState_HaltOnError)
		logInfo("-- HALT ON ERROR");
	if (flags & EmulatorState_FErrorFlag)
		logInfo("-- FLOATING POINT ERROR");
	if (flags & EmulatorState_J0Break)
		logInfo("-- JUMP 0 BREAK");
	if (flags & EmulatorState_DeschedulePending)
		logInfo("-- DESCHEDULE PENDING");
	if (flags & EmulatorState_DescheduleRequired)
		logInfo("-- DESCHEDULE REQUIRED");
	if (flags & EmulatorState_Interrupt)
		logInfo("-- INTERRUPT");
	if (flags & EmulatorState_BadInstruction)
		logInfo("-- BAD INSTRUCTION");
	if (flags & EmulatorState_QueueInstruction)
		logInfo("-- QUEUE INSTRUCTION");
	if (flags & EmulatorState_TimerInstruction)
		logInfo("-- TIMER INSTRUCTION");
}

// Monitor. Return true to single step to next instruction; false to quit emulator or monitor (check flags).
inline bool CPU::monitor(void) {
	char instr[80];
	size_t len;
	WORD32 a1, a2;

	// The instruction has just been disassembled, but we allow for
	// other commands to be issued. Return exits the monitor,
	// causing interpretation to continue.
	while (true) {
		logPrompt();
		getInput(instr, 80);
		len = strlen(instr);
		if (len > 0) {
			instr[len - 1] = '\0';
		}
		len --;
		if (len == 0) {
			return true;
		}
		if (strcmp(instr, "h") == 0 || strcmp(instr, "?") == 0) {
			//       12345678901234567890123456789012345678901234567890123456789012345678901234567890
			logInfo("Monitor commands:");
			logInfo("ci                   disassemble current instruction");
			logInfo("di [addr [len]]      disassemble from addr (hex) for len (hex) bytes");
			logInfo("db [addr [len]]      dump hex bytes/ASCII from addr (hex) for len (hex) bytes");
			logInfo("dw [addr [len]]      dump hex words/ASCII from addr (hex) for len (hex) words");
			logInfo("w [len]              dump hex words/ASCII from Wptr for len (hex) words;");
			logInfo("                     default len = current Workspace size");
			logInfo("b addr  or  b+ addr  add addr (hex) as a breakpoint");
			logInfo("b- addr              remove addr (hex) as a breakpoint");
			logInfo("b?  or  b <no args>  display all breakpoint addresses");
			logInfo("<return>             single-step current instruction");
			logInfo("r                    display all registers (depends on register display flags)");
			logInfo("rq                   display queue registers");
			logInfo("rc                   display clock registers");
			logInfo("f                    display flags");
			logInfo("s                    display all state: registers, flags, current disassembly");
			logInfo("q                    quit emulator");
			logInfo("t                    toggle disassembly of opr/memory R/W");
			logInfo("g                    'go': quit monitor, continue interpretation");
			logInfo("                     (until any breakpoints reached)");
		}
		if (strcmp(instr, "r") == 0) {
			DumpRegs(LOGLEVEL_INFO);
			if (IS_FLAG_SET(EmulatorState_QueueInstruction))
				DumpQueueRegs(LOGLEVEL_INFO);
			if (IS_FLAG_SET(EmulatorState_TimerInstruction))
				DumpClockRegs(LOGLEVEL_INFO, InstCycles+MemCycles);
		} else if (strcmp(instr, "rq") == 0) {
			DumpQueueRegs(LOGLEVEL_INFO);
		} else if (strcmp(instr, "rc") == 0) {
			DumpClockRegs(LOGLEVEL_INFO, InstCycles+MemCycles);
		} else if (strcmp(instr, "ci") == 0) {
			disassembleCurrInstruction(LOGLEVEL_INFO);
		} else if (strncmp("di", instr, 2) == 0) {
			if (sscanf(instr, "di %x %x", &a1, &a2) == 2) {
				CurrDisasmAddress = a1;
				CurrDisasmLen = a2;
			} else if (sscanf(instr, "di %x", &a1) == 1) {
				CurrDisasmAddress = a1;
			}
			CurrDisasmAddress += disassembleRange(CurrDisasmAddress, CurrDisasmLen);
		} else if (strncmp("db", instr, 2) == 0) {
			if (sscanf(instr, "db %x %x", &a1, &a2) == 2) {
				CurrDataAddress = a1;
				CurrDataLen = a2;
			} else if (sscanf(instr, "db %x", &a1) == 1) {
				CurrDataAddress = a1;
			}
			//logInfoF("db addr %08X len %08X", CurrDataAddress, CurrDataLen);
			myMemory->hexDump(CurrDataAddress, CurrDataLen);
			CurrDataAddress += CurrDataLen;
		} else if (strncmp("dw", instr, 2) == 0) {
			if (sscanf(instr, "dw %x %x", &a1, &a2) == 2) {
				CurrDataAddress = a1;
				CurrDataLen = a2;
			} else if (sscanf(instr, "dw %x", &a1) == 1) {
				CurrDataAddress = a1;
			}
			//logInfoF("dw addr %08X len %08X", CurrDataAddress, CurrDataLen);
			myMemory->hexDumpWords(CurrDataAddress, CurrDataLen);
			CurrDataAddress += CurrDataLen;
		} else if (strncmp("w", instr, 1) == 0) {
			CurrDataAddress = Wdesc_WPtr(Wdesc);
			if (sscanf(instr, "w %x", &a1) == 1) {
				CurrDataLen = a1 << 2;
			} else {
				CurrDataLen = LastAjwInBytes;
			}
			myMemory->hexDumpWords(CurrDataAddress, CurrDataLen);
		} else if (strncmp("b?", instr, 2) == 0) {
			showBreakpointAddresses();
		} else if (strncmp("b+", instr, 2) == 0) {
			if (sscanf(instr, "b+ %x", &a1) == 1) {
				addBreakpoint(a1);
			}
		} else if (strncmp("b-", instr, 2) == 0) {
			if (sscanf(instr, "b- %x", &a1) == 1) {
				removeBreakpoint(a1);
			}
		} else if (strncmp("b", instr, 1) == 0) {
			if (sscanf(instr, "b %x", &a1) == 1) {
				addBreakpoint(a1);
			} else {
				showBreakpointAddresses();
			}
		} else if (strcmp(instr, "s") == 0) {
			DumpRegs(LOGLEVEL_DEBUG);
			DumpQueueRegs(LOGLEVEL_DEBUG);
			DumpClockRegs(LOGLEVEL_DEBUG, InstCycles+MemCycles);
			dumpFlags();
			disassembleCurrInstruction(LOGLEVEL_INFO);
		} else if (strcmp(instr, "f") == 0) {
			dumpFlags();
		} else if (strcmp(instr, "q") == 0) {
			SET_FLAGS(EmulatorState_Terminate);
			return false;
		} else if (strcmp(instr, "t") == 0) {
			if (IS_FLAG_SET(Debug_OprCodes)) {
				logInfo("Stopping disassembly");
				CLEAR_FLAGS(Debug_OprCodes);
				CLEAR_FLAGS(MemAccessDebug_ReadWriteData);
			} else {
				logInfo("Starting disassembly");
				SET_FLAGS(Debug_OprCodes);
				SET_FLAGS(MemAccessDebug_ReadWriteData);
			}
		} else if (strcmp(instr, "g") == 0) {
			CLEAR_FLAGS(DebugFlags_Monitor);
			return false;
		} else {
			logWarnF("Unknown monitor command '%s'", instr);
		}
		logInfo("");
	}
}

bool CPU::swapContextForBreakpointInstruction(void) {
	bool hiPriority = Wdesc_HiPriority(Wdesc);
	WORD32 BreakpointContext = hiPriority ? MemStart : MemStart + 2;
	WORD32 currWdesc = Wdesc;
	WORD32 currIPtr = IPtr;
	Wdesc = myMemory->getWord(BreakpointContext);
	IPtr = myMemory->getWord(BreakpointContext + 4);
	myMemory->setWord(BreakpointContext, currWdesc);
	myMemory->setWord(BreakpointContext + 4, currIPtr);
	SET_FLAGS(EmulatorState_BreakpointInstruction);
	return hiPriority;
}

void CPU::interpret(void) {
	// Execute instruction or idle, assuming one cycle per instruction unless set otherwise.
	InstCycles = 1;

	if (Wdesc == IdleProcess_p) {
		if (IS_FLAG_SET(DebugFlags_DebugLevel | DebugFlags_Monitor)) {
#ifdef DESKTOP
			logFormat(LOGLEVEL_DEBUG, "#%08X%s: ** idle **", IPtr - 1,
				mySymbolTable->possibleSymbol(IPtr - 1));
#endif
#ifdef EMBEDDED
			logFormat(LOGLEVEL_DEBUG, "#%08X: ** idle **", IPtr - 1);
#endif
		}
		// Clear pre-execute flags
		MASK_FLAGS(FlagMask);
		SET_FLAGS(InterpFlagSet);
	} else {
		bool hitBreakpoint = IS_FLAG_SET(EmulatorState_BreakpointInstruction) ||
							 BreakpointAddresses.count(IPtr) == 1;

		// Fetch the current instruction
		CurrInstruction = myMemory->getInstruction(IPtr++);
		// Decode it
		Instruction = CurrInstruction & 0xf0;
		Oreg |= (CurrInstruction & 0x0f);

		//logDebugF("CurrInstruction =0x%02X Oreg=0x%08X", CurrInstruction, Oreg);
		// Disassemble it
		if (IS_FLAG_SET(DebugFlags_DebugLevel | DebugFlags_Monitor)) {
			disassembleCurrInstruction(LOGLEVEL_DEBUG);
		}
		if (hitBreakpoint) {
			logInfo("*** BREAKPOINT");
			SET_FLAGS(DebugFlags_Monitor); // Enable monitor mode, until you exit it with 'g' (or 'q').
			CLEAR_FLAGS(EmulatorState_BreakpointInstruction); // Will be set on the next breakpoint instruction.
		}
		if (hitBreakpoint || IS_FLAG_SET(DebugFlags_Monitor)) {
			if (!monitor()) {
				return; // it's terminated if it returns false
			}
		}

#ifdef EMBEDDED
		// TODO if enter-monitor button detected (perhaps on each quantum expiry?) enter monitor mode..
#endif // EMBEDDED

		// Clear pre-execute flags
		MASK_FLAGS(FlagMask);
		SET_FLAGS(InterpFlagSet);
		// No schedule required as of yet. This will point to a process's
		// workspace if that process should be scheduled, after the
		// instruction has executed. 0 is a valid workspace, so initialise this to NotProcess_p (mint).
		ScheduleWdesc = NotProcess_p;
		// Interpret... save Oreg in case we have a bad instruction
		OldOreg = Oreg;
		switch (Instruction) {
			case D_j: // jump
				if (Oreg == 0) {
					if (IS_FLAG_SET(EmulatorState_TVS)) {
						logInfo("j 0 in TVS; terminating");
						SET_FLAGS(EmulatorState_Terminate);
					}
					if (IS_FLAG_SET(EmulatorState_J0Break)) {
						logInfo("*** Breakpoint (j 0) ***");
						bool hiPriority = swapContextForBreakpointInstruction();
						InstCycles = hiPriority ? 11 : 13;
					} else {
						logWarn("j: 0, but j 0 break not set");
					}
				}
				if (Oreg == -2) {
					logWarn("j: infinite loop - premature end?");
				} else {
					IPtr += Oreg;
					InstCycles = 3;
					// TODO only deschedule low priority processes
					if (IS_FLAG_SET(EmulatorState_DeschedulePending))
						SET_FLAGS(EmulatorState_DescheduleRequired);
					else
						CLEAR_FLAGS(EmulatorState_DescheduleRequired);
				}
				break;

			case D_ldlp: // load local pointer
				PUSH(Wdesc_WPtr(Wdesc) + (Oreg << 2));
				break;

			case D_pfix: // prefix
				Oreg <<= 4;
				break;

			case D_ldnl: // load non local
				Areg = myMemory->getWord(Areg + (Oreg << 2));
				InstCycles++;
				break;

			case D_ldc: // load constant
				PUSH(Oreg);
				break;

			case D_ldnlp: // load non local pointer
				Areg += Oreg << 2;
				break;

			case D_nfix: // negative prefix
				Oreg = (~Oreg) << 4;
				break;

			case D_ldl: // load local
				PUSH(myMemory->getWord(Wdesc_WPtr(Wdesc) + (Oreg << 2)));
				InstCycles++;
				break;

			case D_adc: { // add constant checked
				WORD32 AregSign = Areg & SignBit;
				WORD32 OregSign = Oreg & SignBit;
				WORD32 result = Areg + Oreg;
				Areg = result;
				WORD32 resultSign = Areg & SignBit;
				if (AregSign == OregSign && AregSign != resultSign) {
					SET_FLAGS(EmulatorState_ErrorFlag);
				}
			}
			break;

			case D_call: // call
				InstCycles = 7;
				Wdesc -= 16;
				myMemory->setWord(Wdesc_WPtr(Wdesc), IPtr);
				myMemory->setWord(Wdesc_WPtr(Wdesc) + 4, Areg);
				myMemory->setWord(Wdesc_WPtr(Wdesc) + 8, Breg);
				myMemory->setWord(Wdesc_WPtr(Wdesc) + 12, Creg);
				Areg = IPtr; // cwg says NextInst
				Breg = Creg; // Spec says 'undefined' but this is what happens. Creg becomes 'undefined'.
				IPtr += Oreg;
				break;

			case D_cj: // conditional jump
				if (Areg == 0) {
					IPtr += Oreg;
					InstCycles = 4;
				} else {
					InstCycles++;
					DROP();
				}
				break;

			case D_ajw: // adjust workspace
				LastAjwInBytes = Oreg << 2; // convenience store of current workspace size (in bytes) for the monitor w command
				Wdesc += LastAjwInBytes;
				break;

			case D_eqc: // equals constant
				Areg = (Areg == Oreg);
				InstCycles++;
				break;

			case D_stl: // store local
				myMemory->setWord(Wdesc_WPtr(Wdesc) + (Oreg << 2), Areg);
				DROP();
				break;

			case D_stnl: // store non local
				myMemory->setWord(Areg + (Oreg << 2), Breg);
				Areg = Creg;
				InstCycles++;
				break;

			case D_opr: // operate
				switch (Oreg) {

					case O_rev: { // reverse
						WORD32 t = Areg;
						Areg = Breg;
						Breg = t;
					}
					break;

					case O_add: { // add checked
						WORD32 BregSign = Breg & SignBit;
						WORD32 AregSign = Areg & SignBit;
						Areg += Breg;
						WORD32 resultSign = Areg & SignBit;
						if (BregSign == AregSign && BregSign != resultSign) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						}
						Breg = Creg;
					}
					break;

					case O_sub: { // subtract checked
						WORD32 BregSign = Breg & SignBit;
						WORD32 AregSign = Areg & SignBit;
						Areg = Breg - Areg;
						WORD32 resultSign = Areg & SignBit;
						if ((BregSign != AregSign) && (AregSign == resultSign)) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						}
						Breg = Creg;
					}
					break;

					case O_mul: { // multiply checked
						// From "Hacker's Delight, 2nd ed", Henry S. Warren. p32
						// "The test can be simplified if unsigned division is
						// available..."

						// logInfoF("mul: Areg %08X Breg %08X", Areg, Breg);

						WORD32 c = (Areg & SignBit) == (Breg & SignBit) ?
							0x7FFFFFFF : // 2^31 - 1
							0x80000000 ; // 2^31
						WORD32 uAreg = (Areg & SignBit) ? ~Areg + 1 : Areg;
						WORD32 uBreg = (Breg & SignBit) ? ~Breg + 1 : Breg;
						bool overflow = Breg != 0 && (uAreg > (c / uBreg));
						// logInfoF("mul: c: %08X uAreg %08X uBreg %08X", c, uAreg, uBreg);
						if (overflow) {
							SET_FLAGS(EmulatorState_ErrorFlag);
							// std::cout << "mul: overflow" << std::endl;
						}
						Areg *= Breg;

						// logInfoF("mul: result: %08X\n", Areg);
						Breg = Creg;
						InstCycles = BitsPerWord + 6;
					}
					break;

					case O_div: // divide
						if ((Areg == 0) || ((Areg == 0xFFFFFFFF) && (Breg == SignBit))) {
							SET_FLAGS(EmulatorState_ErrorFlag);
							Breg = Creg;
						} else {
							WORD32 absAreg = abs((SWORD32)Areg);
							WORD32 absBreg = abs((SWORD32)Breg);
							Areg = (SWORD32)Breg / (SWORD32)Areg;
							Breg = Creg;
							// With thanks to Mike Bruestle's analysis & TVS
							Creg = absBreg - (abs((SWORD32)Areg) | 1) * absAreg;
							InstCycles = BitsPerWord + 10;
						}
						break;

					case O_rem: // remainder
						if (Areg == 0) {
							Areg = Breg;
							Breg = Creg;
							SET_FLAGS(EmulatorState_ErrorFlag);
						} else {
							if ((Areg == 0xFFFFFFFF) && (Breg == SignBit)) {
								Areg = 0;
								Breg = Creg;
								Creg = 0;
							} else {
								Areg = (SWORD32)Breg % (SWORD32)Areg;
								Breg = Creg;
								Creg = abs((SWORD32)Areg);
							}
						}
						InstCycles = BitsPerWord + 5;
						break;

					case O_sum: // sum unchecked
						Areg += Breg;
						Breg = Creg;
						break;

					case O_diff: // difference unchecked
						Areg = Breg - Areg;
						Breg = Creg;
						break;

					case O_prod: // product unchecked
						InstCycles = HighestSetBit(Areg) + 4;
						Areg *= Breg;
						Breg = Creg;
						break;

					case O_and: // bitwise and
						Areg &= Breg;
						Breg = Creg;
						break;

					case O_or: // bitwise or
						Areg |= Breg;
						Breg = Creg;
						break;

					case O_xor: // bitwise exclusive or
						Areg ^= Breg;
						Breg = Creg;
						break;

					case O_not: // bitwise complement
						Areg = ~Areg;
						break;

					case O_shl: // shift left unsigned
						InstCycles = Areg + 2;
						if (Areg >= BitsPerWord) {
							logDebug("shl: Areg >= 32");
							InstCycles++;
							Areg = 0;
						} else {
							Areg = Breg << Areg;
						}
						Breg = Creg;
						break;

					case O_shr: // shift right unsigned
						InstCycles = Areg + 2;
						if (Areg >= BitsPerWord) {
							logDebug("shr: Areg >= 32");
							InstCycles++;
							Areg = Breg = 0;
						} else {
							Areg = Breg >> Areg;
						}
						Breg = Creg;
						break;

					case O_gt: { // greater than signed
						SWORD32 sAreg = (SWORD32)Areg;
						SWORD32 sBreg = (SWORD32)Breg;
						Areg = (sBreg > sAreg);
						Breg = Creg;
						InstCycles++;
					}
					break;

					case O_lend: { // loop end
						WORD32 Count = myMemory->getWord(Breg + 4);
						myMemory->setWord(Breg + 4, Count - 1);
						if (Count > 1) { // loop back
							myMemory->setWord(Breg, myMemory->getWord(Breg) + 1);
							IPtr -= Areg;
							InstCycles = 10;
						} else {
							InstCycles = 5;
						}
						// TODO Should the deschedule only occur when looping back?
						// See CWG p40, "[descheduling] will occur after the next j or lend instruction executed."
						// What does 'executed' mean? Every time, or only when loop effected?
						// Instruction set summary seems to imply this...
						// If there's a deschedule pending, set the required flag, so
						// that it actually occurs.
						// TODO Only deschedule low priority processes.
						if (IS_FLAG_SET(EmulatorState_DeschedulePending)) {
							SET_FLAGS(EmulatorState_DescheduleRequired);
						}
					}
					break;

					case O_bcnt: // byte count
						Areg <<= 2;
						InstCycles++;
						break;

					case O_wcnt: // word count
						Creg = Breg;
						Breg = Areg & ByteSelectMask;
						Areg  = ((SWORD32)Areg) >> 2;
						InstCycles = 5;
						break;

					case O_ldpi: // Load pointer to instruction
						Areg += IPtr;
						InstCycles++;
						break;

					case O_mint: // Minimum integer
						PUSH(NotProcess_p);
						break;

					case O_bsub: // byte subscript Areg[Breg]
						Areg += Breg;
						Breg = Creg;
						break;

					case O_wsub: // word subscript
						Areg += (Breg << 2);
						Breg = Creg;
						InstCycles++;
						break;

					case O_move: // move message
						if ( (! ((Creg <= Breg) && (Breg < (Creg + Areg))) ) &&
							(! ((Breg <= Creg) && (Creg < (Breg + Areg))) ) ) {
							InstCycles = 8;
							SET_FLAGS(EmulatorState_Interrupt);
							// Copies Areg bytes starting
							// at Creg to the block
							// starting at Breg
							myMemory->blockCopy(Areg, Creg, Breg);
							} else {
								logWarn("move: blocks overlap");
							}
						break;

					case O_in: {
						// Input message of length Areg bytes from channel pointed
						// to by Breg to memory at Creg. Takes 2w+18 iff
						// communication proceeds, or 20 iff communication waits, and
						// DescheduleFlag is set.
						// See memory::blockCopy for details of timing.
						InstCycles = 18;
						// TODO: should we deschedule only when communication waits?
						// Instruction set summary seems to imply this..
						SET_FLAGS(EmulatorState_Interrupt);
						Link *myLink = nullptr;
						switch (Breg) {
							// Need to be able to do a blockcopy-type operation from the
							// Node Server for proper timing..... or fudge the memory
							// cycle count mechanism for this special case.
							case Link0Input:
								myLink = myLinks[0];
								break;
							case Link1Input:
								myLink = myLinks[1];
								break;
							case Link2Input:
								myLink = myLinks[2];
								break;
							case Link3Input:
								myLink = myLinks[3];
								break;
							default: // Do input from memory channel
								if (myMemory->isLegalMemory(Creg) &&
									myMemory->isLegalMemory(Creg + Areg)) {
									WORD32 WorkSpace = myMemory->getWord(Breg);
									if (Wdesc_WPtr(WorkSpace) == NotProcess_p) {
										// This in reached the rendezvous first
										myMemory->setWord(W_POINTER(Wdesc), Creg);
										myMemory->setWord(Breg, Wdesc);
										InstCycles = 20;
										SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
									} else {
										// The out reached the rendezvous first
										WORD32 ChanAddr = myMemory->getWord(W_POINTER(WorkSpace));
										// Copy Areg bytes from ChanAddr to Creg
										myMemory->blockCopy(Areg, ChanAddr, Creg);
										// Reset channel to unused
										myMemory->setWord(Breg, NotProcess_p);
										// Request a schedule of the process at WorkSpace
										logDebugF("Requesting schedule of in's out process #%08X", WorkSpace);
										ScheduleWdesc = WorkSpace;
									}
									} else {
										logWarnF("in to bad memory area Creg=%08X Areg=%08X", Creg, Areg);
									}
								break;
						}
						// Now start input from real links
						if (myLink != nullptr) {
							// TODO Link direction 'bug' - you can 'IN' against an output link, and it'll effect an output.
							// (Determined by M.Bruestle 22jan2012)
							myLink->readDataAsync(Wdesc, myMemory->getAddr(Creg), Areg);
							// myLink->readComplete() will be called at the end of interpret(), data will be transferred
							// to physical memory Creg[0..Areg], and when done this process (that we deschedule here)
							// will be rescheduled.
							SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
						}
					}
					break;

					case O_out: {
						// Output message of length Areg bytes to the channel
						// pointed to by Breg from memory at Creg
						// takes 2w+20 iff communication proceeds, or 20 iff
						// communication waits, and DescheduleFlag is set.
						// See memory::blockCopy for details of timing.
						logDebugF("Out for process 0x%08X on channel 0x%08X from memory 0x%08X length %d", Wdesc, Breg, Creg, Areg);
						InstCycles = 20;
						// TODO: should we deschedule only when communication waits?
						Link *myLink = nullptr;
						switch (Breg) {
							case Link0Output:
								myLink = myLinks[0];
								break;
							case Link1Output:
								myLink = myLinks[1];
								break;
							case Link2Output:
								myLink = myLinks[2];
								break;
							case Link3Output:
								myLink = myLinks[3];
								break;
							default: // Do output to memory channel
								if (myMemory->isLegalMemory(Creg) &&
									myMemory->isLegalMemory(Creg + Areg)) {
									WORD32 WorkSpace = myMemory->getWord(Breg);
									if (Wdesc_WPtr(WorkSpace) == NotProcess_p) {
										// This out reached the rendezvous first
										myMemory->setWord(W_POINTER(Wdesc), Creg);
										myMemory->setWord(Breg, Wdesc);
										InstCycles = 20;
										SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
									} else {
										WORD32 BufAddr = myMemory->getWord(W_POINTER(WorkSpace));
										// The in reached the rendezvous first
										// Copy Areg bytes from Creg to BufAddr
										myMemory->blockCopy(Areg, Creg, BufAddr);
										// Reset channel to unused
										myMemory->setWord(Breg, NotProcess_p);
										// Request a schedule of the process at WorkSpace
										logDebugF("Requesting schedule of out's in process #%08X", WorkSpace);
										ScheduleWdesc = WorkSpace;
									}
									} else {
										logWarnF("out from bad memory area Creg=%08X Areg=%08X", Creg, Areg);
									}
								break;
						}
						// Now handle output to real links
						// TODO Link direction 'bug' - you can 'OUT' against an input link, and it'll effect an input.
						// (Determined by M.Bruestle 22jan2012)
						if (myLink != nullptr) {
							myLink->writeDataAsync(Wdesc, myMemory->getAddr(Creg), Areg);
							// myLink->writeComplete() will be called at the end of interpret(), data will be transferred
							// to physical memory Creg[0..Areg], and when done this process (that we deschedule here)
							// will be rescheduled.
							logDebugF("Requesting deschedule of out process #%08X", Wdesc);
							SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
						}
					}
					break;

					case O_lb: // load byte
						Areg = myMemory->getByte(Areg);
						InstCycles = 5;
						break;

					case O_sb: // store byte
						myMemory->setByte(Areg, (BYTE8)Breg & 0xff);
						InstCycles = 4;
						break;

					case O_outbyte: {
						// Output byte in Areg down channel Breg using Wptr+0 as a temporary.
						InstCycles = 25;
						Link *myLink = nullptr;
						switch (Breg) {
							case Link0Output:
								myLink = myLinks[0];
								break;
							case Link1Output :
								myLink = myLinks[1];
								break;
							case Link2Output :
								myLink = myLinks[2];
								break;
							case Link3Output :
								myLink = myLinks[3];
								break;
							default: { // Do output to memory channel
								WORD32 WorkSpace;
								WorkSpace = myMemory->getWord(Breg);
								if (Wdesc_WPtr(WorkSpace) == NotProcess_p) {
									// The outbyte got to the rendezvous
									// first.. Store Areg in the workspace
									// temporary variable...
									myMemory->setByte(W_TEMP(Wdesc), (BYTE8)Areg & 0xff);
									myMemory->setWord(W_POINTER(Wdesc), Wdesc_WPtr(Wdesc));
									myMemory->setWord(Breg, Wdesc);
									SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
								} else {
									// The in got to the rendezvous first
									myMemory->setByte(myMemory->getWord(W_POINTER(WorkSpace)), (BYTE8)Areg & 0xff);
									myMemory->setWord(Breg, NotProcess_p);
									// Schedule the process at WorkSpace
									logDebugF("Requesting schedule of outbyte's in process #%08X", WorkSpace);
									ScheduleWdesc = WorkSpace;
								}
							}
							break;
						}
						// Now handle output to real links
						// TODO Link direction 'bug' - you can 'OUT' against an input link, and it'll effect an input.
						// (Determined by M.Bruestle 22jan2012)
						if (myLink != nullptr) {
							// Store Areg in the workspace temporary variable...
							myMemory->setByte(W_TEMP(Wdesc), (BYTE8)Areg & 0xff);
							myLink->writeDataAsync(Wdesc, myMemory->getAddr(W_TEMP(Wdesc)), 1);
							// myLink->writeComplete() will be called at the end of interpret(), data will be transferred
							// to physical memory Wdesc[0], and when done this process (that we deschedule here)
							// will be rescheduled.
							SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
						}
					}
					break;

					case O_outword: { // output word in Areg down channnel Breg, using Wptr+0 as a temporary
						Link *myLink = nullptr;
						InstCycles = 25;
						switch (Breg) {
							case Link0Output:
								myLink = myLinks[0];
								break;
							case Link1Output :
								myLink = myLinks[1];
								break;
							case Link2Output :
								myLink = myLinks[2];
								break;
							case Link3Output :
								myLink = myLinks[3];
								break;
							default: { // Do output to memory channel */
								WORD32 WorkSpace;
								WorkSpace = myMemory->getWord(Breg);
								if (Wdesc_WPtr(WorkSpace) == NotProcess_p) {
									// The outword got to the rendezvous
									// first.. Store Areg in the workspace
									// temporary variable...
									myMemory->setWord(W_TEMP(Wdesc),Areg);
									myMemory->setWord(W_POINTER(Wdesc), Wdesc_WPtr(Wdesc));
									myMemory->setWord(Breg, Wdesc);
									SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
								} else {
									// The inword got to the rendezvous first
									myMemory->setWord(myMemory->getWord(W_POINTER(WorkSpace)), Areg);
									myMemory->setWord(Breg, NotProcess_p);
									// Schedule the process at WorkSpace
									logDebugF("Requesting schedule of outword's in process #%08X", WorkSpace);
									ScheduleWdesc = WorkSpace;
								}
							}
							break;
						}
						// Now handle output to real links
						// TODO Link direction 'bug' - you can 'OUT' against an input link, and it'll effect an input.
						// (Determined by M.Bruestle 22jan2012)
						if (myLink != nullptr) {
							// Store Areg in the workspace temporary variable...
							myMemory->setWord(W_TEMP(Wdesc),Areg);
							myLink->writeDataAsync(Wdesc, myMemory->getAddr(W_TEMP(Wdesc)), 4);
							// myLink->writeComplete() will be called at the end of interpret(), data will be transferred
							// to physical memory Wdesc[0..3], and when done this process (that we deschedule here)
							// will be rescheduled.
							SET_FLAGS(EmulatorState_ChannelDescheduleRequired);
						}
					}
					break;

					case O_gcall: { // general call
						WORD32 t = Areg;
						Areg = IPtr;
						IPtr = t;
						InstCycles = 4;
					}
					break;

					case O_gajw: { // general adjust workspace
						WORD32 t = Areg;
						if ((Areg & ByteSelectMask) != (Wdesc & ByteSelectMask)) {
							logWarn("gajw: Attempting to change priority");
						}
						Areg = Wdesc;
						Wdesc = (t & WordMask) | (Wdesc & ByteSelectMask);
						InstCycles++;
					}
					break;

					case O_ret: // return
						IPtr = myMemory->getWord(Wdesc_WPtr(Wdesc));
						Wdesc += 16;
						InstCycles = 5;
						break;

					case O_startp: // start process
						// Add process with workspace Areg and instruction pointer at
						// offset of Breg bytes from IPtr to current priority process queue
						myMemory->setWord(W_IPTR(Areg), IPtr + Breg);
						// Request a schedule of the process at Areg
						ScheduleWdesc = Wdesc_WPtr(Areg) | Wdesc_Priority(Wdesc);
						logDebugF("Requesting schedule of startp's process #%08X", ScheduleWdesc);
						InstCycles = 12;
						break;

					case O_endp: { // end process
						WORD32 Count;
						InstCycles = 13;
						Count = myMemory->getWord(Areg + 4);
						myMemory->setWord(Areg + 4, Count - 1);
						if (Count == 1) {
							// Continue as process with waiting workspace Areg'
							if ((Wdesc & ByteSelectMask) != (Areg & ByteSelectMask)) {
								logWarn("endp: Attempting to change priority");
							}
							Wdesc = Wdesc_WPtr(Areg) | Wdesc_Priority(Wdesc);
							IPtr = myMemory->getWord(Wdesc_WPtr(Wdesc));
						} else {
							// Start next waiting process
							SET_FLAGS(EmulatorState_DescheduleRequired);
						}
					}
					break;

					case O_runp: // run process.
						// Add the process with descriptor Areg to appropriate process queue
						ScheduleWdesc = Areg;
						logDebugF("Requesting schedule of runp's process #%08X", ScheduleWdesc);
						InstCycles = 10;
						break;

					case O_stopp: // stop process
						myMemory->setWord(W_IPTR(Wdesc), IPtr);
						SET_FLAGS(EmulatorState_DescheduleRequired);
						InstCycles = 11;
						break;

					case O_ldpri: // load priority
						PUSH(Wdesc_Priority(Wdesc));
						break;

					case O_ldtimer: // load timer
						InstCycles++;
						SET_FLAGS(EmulatorState_TimerInstruction);
						PUSH(Wdesc_HiPriority(Wdesc) ? HiClock : LoClock);
						break;

					case O_csub0: // check subscript from 0
						if (Breg >= Areg) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						}
						InstCycles++;
						DROP();
						break;

					case O_ccnt1: // check count from 1
						if ((Breg == 0) || (Breg > Areg)) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						}
						InstCycles = 3;
						DROP();
						break;

					case O_testerr: // test error flag false and clear
						InstCycles = 3; // this assumes worst case
						PUSH(IS_FLAG_CLEAR(EmulatorState_ErrorFlag));
						CLEAR_FLAGS(EmulatorState_ErrorFlag);
						break;

					case O_stoperr: // stop on error
						if (IS_FLAG_SET(EmulatorState_ErrorFlag)) {
							logWarn("stoperr: ErrorFlag is set. Deschedule?");
							SET_FLAGS(EmulatorState_DescheduleRequired);
							InstCycles++; // depends on error state (CWG errata)
						}
						break;

					case O_seterr: // set error flag
						SET_FLAGS(EmulatorState_ErrorFlag);
						break;

					case O_xword: { // extend to word (cwg p142 &ssec 5.8.1)
						WORD32 bitcount = 0;
						WORD32 temp = Areg;
						while (temp != 0) {
							bitcount += (temp & 1);
							temp >>= 1;
						}
						if (bitcount == 1) {
							if (Areg & Breg) {
								Areg = Breg | ~( Areg - 1);
							} else {
								Areg = Breg;
							}
						}
						InstCycles = 4;
						Breg = Creg;
					}
					break;
					case O_cword: { // check word
						// Areg must be a power of 2; ie has a single bit
						int bits = 0, t = Areg;
						for (int i=0; i<32; i++) {
							if ((t & 1) == 1) {
								bits++;
							}
							t >>= 1;
						}
						if (bits == 1 && Areg != SignBit &&
							(( (SWORD32)Breg >= (SWORD32)Areg ) ||
							( (SWORD32)Breg < (SWORD32)(- Areg ) )) ) {
							SET_FLAGS(EmulatorState_ErrorFlag);
							}
						InstCycles = 5;
						DROP();
					}
					break;

					case O_xdble: // extend to double
						InstCycles++;
						Creg = Breg;
						Breg = ((SWORD32)Areg < 0 ? -1 : 0);
						break;

					case O_csngl: // check single
						if ((((SWORD32)Areg < 0)  && ((SWORD32)Breg != -1)) ||
							(((SWORD32)Areg >= 0) && (Breg != 0))) {
							SET_FLAGS(EmulatorState_ErrorFlag);
							}
						InstCycles = 3;
						Breg = Creg;
						break;

					case O_resetch: { // reset channel
						WORD32 OldAreg = Areg;
						// TODO replace with link objects
						// if Areg points to link channel then link hardware reset. Issue
						// notification in this case?
						Areg = myMemory->getWord(Areg);
						myMemory->setWord(OldAreg, NotProcess_p);
					}
					break;

					case O_sthf: // store high priority front pointer
						SET_FLAGS(EmulatorState_QueueInstruction);
						HiHead = POP();
						break;

					case O_stlf: // store low priority front pointer
						SET_FLAGS(EmulatorState_QueueInstruction);
						LoHead = POP();
						break;

					case O_sttimer: // store timer: the clocks are always running....
						SET_FLAGS(EmulatorState_TimerInstruction);
						HiClock = POP();
						LoClock = HiClock;
						CycleCountSinceReset = 0;
						break;

					case O_sthb: // store high priority back pointer
						SET_FLAGS(EmulatorState_QueueInstruction);
						HiTail = POP();
						break;

					case O_stlb: // store low priority back pointer
						SET_FLAGS(EmulatorState_QueueInstruction);
						LoTail = POP();
						break;

					case O_saveh: // save high priority queue registers
						myMemory->setWord(Areg, HiHead);
						myMemory->setWord(Areg + 4, HiTail);
						InstCycles = 4;
						DROP();
						break;

					case O_savel: // save low priority queue registers
						myMemory->setWord(Areg, LoHead);
						myMemory->setWord(Areg + 4, LoTail);
						InstCycles = 4;
						DROP();
						break;

					case O_clrhalterr: // Clear Halt On Error Flag
						CLEAR_FLAGS(EmulatorState_HaltOnError);
						break;

					case O_sethalterr: // Set Halt On Error Flag
						SET_FLAGS(EmulatorState_HaltOnError);
						break;

					case O_testhalterr: // Test Halt On Error Flag
						PUSH(IS_FLAG_SET(EmulatorState_HaltOnError));
						InstCycles++;
						break;

					case O_dup: // duplicate top of stack
						Creg = Breg;
						Breg = Areg;
						break;

					case O_tin: { // timer input
						SWORD32 sCurrPriClock = (SWORD32) (Wdesc_HiPriority(Wdesc) ?  HiClock : LoClock);
						SWORD32 sAreg = (SWORD32) Areg;
						if (sAreg > sCurrPriClock) {
							// process is waiting for some time in the future, so
							// sleep. Store the time that the process is waiting for
							myMemory->setWord(W_TIME(Wdesc), Areg);
						} else {
							// process is waiting for some time in the past - continue
							;
						}
					}
					break;

					case O_alt: // alt start
						// Store flag to show enabling is occurring
						myMemory->setWord(W_ALTSTATE(Wdesc), Enabling_p);
						// CWG, page 87: "If any guard is immediately ready - i.e. is a
						// SKIP guard or a channel guard on a ready channel - then this
						// location [W_ALTSTATE] is set to Ready_p to indicate that a guard
						// is ready."
						// TODO how? check encs/enbs
						InstCycles++;
						break;

					case O_talt: // timer alt start
						// Store flag to show enabling is occurring and alt time not yet set
						myMemory->setWord(W_ALTSTATE(Wdesc), Enabling_p);
						myMemory->setWord(W_TLINK(Wdesc), TimeNotSet_p);
						InstCycles = 4;
						break;

					case O_enbc: { // enable channel
						WORD32 ChanAddr;
						// If conditional in Areg == BOOL_TRUE, enable channel Breg
						if (Areg) {
							InstCycles = 7;
							ChanAddr = myMemory->getWord(Breg);
							// No process waiting on channel Breg?
							if (ChanAddr == NotProcess_p) {
								// Initiate communication on channel Breg
								myMemory->setWord(Breg, Wdesc);
							}
							// The current process is waiting on channel Breg?
							else if (ChanAddr == Wdesc) {
								// Already waiting on this channel so ignore
								; // Do nothing
							}
							// Another process is waiting on channel Breg?
							else {
								// Set flag to show guard is ready
								myMemory->setWord(W_ALTSTATE(Wdesc), Ready_p);
							}
						}
						Breg = Creg;
					}
					break;

					case O_enbs: // enable skip
						if (Areg) {
							// Set flag to show guard is ready
							myMemory->setWord(W_ALTSTATE(Wdesc), Ready_p);
						}
						InstCycles = 3;
						break;

					case O_enbt: { // enable timer
						WORD32 AltTimeSet;
						SWORD32 sCurrPriClock;
						SWORD32 sAltTime;
						if (Areg) {
							AltTimeSet = myMemory->getWord(W_TLINK(Wdesc));
							// Time is in Breg
							// Alt time not seen yet?
							if (AltTimeSet == TimeNotSet_p) {
								// Set 'time set' flag, and set alt time to time of
								// guard
								myMemory->setWord(W_TLINK(Wdesc), Enabling_p);
								myMemory->setWord(W_TIME(Wdesc), Breg);
							} else {
								// Alt time set?
								if (AltTimeSet == Enabling_p) {
									sCurrPriClock = (SWORD32) (Wdesc_HiPriority(Wdesc) ?
											HiClock : LoClock);
									sAltTime = (SWORD32) myMemory->getWord(W_TIME(Wdesc));
									// Alt time earlier than this guard?
									if (sAltTime < sCurrPriClock) {
										// Ignore this guard
										;
									} else {
										// Alt time later than this guard
										// Set alt time to time of this guard
										myMemory->setWord(W_TIME(Wdesc), Breg);
									}
								}
							}
						}
						Breg = Creg;
						InstCycles = 8;
					}
					break;

					case O_altwt: // alt wait
						// Set flag to show no branch has been selected yet and wait until one of the guards
						// has been selected.
						myMemory->setWord(W_TEMP(Wdesc), NoneSelected_o);
						// Are none of the guards ready?
						if (myMemory->getWord(W_ALTSTATE(Wdesc)) != Ready_p) {
							myMemory->setWord(W_ALTSTATE(Wdesc), Waiting_p);
							SET_FLAGS(EmulatorState_DescheduleRequired);
						}
						break;

					case O_taltwt: { // timer alt wait
						SWORD32 sCurrPriClock;
						SWORD32 sAltTime;
						// Set flag to show no branch has been selected yet, put alt time into the timer queue
						// and wait until one of the guards is ready.
						myMemory->setWord(W_TEMP(Wdesc), Enabling_p);
						// Are none of the guards ready?
						if ( (myMemory->getWord(W_ALTSTATE(Wdesc)) != Ready_p) &&
							(myMemory->getWord(W_TLINK(Wdesc)) != Enabling_p) ) {
							// What time is it?
							sCurrPriClock = (SWORD32) (Wdesc_HiPriority(Wdesc) ? HiClock : LoClock);
							sAltTime = (SWORD32) myMemory->getWord(W_TIME(Wdesc));
							// Is the time in the past?
							if (sAltTime < sCurrPriClock) {
								// TODO unfinished code
								logFatal("taltwt is unfinished");
								exit(-1);
							} else {
								// TODO unfinished code
								logFatal("taltwt is unfinished");
								exit(-1);
							}
							}
					}
					break;

					case O_altend: // alt end
						// Set IPtr to first instruction of branch selected
						IPtr += myMemory->getWord(W_TEMP(Wdesc));
						break;

					case O_diss: // disable skip guard
						// Offset in Areg, Flag in Breg
						if (Breg && (myMemory->getWord(W_TEMP(Wdesc)) == Ready_p)) {
							// select this branch
							myMemory->setWord(W_TEMP(Wdesc), Areg);
							Areg = BOOL_TRUE;
						}
						else {
							Areg = BOOL_FALSE;
						}
						Breg = Creg;
						InstCycles = 4;
						break;

					case O_disc: // disable channel guard
						// Offset in Areg, Flag in Breg, Channel in Creg
						// Channel Creg ready and no branch selected?
						if (Breg && (myMemory->getWord(Creg) != NotProcess_p) &&
							(myMemory->getWord(W_TEMP(Wdesc)) == Ready_p)) {
							// select this branch
							myMemory->setWord(W_TEMP(Wdesc), Areg);
							Areg = BOOL_TRUE;
							} else {
								// Channel Creg not ready or a branch already selected
								Areg = BOOL_FALSE;
							}
						InstCycles = 8;
						break;

					case O_dist: { // disable timer guard
						SWORD32 sCurrPriClock = (SWORD32) (Wdesc_HiPriority(Wdesc) ? HiClock : LoClock);
						SWORD32 sAltTime = (SWORD32) myMemory->getWord(W_TIME(Wdesc));
						// Offset in Areg, Flag in Breg, Time in Creg
						// Time later than guards time and no branch selected
						if (Breg && (sAltTime < sCurrPriClock) &&
							(myMemory->getWord(W_TEMP(Wdesc)) == Ready_p)) {
							// Select this branch
							myMemory->setWord(W_TEMP(Wdesc), Areg);
							Areg = BOOL_TRUE;
							} else {
								// Time earlier than guards time or a branch already selected
								Areg = BOOL_TRUE;
							}
						SET_FLAGS(EmulatorState_Interrupt);
					}
					break;

					case O_fpchkerr: // check floating error
						InstCycles++;
						if (IS_FLAG_SET(EmulatorState_FErrorFlag)) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						} else {
							CLEAR_FLAGS(EmulatorState_ErrorFlag);
						}
						// RoundMode := ToNearest
						break;

					case O_fptesterr: // test floating error false and clear
						// TODO? use the TN61 interpretation, returning true, as the FPU is
						// not really present in the emulator at the moment?
						PUSH(IS_FLAG_CLEAR(EmulatorState_FErrorFlag));
						InstCycles++;
						// RoundMode := ToNearest
						break;

					case O_ladd: { // long add with carry (LS bit of Creg)
						// logInfoF("ladd: Areg %08X Breg %08X Carry %08X", Areg, Breg, Creg & 0x00000001);

						WORD32 AregSign = Areg & SignBit;
						WORD32 BregSign = Breg & SignBit;
						Areg = Breg + Areg + (Creg & 0x00000001);
						WORD32 resultSign = Areg & SignBit;
						if ((BregSign == AregSign) && (BregSign != resultSign)) {
							// logInfo("ladd: carry overflow");
							SET_FLAGS(EmulatorState_ErrorFlag);
						}

						// logInfoF("ladd: result %08X\n", Areg);
						InstCycles++;
					}
					break;

					case O_lsub: { // long subtract with carry (LS bit of Creg)
						WORD32 AregSign = Areg & SignBit;
						WORD32 BregSign = Breg & SignBit;
						Areg = Breg - Areg - (Creg & 0x00000001);
						WORD32 resultSign = Areg & SignBit;
						if ((BregSign != AregSign) && (AregSign == resultSign)) {
							SET_FLAGS(EmulatorState_ErrorFlag);
						}
						InstCycles++;
					}
					break;

					case O_lsum: { // long sum with carry placed in Breg
						WORD32 result = Breg + Areg;
						WORD32 newCarry = result < Breg;
						Areg = result;
						result += (Creg & 0x00000001);
						if (result < Areg)
							newCarry = 1;
						Areg = result;
						Breg = newCarry;
						InstCycles = 3;
					}
					break;

					case O_ldiff: { // long difference with borrow placed in Breg
						WORD32 carry = Creg & 0x00000001;
						WORD32 result = Breg - Areg;
						WORD32 newCarry = result > Breg;
						Areg = result;
						result = Areg - carry;
						if (result > Areg) {
							newCarry = 1;
						}
						Areg = result;
						Breg = newCarry;
						InstCycles = 3;
					}
					break;

					case O_lmul: { // long multiply
						WORD64 MulReg = (((WORD64)Breg) * Areg) + Creg;
						InstCycles = BitsPerWord + 1;
						Breg = (WORD32) ((MulReg >> BitsPerWord) & 0xffffffff);
						Areg = (WORD32) (MulReg & 0xffffffff);
						Creg = Breg;
					}
					break;

					case O_ldiv: // long divide
						// logInfoF("ldiv: Areg %08X Breg %08X Creg %08X", Areg, Breg, Creg);
						InstCycles = BitsPerWord + 3;
						if (Areg == 0 || Creg >= Areg) {
							// logInfo("ldiv: error\n");
							DROP();
							SET_FLAGS(EmulatorState_ErrorFlag);
						} else {
							if (Creg == 0) {
								// logInfo("ldiv: quick version");
								WORD32 div = Breg / Areg;
								WORD32 rem = Breg % Areg;
								Breg = rem;
								Areg = div;
							} else {
								WORD64 CregBreg = MakeWORD64(Creg, Breg);
								// std::cout << "ldiv: WORD64 version CregBreg " << std::hex << std::setw(16) << std::setfill('0') << CregBreg << std::endl;
								Breg = (WORD32) (CregBreg % Areg);
								Areg = (WORD32) (CregBreg / Areg);
							}
							// logInfoF("ldiv result: Areg %08X Breg %08X\n", Areg, Breg);
							Creg = Breg;
						}
						break;

					case O_lshl: // long shift left
						InstCycles = Areg + 3;
						if (Areg >= (BitsPerWord << 1)) {
							logDebug("lshl: Areg >= 64");
							InstCycles = 3;
							Areg = Breg = 0;
						} else {
							// Assertion: 0 <= Areg <= 2*BitsPerWord
							WORD64 ShiftReg = MakeWORD64(Creg, Breg) << Areg;
							Areg = (WORD32) (ShiftReg & 0xffffffff);
							Breg = (WORD32) ((ShiftReg >> BitsPerWord) & 0xffffffff);
						}
						Creg = Breg;
						break;

					case O_lshr: // long shift right
						InstCycles = Areg + 3;
						if (Areg >= (BitsPerWord << 1)) {
							logDebug("lshr: Areg >= 64");
							InstCycles = 3;
							Areg = Breg = 0;
						} else {
							// Assertion: 0 <= Areg <= 2*BitsPerWord
							WORD64 ShiftReg = MakeWORD64(Creg, Breg) >> Areg;
							Areg = (WORD32) (ShiftReg & 0xffffffff);
							Breg = (WORD32) ((ShiftReg >> BitsPerWord) & 0xffffffff);
						}
						Creg = Breg;
						break;

					case O_bitcnt: { // bit count
						WORD32 count, i, highestbitset;
						for (i = count = highestbitset = 0; i < BitsPerWord; i++, Areg >>= 1) {
							count += (Areg & 1);
							if (Areg & 1) {
								highestbitset = i;
							}
						}
						Areg = Breg + count;
						Breg = Creg;
						InstCycles = highestbitset + 2;
					}
					break;

					case O_bitrevword: { // reverse bits in word
						WORD32 temp = 0;
						for (int i=0; i<32; i++) {
							temp <<= 1;
							temp |= (Areg & 1);
							Areg >>= 1;
						}
						Areg = temp;
						InstCycles = BitsPerWord + 4;
					}
					break;

					case O_bitrevnbits: { // Areg = Breg with bottom Areg bits reversed
						// logInfoF("bitrevnbits: Areg (num bits): %08X Breg (number): %08X", Areg, Breg);
						WORD32 temp = 0;
						if (Areg > BitsPerWord) {
							logWarnF("bitrevnbits: UNDEFINED BEHAVIOUR Areg: %08X", Areg);
							// With thanks to Mike Bruestle's analysis & TVS
							if (Areg >= 2 * BitsPerWord) {
								Areg = 0;
							} else {
								// Reverse...
								for (int i=0; i<32; i++) {
									temp <<= 1;
									temp |= (Breg & 1);
									Breg >>= 1;
								}
								Areg = temp << (Areg - BitsPerWord);
							}
						} else {
							if (Areg != 0)  {
								// logInfo("bitrevnbits: 1 <= Areg <= 32 bits");
								// Reverse...
								// All more significant bits are zeroed. CWG p. 68. Sec 8.2
								for (int i=0; i<Areg; i++) {
									temp <<= 1;
									temp |= (Breg & 1);
									Breg >>= 1;
								}
								Areg = temp;
							}
						}
						// logInfoF("bitrevnbits: Final Areg %08X\n", Areg);
						Breg = Creg;
						InstCycles = Areg + 4;
					}
					break;

					case O_wsubdb: // form double word subscript
						Areg += (Breg << 3);
						Breg = Creg;
						InstCycles = 3;
						break;

						// T414 only instructions
					case O_cflerr: // check single length fp infinity or NaN
						if ((Areg & 0x7FFFFFFF) == Positive_Inf ||
							(((Areg & 0x7F800000) == Positive_Inf) &&
							 ((Areg & 0x7FFFFFFF) != Positive_Inf))) {
							SET_FLAGS(EmulatorState_ErrorFlag);
							 }
						break;

					case O_unpacksn: //
					case O_roundsn: //
					case O_postnormsn: //
					case O_ldinf: //
						logWarnF("Unimplemented T414 opr instruction Oreg=%08X", Oreg);
						SET_FLAGS(EmulatorState_BadInstruction);
						break;

						// T800 only instructions
					case O_move2dinit: //  initialise data for 2-dimensional block move
						// Areg contains the width of the
						// block, Breg the dest addr and Creg
						// the src addr
					case O_move2dall: //
					case O_move2dnonzero: //
					case O_move2dzero: //
					case O_crcword: //
					case O_crcbyte: //
						logWarnF("Unimplemented T800 opr instruction Oreg=%08X", Oreg);
						SET_FLAGS(EmulatorState_BadInstruction);
						break;

					case O_fmul: //
						logWarnF("Unimplemented T414/T800 opr instruction Oreg=%08X", Oreg);
						SET_FLAGS(EmulatorState_BadInstruction);
						break;


						// The unimplemented instructions...
					case O_norm: //
					case O_testpranal: //

					case O_fpdup: //
					case O_fprev: //
					case O_fpldnlsn: //
					case O_fpldnldb: //
					case O_fpldnlsni: //
					case O_fpldnldbi: //
					case O_fpstnlsn: //
					case O_fpstnldb: //
					case O_fpadd: //
					case O_fpsub: //
					case O_fpmul: //
					case O_fpdiv: //
					case O_fpremfirst: //
					case O_fpremstep: //
					case O_fpldzerosn: //
					case O_fpldzerodb: //
					case O_fpldnladdsn: //
					case O_fpldnladddb: //
					case O_fpldnlmulsn: //
					case O_fpldnlmuldb: //
					case O_fpgt: //
					case O_fpeq: //
					case O_fpordered: //
					case O_fpnan: //
					case O_fpnotfinite: //
					case O_fpint: //
					case O_fpstnli32: //
					case O_fprtoi32: //
					case O_fpi32tor32: //
					case O_fpi32tor64: //
					case O_fpb32tor64: //
						logWarnF("Unimplemented opr instruction Oreg=%08X", Oreg);
						SET_FLAGS(EmulatorState_BadInstruction);
						break;

					case O_fpentry: // floating point - entry mechanism
						switch (Areg) {
							case FP_fpuseterr: // set floating error
								SET_FLAGS(EmulatorState_FErrorFlag);
								// RoundMode := ToNearest
								break;

							case FP_fpuclrerr: // clear floating error
								CLEAR_FLAGS(EmulatorState_FErrorFlag);
								// RoundMode := ToNearest
								break;

								// The unimplemented floating-point instructions
							case FP_fpusqrtfirst: //
							case FP_fpusqrtstep: //
							case FP_fpusqrtlast: //
							case FP_fpurp: //
							case FP_fpurm: //
							case FP_fpurz: //
							case FP_fpur32tor64: //
							case FP_fpur64tor32: //
							case FP_fpuexpdec32: //
							case FP_fpuexpinc32: //
							case FP_fpuabs: //
							case FP_fpunoround: //
							case FP_fpchki32: //
							case FP_fpuchki64: //
							case FP_fpudivby2: //
							case FP_fpumulby2: //
							case FP_fpurn: //
								logWarnF("Unimplemented FP instruction Areg=%08X", Areg);
								SET_FLAGS(EmulatorState_BadInstruction);
								break;

							default: // unknown FP instruction
								logWarnF("Unknown FP instruction Areg=%08X", Areg);
								SET_FLAGS(EmulatorState_BadInstruction);
								break;

						} // End of O_fpentry switch
						break;

						// Instructions described in "Transputer Instruction Set - Appendix" by Guy Harriman.
						// Present on all Transputers.
					case O_start:
						if (IS_FLAG_SET(EmulatorState_TVS)) {
							logInfo("start executed in TVS program");
							SET_FLAGS(EmulatorState_Terminate);
						} else {
							start();
						}
						break;

					case O_testlds:
						// TODO this must change to only affect the CPU flags, not the emulator flags
						PUSH(GET_FLAGS());
						break;
					case O_teststs:
						// TODO this must change to only affect the CPU flags, not the emulator flags
						SET_ONLY_FLAGS(POP());
						break;
					case O_testhardchan:
						// Parachute software link abstraction does not
						// have visibility of this.. hardware
						// version probably will though.
					case O_testldd:
						// Parachute does not store the Dreg and
						// Ereg as 'proper' CPU registers (yet).
					case O_teststd:
					case O_testlde:
					case O_testste:
						logWarnF("Unimplemented appendix opr instruction Oreg=%08X", Oreg);
						break;

						// T805 instructions
					case O_break: // Break (swap process context)
						logInfo("*** Breakpoint (break) ***");
						InstCycles = swapContextForBreakpointInstruction() ? 9 : 11;
						break;

					case O_clrj0break: // Clear J0 break flag
						CLEAR_FLAGS(EmulatorState_J0Break);
						break;

					case O_setj0break: // Set J0 break flag
						SET_FLAGS(EmulatorState_J0Break);
						break;

					case O_testj0break: // Test J0 break flag
						PUSH(IS_FLAG_SET(EmulatorState_J0Break));
						InstCycles++;
						break;

					case O_timerdisableh:
					case O_timerdisablel:
					case O_timerenableh:
					case O_timerenablel:
						break;

					case O_ldmemstartval: // Load value of MemStart address
						PUSH(MemStart);
						break;

					case O_pop: // Pop processor stack
						Creg = POP();
						break;

					case O_lddevid: // Load device identity
						PUSH(19); // T805 uses values 10-19. I'm a late series T805.
						break;

						// Nonstandard emulator functions
					case X_togglemonitor:
						if (IS_FLAG_SET(DebugFlags_Monitor)) {
							logInfo("Exitting monitor");
							CLEAR_FLAGS(DebugFlags_Monitor);
						} else {
							logInfo("Entering monitor");
							SET_FLAGS(DebugFlags_Monitor);
						}
						break;
					case X_toggledisasm:
						if (IS_FLAG_SET(Debug_OprCodes)) {
							logInfo("Stopping disassembly");
							CLEAR_FLAGS(Debug_OprCodes);
							CLEAR_FLAGS(MemAccessDebug_ReadWriteData);
							CLEAR_FLAGS(DebugFlags_LinkComms);
						} else {
							logInfo("Starting disassembly");
							SET_FLAGS(Debug_OprCodes);
							SET_FLAGS(MemAccessDebug_ReadWriteData);
							SET_FLAGS(DebugFlags_LinkComms);
						}
						break;
					case X_terminate:
						logDebug("Terminating emulator upon terminate instruction");
						SET_FLAGS(EmulatorState_Terminate);
						break;

					case X_marker:
						logInfo("*** MARKER ***");
						// otherwise does nothing
						break;

					case X_emuquery: {
						WORD32 response = NotProcess_p;
						switch (Areg) {
							case EQ_memtop:
								response = myMemory->getMemEnd();
								break;
							default: // unknown EQ instruction
								logWarnF("Unknown EQ instruction Areg=%08X", Areg);
								SET_FLAGS(EmulatorState_BadInstruction);
								break;
						}
						PUSH(response);
					}
					break;

					default: // unknown opr instruction
						logWarnF("Unknown opr instruction Oreg=%08X", Oreg);
						SET_FLAGS(EmulatorState_BadInstruction);
						break;

				} // End of D_opr Oreg switch
				break;

		} // End of instruction switch

		// Reset Oreg if that last one wasn't a prefix
		// TODO: add another flag that is cleared before interpretation and set
		// on pfix / nfix - this may be quicker than checking the Instruction
		// twice here.
		if ((Instruction != D_pfix) && (Instruction != D_nfix)) {
			Oreg = 0;
		}

		// TODO
		// Detect bad instructions
		if (IS_FLAG_SET(EmulatorState_BadInstruction)) {
#ifdef DESKTOP
			// TODO is this IPtr the wrong one? It's the next instruction, surely?
			logFatalF("Bad instruction: #%08X Oreg:#%08X IPtr:%08X %s", Instruction, OldOreg, IPtr,
					(Instruction == D_opr) ?
					disassembleIndirectOperation(OldOreg, Areg) :
					disassembleDirectOperation(Instruction, OldOreg)
				 );
			DumpRegs(LOGLEVEL_FATAL);
#endif
			SET_FLAGS(EmulatorState_Terminate);
		}
	}

	// New scheduler design:
	// Distinguish between DescheduleRequired and ChannelDescheduleRequired. The latter is set when a channel or link
	// I/O causes a process to need descheduling. The former is for all other cases. Recall that a process is either the
	// active process, or is on a hi/low ready process list or is held with a channel/link during I/O (and will be
	// presented back to the CPU when the I/O is complete).
	// We need the distinction between DescheduleRequired and ChannelDescheduleRequired due to the distinction between
	// where the descheduled process goes: either on a ready process list, or (already) held with a channel/link.
	// In both cases, the IPtr needs storing in the Workspace, for restoration in the 'start new process' section; the
	// link in the workspace needs setting to NotProcess_p, and the CPU is set to 'idle'. (This may change later in
	// interpret() if we find there's a process to run).
	if (IS_FLAG_SET(EmulatorState_DescheduleRequired | EmulatorState_ChannelDescheduleRequired)) {
		logDebug("Descheduling...");
		SET_FLAGS(EmulatorState_QueueInstruction);
		myMemory->setWord(W_IPTR(Wdesc), IPtr);
		// There's no process after this one now:
		myMemory->setWord(W_LINK(Wdesc), NotProcess_p);
		if (IS_FLAG_SET(EmulatorState_DescheduleRequired)) {
			logDebug("Descheduling (adding process to list)");
			// Add process to the end of the relevant list, or form that list with it, if it is empty.
			WORD32 *headPtr = /* TODO Wdesc_HiPriority(Wdesc) ? &HiHead :*/ &LoHead;
			WORD32 *tailPtr = /* TODO Wdesc_HiPriority(Wdesc) ? &HiTail :*/ &LoTail;
			// For now, the list is empty. TODO TDD the 'not empty' case.
			*headPtr = Wdesc;
			*tailPtr = Wdesc;
			// Should handle high/low priority, and list empty/populated - final version should be:
			// WORD32 *headPtr = Wdesc_HiPriority(Wdesc) ? &HiHead : &LoHead;
			// WORD32 *tailPtr = Wdesc_HiPriority(Wdesc) ? &HiTail : &LoTail;
			// There's no process after this one:
			// myMemory->setWord(W_LINK(Wdesc), NotProcess_p);
			// if (*headPtr == NotProcess_p) {
			//   // List empty, populate it.
			//   *headPtr = Wdesc;
			// } else {
			//   // Add to end of existing list.
			//   myMemory->setWord(W_LINK(*tailPtr), Wdesc);
			// }
			// *tailPtr = Wdesc;
			// TODO a test involving a high priority, regular descheduling
		} else {
			logDebug("Descheduling (link or channel)");
			// This was a ChannelDescheduleRequired, and the process is already held with the channel or link,
			// so nothing to do here.
		}

		// End-of-interrupt detection & restoration of the interrupted process.
		bool interrupt_end = false;
		// TODO set this ^^^ to in-interrupt-flag set & process being descheduled was high priority & the high priority list is empty.
		if (interrupt_end) {
			// (ie this process is now waiting on link I/O - it can't have been descheduled by j or lend, but maybe other
			// process control instructions), then all high priority processes have finished being handled under interrupt,
			// so clear the in-interrupt flag, and restore the Wdesc/registers from the interrupt area, and clear that area
			// down. We are now running the restored low priority process.
			// TODO
		} else {
			// We don't have end-of-interrupt, so set idle.
			Wdesc = IdleProcess_p;
			logDebug("Descheduled, not end-of-interrupt, so idle");
		}

		// And we're done with descheduling and rescheduling. The flags are cleared at the top of interpret() so that
		// they can be sensed in tests.

		// TODO need to TDD these...
		LoClockLastQuantumExpiry = LoClock;
		CLEAR_FLAGS(EmulatorState_DeschedulePending); // TODO need to TDD this
	}

	// Processes becoming available to schedule.
	// We may now be idle. We may have processes becoming ready to run which will be determined by checking
	// schedulables. Some instructions create new processes or schedule others so they set ScheduleWdesc. Also links may
	// complete their I/O. In all these cases they get put on the relevant ready process list.
	// CWG 10.4.3 Rescheduling after communication [my notes on adaptation to this emulator]
	// "When a communication completes - either from an internal channel [ScheduleWdesc] or an external channel [the
	// link reporting read/writeComplete()], the waiting process is placed on the end of the relevant scheduling list"
	//
	static WORD32 schedulables[9];
	// 0 - instruction schedule
	// 1 - link 0 read
	// 2 - link 0 write
	// 3 - link 1 read
	// 4 - link 1 write
	// 5 - link 2 read
	// 6 - link 2 write
	// 7 - link 3 read
	// 8 - link 3 write
	// TODO I thought there was a difference between ScheduleWdesc being set, and a link I/O becoming complete, that
	// needed some distinction... other than the diagnostic that's reported. What was it?
	schedulables[0] = ScheduleWdesc;
	for (int i = 0; i < 4; i++) {
		schedulables[(i * 2) + 1] = myLinks[i]->readComplete();
		schedulables[(i * 2) + 2] = myLinks[i]->writeComplete();
	}
	for (int i = 0; i < 9; i++) {
		WORD32 schedulable = schedulables[i];
		if (schedulable != NotProcess_p) {
			SET_FLAGS(EmulatorState_QueueInstruction);
			// TODO handle timer queue removal
			// TODO if any of the links provide a high priority process, that causes an interrupt.
			if (Wdesc_HiPriority(schedulable)) {
				// TODO TDD THIS!
				if (i == 0) {
					logDebugF("Schedule required of HI process #%08X due to previous instruction", schedulable);
				} else {
					int linkno = (i-1) >> 1;
					logDebugF("Schedule required of HI process #%08X: Link %d %s", schedulable, linkno, i & 0x01 ? "RD" : "WR");
				}
				// // High priority, so schedulable = WPtr (high priority clears the priority bit)
				// // TODO find this in the Transputer Handbook
				// myMemory->setWord(W_LINK(schedulable), NotProcess_p);
				// if (HiHead == NotProcess_p) {
				// 	HiHead = schedulable;
				// } else {
				// 	myMemory->setWord(W_LINK(HiTail), schedulable);
				// }
				// HiTail = schedulable;
			} else {
				if (i == 0) {
					logDebugF("Schedule required of LO process #%08X due to previous instruction", schedulable);
				} else {
					int linkno = (i-1) >> 1;
					logDebugF("Schedule required of LO process #%08X: Link %d %s", schedulable, linkno, i & 0x01 ? "RD" : "WR");
				}
				// Low priority so schedulable is not a pure WPtr as it has the low priority bit set.
				logDebug("Setting the W_LINK of the process to NotProcess_p - it'll go at the end of the list");
				myMemory->setWord(W_LINK(schedulable), NotProcess_p);
				if (LoHead == NotProcess_p) {
					logDebug("Empty LO list; Setting LoHead to the process");
					LoHead = schedulable;
				} else {
					// TODO TDD THIS!
					// logDebug("Not empty LO list, adding process to W_LINK of last in list");
					// myMemory->setWord(W_LINK(LoTail), schedulable);
				}
				logDebug("Setting LoTail to the process");
				LoTail = schedulable;
			}
		}
	}

	// Interrupt detection.
	// We don't handle interrupts from the ScheduleWdesc (CHECK THIS WITH CWG)
	// If we are currently running a lo priority process (not IdleProcess_p), and any of these completed link-schedulables
	// and the process whose I/O has completed is high priority, set the in-interrupt bit, store the current Wdesc &
	// registers in the interrupt area, then set idle. A high priority process will be chosen next. Multiple
	// high priority processes could have completed I/O, so they would all be on the high priority process list, so are
	// all to be run until the high priority list is empty (either all high priority processes ended, or all are on
	// timers or link I/O - recall high priority processes don't timeslice on j/lend).
	// TODO TDD


	// Now find the best process to run, if we are idle:
	// If the hi priority list is not empty, take the first process off it (emptying the list if necessary), and start
	// running that.
	//
	// Else if the lo priority list is not empty, take the first process off it (emptying the list if necessary) and
	// start running that.
	//
	// Else we're genuinely idle - presumably only a single process that's awaiting link I/O.
	//
	// CWG 10.1.1 Scheduling and the process queues
	// "When the transputer requires a new process is required to run - because the previous process has either stopped
	// (terminated unsuccessfully), ended (terminated successfully) or is waiting for communication - then the process
	// at the front of the relevant priority process queue is restarted."
	if (Wdesc == IdleProcess_p) {
		WORD32 *headPtr = nullptr;
		WORD32 *tailPtr = nullptr;
		if (HiHead != NotProcess_p) {
			logDebugF("Choosing first process 0x%08X from high priority queue", HiHead);
			headPtr = &HiHead;
			tailPtr = &HiTail;
			// TODO TDD use the high queue
			// TODO TDD multiple processes on queue, take the first
		} else if (LoHead != NotProcess_p) {
			logDebugF("Choosing first process 0x%08X from low priority queue", LoHead);
			headPtr = &LoHead;
			tailPtr = &LoTail;
			// TODO TDD multiple processes on queue, take the first
		} else {
			logDebug("Both queues are empty; staying idle");
			// idle, no queue to consult
		}
		if (headPtr != nullptr) {
			SET_FLAGS(EmulatorState_QueueInstruction);
			// for now only a single process, the only item on the queue
			Wdesc = *headPtr;
			logDebugF("Active process is now 0x%08X", Wdesc);
			*headPtr = *tailPtr = NotProcess_p;
			// TODO TDD restore the IPtr!!
		}
	}






	/*
	 Old deschedule / schedule code... remove when the new code's finished

	// The instruction may have been one which can cause a deschedule while
	// waiting for another process (in, out, outword, outbyte) or it may be
	// a process control instruction which could require a deschedule. Or
	// it could be a j or lend in a low-priority task, whose quantum of
	// execution has expired. (In this latter case, DeschedulePending would
	// have been set).  In all these cases, the DescheduleRequired flag
	// will be set. Here's where we actually do that deschedule, rather
	// than duplicate this code for every deschedulable instruction...
	if (IS_FLAG_SET(EmulatorState_DescheduleRequired)) {
		if (Wdesc == IdleProcess_p) {
			logDebug("Deschedule of idle process ignored");
		} else {
			logDebugF("Deschedule of %s process #%08X requested", (Wdesc_HiPriority(Wdesc) ? "HI" : "LO"), Wdesc);
			// Store the IPtr in the workspace
			// TODO Is this needed for link I/O? That stores Wdesc at memory[Breg]?
			myMemory->setWord(W_IPTR(Wdesc), IPtr);
			// TODO Is there any difference between j, lend descheduling, and link I/O descheduling, as there the Wdesc is
			// stored in the link registers.
			// out does deschedule()
			// j does D_check()
			// lend does D_check()
			// D_check only deschedules low priority processes, if deschedule pending (ie timeslice expired). if true, it
			// moves the process to the end of the queue, then requests the next new process via the gotosnp flag.
			// deschedule() doesn't do anything if idle. If not idle, stores IPtr at Wptr[-1], and requests the next new
			// process via the gotosnp flag.
			//
			// TODO NEXT how do we go idle?
			// do we need a gotosnp flag?
			WORD32 newWdesc = IdleProcess_p;
			// Choose high priority first...
			if (HiHead != NotProcess_p) {
				// use the high queue
			} else if (IS_FLAG_SET(EmulatorState_Interrupt)) {
				// it's an interrupt, process it
			} else if (LoHead != NotProcess_p) {
				// use the low queue
			} else {
				// idle, no queue to consult
			}

			// if we have finished interrupt, and have an interrupted low priority process, restore it.

			// get the end of the chosen queue

			// if the gotosnp flag is set, then it finds the next process: hi, lo, interrupt, or idle.
			// if idle, it sets Wdesc to IdleProcess_p.
			//
			// Add the process to the relevant scheduling list
			if (Wdesc_HiPriority(Wdesc)) {
				// High priority => Wdesc == WPtr
				Wdesc = HiHead;
				IPtr = myMemory->getWord(W_IPTR(Wdesc));
				HiHead = myMemory->getWord(W_LINK(Wdesc));
				logDebugF("Changed to HI process #%08X; IPtr is #%08X; HiHead is #%08X", Wdesc, IPtr, HiHead);
			} else {
				// Low priority => Wdesc != Wptr
				Wdesc = LoHead;
				IPtr = myMemory->getWord(W_IPTR(Wdesc));
				LoHead = myMemory->getWord(W_LINK(Wdesc));
				logDebugF("Changed to LO process #%08X; IPtr is #%08X; LoHead is #%08X", Wdesc, IPtr, LoHead);
			}
			logDebugF("New IPtr is #%08X", IPtr);
		}
	}
	*/

	// The instruction took InstCycles + MemCycles machine cycles 
	// to complete. During that time, the high / low priority clocks 
	// will have advanced, and if we're running a low priority process, 
	// its 2048 HiClock quantum may have expired, and therefore it is
	// a candidate for descheduling the next time a j or lend
	// instruction is encountered. (i.e. DeschedulePending is set)
	MemCycles = myMemory->getCurrentCyclesAndReset();

	// So, let time pass for the clocks and quantum expiry timer...  Using
	// the number of clock cycles since the startup, or the last sttimer
	// instruction... 
	CycleCount += InstCycles + MemCycles;
	CycleCountSinceReset += InstCycles + MemCycles;
	HiClock = CycleCountSinceReset / 20;
	LoClock = HiClock / 64;

	// Check quantum expiry. If we're running a low priority 
	// process, check to see if it has had its quantum, and 
	// if so, set the DeschedulePending flag.
	// TODO should these quantum expiry clocks get reset when a low priority process is scheduled in, above?
	if (! Wdesc_HiPriority(Wdesc)) {
		if (LoClock >= (LoClockLastQuantumExpiry + MaxQuantum)) {
			SET_FLAGS((EmulatorState_DeschedulePending|EmulatorState_TimerInstruction));
			logDebug("Quantum expired; requesting deschedule");
			LoClockLastQuantumExpiry = LoClock;
		}
	}

#ifdef DESKTOP
	// Now dump out registers if we're not dealing with a prefix,
	// and the debug level is high enough. InstructionStartIPtr
	// means that if nfix and pfix instructions are being debugged, the
	// correct value for IPtr gets output... 
	if (Instruction != D_pfix && Instruction != D_nfix) {
		InstructionStartIPtr = IPtr;
		const WORD32 flags = GET_FLAGS();
		if ((flags & DebugFlags_DebugLevel) >= Debug_DisRegs) {
			DumpRegs(LOGLEVEL_DEBUG);
			if (flags & EmulatorState_QueueInstruction)
				DumpQueueRegs(LOGLEVEL_DEBUG);
			if (flags & EmulatorState_TimerInstruction)
				DumpClockRegs(LOGLEVEL_DEBUG, InstCycles + MemCycles);
			if (flags & DebugFlags_eForth)
				DumpeForthDiagnostics(LOGLEVEL_DEBUG);
		}
		if (flags & (DebugFlags_DebugLevel | DebugFlags_Monitor)) {
			logFormat(LOGLEVEL_DEBUG, "");
		}
	}
#endif

	// Halt-On-Error and Error flags => terminate
	if (FLAGS_MASKED_WITH(EmulatorState_ErrorFlag | EmulatorState_HaltOnError) ==
		       (EmulatorState_ErrorFlag | EmulatorState_HaltOnError)) {
		SET_FLAGS(EmulatorState_Terminate);
		logWarn("Halt-On-Error and Error set. Stopping.");
	}
}


// See TTH, p53
// Transputer Instruction Set - Appendix ("start") states that the first link to receive a
// byte handles the boot/peek/poke protocol, and that the links are polled in a
// repeating cycle starting at link 0. Any number of sequential peeks/pokes are allowed
// down any link before bootstrap takes place.
// Note that Parachute is not a microcode emulator, and does not have a reset or
// analyse 'pin'.
void CPU::bootFromLinks() {
	// We'll come here with Link0 in Creg (from initialisation).
	// When boot.cpp returns a link, we'll set Creg to it here.
	myBoot->start();
	bootLen = myBoot->bootLen();
	myBootLinkNumber = myBoot->bootLinkNumber();
	switch (myBootLinkNumber) {
		case 0: Creg = Link0Input; break;
		case 1: Creg = Link1Input; break;
		case 2: Creg = Link2Input; break;
		case 3: Creg = Link3Input; break;
		default:
			logFatalF("Unexpected boot link number %d", myBootLinkNumber);
			SET_FLAGS(EmulatorState_Terminate);
			break;
	}
}

void CPU::emulate(const bool bootFromROM) {
	_emulate_prologue(bootFromROM);
	_emulate_loop();
	_emulate_epilogue();
}

void CPU::_emulate_prologue(const bool bootFromROM) {
	logDebug("_emulate_prologue");
#ifdef DESKTOP
	myBootFromROM = bootFromROM;
#endif
	// Initialise timing subsystem
	CycleCount = CycleCountSinceReset =
		HiClock = LoClock = LoClockLastQuantumExpiry = 0L;
	// Initialise T800 registers. See TTS, p30, CWG p74
	Oreg = Areg = Breg = 0;
	FAreg = FBreg = FCreg = (REAL64)0.0;
	// These 'preserved bits' don't tie up with those given in the spec of
	// the start instruction, in Transputer Instruction Set - Appendix.
	// That does not include the descheduling bits, FErrorFlag, and does
	// include the EnableJ0Break flag.
	CLEAR_FLAGS(EmulatorState_ErrorFlag | EmulatorState_FErrorFlag |
				EmulatorState_HaltOnError |
				EmulatorState_DeschedulePending |
				EmulatorState_DescheduleRequired);
	// Set queue pointers to magic values
	HiHead = HiTail = LoHead = LoTail = 0xDEADF00D;
	// Initialise monitor
	CurrDataAddress = CurrDisasmAddress = MemStart;
	CurrDataLen = CurrDisasmLen = 64;
	LastAjwInBytes = 16; // useful, perhaps, until next ajw

	start();

	// Go...
	//
	InstructionStartIPtr = IPtr;

	const WORD32 flags = GET_FLAGS();
	if ((flags & DebugFlags_DebugLevel) >= Debug_DisRegs) {
		DumpRegs(LOGLEVEL_DEBUG);
	}
	if ((flags & DebugFlags_Queues) == DebugFlags_Queues) {
		DumpQueueRegs(LOGLEVEL_DEBUG);
	}
	if ((flags & DebugFlags_Clocks) == DebugFlags_Clocks) {
		DumpClockRegs(LOGLEVEL_DEBUG, (WORD32)0);
	}

	// For speed, what flags do we turn on before interpreting each instruction?
	InterpFlagSet = 0;
	if (flags & DebugFlags_Clocks)
		InterpFlagSet |= EmulatorState_TimerInstruction;
	if (flags & DebugFlags_Queues)
		InterpFlagSet |= EmulatorState_QueueInstruction;
}

void CPU::_emulate_loop() {
	logDebug("---- Starting Emulation ----");
	logDebugF("Flags are 0x%08X", GET_FLAGS());
	while (IS_FLAG_CLEAR(EmulatorState_Terminate)) {
		interpret();
	}
	logDebug("---- Ending Emulation ----");
}

void CPU::_emulate_epilogue() {
	logDebug("_emulate_epilogue");
	const WORD32 flags = GET_FLAGS();
	if ((flags & DebugFlags_DebugLevel) >= Debug_DisRegs) {
		DumpRegs(LOGLEVEL_DEBUG);
	}
	if ((flags & DebugFlags_Queues) == DebugFlags_Queues) {
		DumpQueueRegs(LOGLEVEL_DEBUG);
	}
	if ((flags & DebugFlags_Clocks) == DebugFlags_Clocks) {
		DumpClockRegs(LOGLEVEL_DEBUG, (WORD32)0);
	}
}

// Executed from emulate, above, and also on receipt of a start instruction.
void CPU::start() {
#ifdef DESKTOP
	// TODO the Pico build should be able to boot from ROM, given an embedded image. Remove the DESKTOP guard.
	if (myBootFromROM) {
		logDebug("---- Starting Boot from ROM ----");
		Areg = IPtr;
		Breg = Wdesc;
		IPtr = ResetCode;
		Wdesc = MemStart;
		Creg = 0xDEADF00D; // CWG states 'undefined'.
	} else {
#endif
		logDebug("---- Starting Boot from Links ----");
		IPtr = MemStart;
		Areg = IPtr;
		Breg = Wdesc;
		Creg = Link0Input; // The default IServer link input
		// TODO set Creg to the link boot.cpp finds, when it uses multiple ones.
		bootFromLinks(); // sets bootLen.
		// NB: CWG p74 states Areg is set to the previous value of IPtr, Breg the previous of Wdesc,
		// Creg a pointer to the link the Transputer booted from.
		// The initial workspace is the first free word of memory. A low priority process.
		// i.e. ffw | 0x00000001, ffw is smallest word aligned address >= MemStart + bootlen.
		Wdesc = WordAlign((WORD32)(MemStart + (WORD32)bootLen)) | 0x00000001;
#ifdef DESKTOP
	}
#endif
	Wdesc |= 0x1;
}

int CPU::bootLinkNumber() const {
	return myBootLinkNumber;
}

// Evaluation stack routines
// Use like: HiWord=POP(); (HiWord=TOS, shuffle)
inline void CPU::DROP(void) {
	Areg = Breg; Breg = Creg;
}

inline WORD32 CPU::POP(void) {
	WORD32 r = Areg;
	DROP();
	return r;
}

inline void CPU::PUSH(WORD32 x) {
	Creg = Breg; Breg = Areg; Areg = x;
}
