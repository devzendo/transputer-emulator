//------------------------------------------------------------------------------
//
// File        : main.cpp
// Description : main entry point for the emulator
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 29/06/2005
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#ifdef PICO
#include "bsp/board_api.h"
#include "tusb.h"
#include "cdc_app.h"
#include "pico/stdlib.h"
#include <malloc.h>
#endif

#include <string>

#ifdef DESKTOP
#include <fstream>
#include <sstream>
#endif
// May be needed only for desktop builds...
//#include <iostream>
//#include <cstdio>
//#include <cstring>
//#include <cstdlib>
//#include <map>
//#include <set>

using namespace std;

#include "platformdetection.h"
#include "constants.h"
#include "types.h"
#include "flags.h"
#include "memloc.h"
#include "memory.h"
#include "cpu.h"
#include "log.h"
#include "link.h"
#include "linkfactory.h"
#include "version.h"

// global variables
long ramSize;
long romSize;
WORD32 flags;

#ifdef DESKTOP

static char *romFile;
static char *progName;
set<WORD32> breakpointAddresses;
map<std::string, WORD32> symbolToAddress;
WORD32 SPP, RPP;

void usage() {
	logInfoF("Parachute v%s Portable Transputer Emulator " __DATE__, projectVersion);
	logInfo("  (C) 2005-2026 Matt J. Gumbley");
	logInfo("  http://devzendo.github.io/parachute");
	logInfo("Usage:");
	logInfoF("%s: [options] [romfile]", progName);
	logInfo("If romfile is given it is loaded at the end of memory, and the Emulator uses Boot From ROM. If it is not");
	logInfo("given, the Emulator uses Boot From Link, waiting for the boot protocol on Link 0.");
	logInfo("Options:");
	logInfo("  -c    Displays configuration summary");
    logInfo("  -p    Displays platform information");
	logInfo("  -da   Enables disassembly during emulation");
	logInfo("  -dr   Enables disassembly & registers during emulation");
	logInfo("  -do   Enables disassembly & regs & opr/fpentry");
	logInfo("  -df   Full debug");
	logInfo("  -di   Enables IServer debug");
	logInfo("  -dl   Enables link communications debug");
	logInfo("  -dq   Enables queues debug");
	logInfo("  -dc   Enables clocks / timers debug");
	logInfo("  -dm   Enables memory read/write debug for data");
	logInfo("  -dM   Enables memory read/write debug for data & instructions");
	logInfo("  -h    Displays this usage summary");
	logInfo("  -l<X> Sets log level. X is one of [diwef] for DEBUG, INFO");
	logInfo("        WARN, ERROR or FATAL. Default is INFO");
	logInfo("  -L<N><T> Sets link type. N is 0..3 and T is F, S, M, T for");
	logInfo("        FIFO, Socket, shared Memory, TTY (COM port on Windows).");
	logInfo("        Default is FIFO.");
	logInfo("        (only FIFO & TTY implemented yet)");
	logInfo("  -T<N><TTY device file|COM number> (e.g. -T0/dev/tty.usbmodem2102 or -T013 for COM13:) for link N 0..3");
	logInfo("        (Forces link N to type T)");
	logInfo("  -m<X> Sets initial memory size to X MB");
	logInfo("  -i    Enters interactive monitor immediately");
	logInfo("  -j    Enables break on j0");
	logInfo("  -x    Terminate emulation upon memory violation");
	logInfo("  -s<F> Load a list of symbols (lines with NAME HEX-ADDRESS) from file X");
	logInfo("  -b<H> Add H (a hex address or symbol) as a breakpoint (can be repeated)");
	logInfo("        (Note: symbols must have been specified first with -s<F> to give");
	logInfo("         a symbol as a breakpoint)");
	logInfo("  -e    Enables debug features that assist eForth debugging:");
	logInfo("        Displays the data and return stacks (with symbols)");
	logInfo("        (Note: symbols must have been specified first with -s<F> and");
	logInfo("         these must include stack symbols)");
	logInfo("  -tvs  program-file optional-input-file output-file");
	logInfo("        Run a program from Mike Brüstle's validation suite");
}

void showConfiguration() {
	logInfoF("Memory size:     #%08X bytes. (%dMB)", ramSize, ramSize/Mega);
	logInfoF("Internal memory: #%08X to #%08X", InternalMemStart, InternalMemEnd);
	logInfoF("External memory: #%08X to #%08X", ExternalMemStart, InternalMemStart + ramSize);
	// TODO we're not showing the ROM memory range here.
}

void showPlatform() {
    logInfo("Platform:");
#if defined(PLATFORM_WINDOWS)
    logInfo("WINDOWS");
#endif
#if defined(PLATFORM_OSX)
    logInfo("OSX");
#endif
#if defined(PLATFORM_LINUX)
    logInfo("LINUX");
#endif
#if defined(PLATFORM_PICO)
    logInfo("PICO");
#endif
#if defined(PLATFORM_BITS_64)
    logInfo("64 bits");
#endif
#if defined(PLATFORM_BITS_32)
    logInfo("32 bits");
#endif
}

bool processCommandLine(int argc, char *argv[]) {
	bool showConf = false;
	int newMegs = 4;
	int logLevel = LOGLEVEL_INFO;
	for (int i = 1; i < argc; i++) {
		//logDebugF("Processing cmd line arg %d of %d : '%s'", i, argc, argv[i]);
		if (strlen(argv[i]) > 1 && argv[i][0] == '-') {
			switch (argv[i][1]) {
				case 'h':
				case '?':
				    usage();
				    return false;
                case 'p':
                    showPlatform();
                    exit(0);
				case 'c':
					showConf = true;
					break;
				case 'm':
					if (strlen(argv[i]) >= 3) {
#if defined(PLATFORM_WINDOWS)
						int n = sscanf_s(&argv[i][2], "%d", &newMegs);
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
						int n = sscanf(&argv[i][2], "%d", &newMegs);
#endif
						if (n == 1) {
							if (newMegs < 4 || newMegs > 64) {
								logFatal("Initial memory size must be in range [4..64] MB");
								return false;
							}
							ramSize = newMegs * Mega;
							logInfoF("Initial memory size set to #%08X (%ld) bytes", ramSize, ramSize);
						} else {
							logFatalF("'%s' is not of the form -m<number> to "
									"set the initial memory size", argv[i]);
							return false;
						}
					} else {
						logFatal("No argument given to -m<number> to set the initial memory size");
						return false;
					}
					break;
 				case 'l':
					switch (argv[i][2]) {
						case 'd':
							logLevel = LOGLEVEL_DEBUG;
							break;
						case 'i':
							logLevel = LOGLEVEL_INFO;
							break;
						case 'w':
							logLevel = LOGLEVEL_WARN;
							break;
						case 'e':
							logLevel = LOGLEVEL_ERROR;
							break;
						case 'f':
							logLevel = LOGLEVEL_FATAL;
							break;
						default:
							logFatal("Incorrect level given to -l<loglevel> to set logging level.");
							logFatal("<loglevel> is one of [diwef] for DEBUG, INFO, WARN, ERROR or FATAL.");
							return false;
					}
					setLogLevel(logLevel);
					break;
 				case 'd':
					switch (argv[i][2]) {
						case 'a':
							SET_FLAGS(Debug_Disasm);
							break;
						case 'r':
							SET_FLAGS(Debug_DisRegs);
							break;
						case 'o':
							SET_FLAGS(Debug_OprCodes);
							break;
						case 'f': SET_FLAGS((Debug_OprCodes |
											MemAccessDebug_ReadWriteData | // Full is too much
											DebugFlags_LinkComms |
											DebugFlags_Clocks |
											DebugFlags_Queues |
											DebugFlags_IDiag));
							break;
						case 'i':
							SET_FLAGS(DebugFlags_IDiag);
							break;
						case 'l':
							SET_FLAGS(DebugFlags_LinkComms);
							break;
						case 'q':
							SET_FLAGS(DebugFlags_Queues);
							break;
						case 'c':
							SET_FLAGS(DebugFlags_Clocks);
							break;
						case 'm':
							SET_FLAGS(MemAccessDebug_ReadWriteData);
							break;
						case 'M':
							SET_FLAGS(MemAccessDebug_Full);
							break;
						default:
							usage();
							return false;
					}
					break;
				case 'i':
					SET_FLAGS(DebugFlags_Monitor | Debug_DisRegs);
					break;
				case 'j':
					SET_FLAGS(EmulatorState_J0Break);
					break;
				case 'x':
					SET_FLAGS(DebugFlags_TerminateOnMemViol);
					break;
				case 'b': {
					// TODO if you want a breakpoint at a symbol whose name is a valid hex number, tough!
					char symbolName[40];
					WORD32 breakpointAddress = 0;
#if defined(PLATFORM_WINDOWS)
					if (sscanf_s(&argv[i][2], "%s", sizeof(symbolName), symbolName) == 1) {
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
					if (sscanf(&argv[i][2], "%s", symbolName) == 1) {
#endif
						if (symbolToAddress.count(symbolName) == 1) {
							breakpointAddresses.insert(symbolToAddress[symbolName]);
							break;
						}
						// else fall through to try hex..
					}
#if defined(PLATFORM_WINDOWS)
					if (sscanf_s(&argv[i][2], "%x", &breakpointAddress) == 1) {
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
					if (sscanf(&argv[i][2], "%x", &breakpointAddress) == 1) {
#endif
						breakpointAddresses.insert(breakpointAddress);
					} else {
						logFatal("-b must be directly followed by a hex address or symbol e.g. -b8007F123");
						return false;
					}
					}
					break;
				case 's': {
					char symbolFile[128];
#if defined(PLATFORM_WINDOWS)
					if (sscanf_s(&argv[i][2], "%s", sizeof(symbolFile), symbolFile) == 1) {
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
					if (sscanf(&argv[i][2], "%s", symbolFile) == 1) {
#endif
						std::ifstream read(symbolFile);
						for (std::string line; std::getline(read, line); ) {
							// inserting the line into a stream that helps us parse the content
							std::stringstream ss(line);
							// read each symbol
							std::string symbolName;
							std::string addressString;
							ss >> symbolName;
							ss >> addressString;
							WORD32 symbolAddress;
#if defined(PLATFORM_WINDOWS)
							if (sscanf_s(addressString.c_str(), "08%x", &symbolAddress) == 1) {
#elif defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
							if (sscanf(addressString.c_str(), "%08x", &symbolAddress) == 1) {
#endif
								// logDebugF("name [%s] value 0x%08X", symbolName.c_str(), symbolAddress);
								symbolToAddress[symbolName] = symbolAddress;
							} else {
								logFatalF("Symbol %s 'address' %s is not a valid 8-digit hex address", symbolName.c_str(), addressString.c_str());
								return false;
							}
						}
					} else {
						logFatal("-s must be directly followed by a symbol file");
						return false;
					}
					}
					break;
				case 'e': {
					SET_FLAGS(DebugFlags_eForth);
					bool gotAllSymbols =
						(symbolToAddress.count("SPP") == 1) &&
						(symbolToAddress.count("RPP") == 1);
					if (!gotAllSymbols) {
						logFatal("-e option requires SPP and RPP symbols");
						return false;
					}
					SPP = symbolToAddress["SPP"];
					RPP = symbolToAddress["RPP"];
					}
					break;
				case 't':
					if (std::string(argv[i]) == "-tvs") {
						// -tvs  program-file optional-input-file output-file
						// i     i+1          i+2                 i+3
						if (argc < i+4) {
							logFatal("-tvs requires program-file optional-input-file output-file");
							return false;
						}
						i += 3;
						// Skip the arguments here, the linkfactory uses the arguments; we just don't
						// want them in the command line that we can serve to the emulator.
						SET_FLAGS(EmulatorState_TVS);
					} else {
						logFatalF("Unknown option '%s'", argv[i]);
						return false;
					}
					break;
			}
		} else {
			romFile = argv[i];
		}
	}
	if (showConf) {
		showConfiguration();
	}
	//logDebug("End of cmd line processing");
	return true;
}

#ifdef UNIX
void segViolHandler(int sig) {
	logFatal("Segmentation violation. Terminating");
	fflush(stdout);
	exit(-1);
}

void interruptHandler(int sig) {
	signal(SIGINT,interruptHandler);
	logWarn("Emulator interrupted.. indicating shutdown is necessary");
	fflush(stdout);
	SET_FLAGS(EmulatorState_Terminate);
}
#endif // UNIX

#endif // DESKTOP

#ifdef PICO

constexpr int LED_PIN = 25;

uint32_t getTotalHeap(void) {
	extern char __StackLimit, __bss_end__;
	return &__StackLimit  - &__bss_end__;
}

uint32_t getFreeHeap(void) {
	struct mallinfo m = mallinfo();
	return getTotalHeap() - m.uordblks;
}
#endif

void doExit(int exitCode) {
	static char spinner[] = "-\\|/";
	int spin_index = 0;
#ifdef PICO
	blink_interval_ms = BLINK_SUSPENDED;

	while (true) {
		board_delay(50);

		usb_poll();
		usb_log_flush();
		usb_log_write((uint8_t *) "  ", 2);
		usb_log_write((uint8_t *) &spinner[spin_index], 1);
		usb_log_write((uint8_t *) "  \r", 3);
		spin_index = (spin_index + 1) & 0x03;
		usb_log_flush();
		usb_poll();
	}
#endif
#ifdef DESKTOP
	exit(exitCode);
#endif
}

#ifdef DESKTOP
int main(int argc, char *argv[]) {
#else
int main() {
#endif

#if defined(PLATFORM_PICO)
	gpio_init(LED_PIN);
	gpio_set_dir(LED_PIN, GPIO_OUT);
	usb_cdc_initialise();
	// Bringup hacks...
	// Blink quickly until the host is connected and reading the log interface.
	blink_interval_ms = BLINK_STREAMING;

	usb_log_wait_for_knock();
	blink_interval_ms = BLINK_NOT_MOUNTED;

	logInfoF("Total heap 0x%08X (%d KB) Free heap 0x%08X (%d KB)\n", getTotalHeap(), getTotalHeap() / Kilo, getFreeHeap(), getFreeHeap() / Kilo);
	// Total heap 0x0003C700 Free heap 0x0003C2B8
#endif

	Memory *memory = nullptr;
	CPU *cpu = nullptr;
#ifdef DESKTOP
	SymbolTable *symbolTable;
	progName = argv[0];
	romFile = nullptr;
#endif
	ramSize = DefaultMemSize;
	romSize = 0;
	flags = 0;

#ifdef EMBEDDED
	int logLevel = LOGLEVEL_INFO;
	setLogLevel(logLevel);
	SET_FLAGS((Debug_OprCodes |
				MemAccessDebug_ReadWriteData | // Full is too much
				DebugFlags_TerminateOnMemViol |
				// DebugFlags_LinkComms |
				DebugFlags_Clocks |
				DebugFlags_Queues |
				// Debug_Disasm |
				// Debug_DisRegs |
				DebugFlags_IDiag));
#endif


#if defined(PLATFORM_OSX) // I only use CLion on OSX
	// Stop CLion reporting this check as unreachable (which it is, on systems that don't
	// have 4 byte WORD32s).
#pragma clang diagnostic push
#pragma ide diagnostic ignored "OCDFAInspection"
#endif
	if (sizeof(WORD32) != 4) {
		logInfoF("size of WORD32 is %d bytes when it should be 4 bytes", sizeof(WORD32));
		exit(1);
	}

#if defined(PLATFORM_OSX) // I only use CLion on OSX
#pragma clang diagnostic pop
#endif

#if defined(DESKTOP)
	if (!processCommandLine(argc, argv)) {
		exit(1);
	}
#endif
	LinkFactory *linkFactory = new LinkFactory(false, IS_FLAG_SET(DebugFlags_LinkComms) ? true : false);
#if defined(DESKTOP)
	if (!linkFactory->processCommandLine(argc, argv)) {
		exit(1);
	}
#endif
#ifdef UNIX
	// TODO how to implement signal handlers for Windows?
	signal(SIGSEGV, segViolHandler);
	signal(SIGINT, interruptHandler);
#endif
#if defined(DESKTOP)
	symbolTable = new SymbolTable();
	int symbolCount = 0;
	for (map<std::string, WORD32>::const_iterator iter = symbolToAddress.begin();
		iter != symbolToAddress.end(); iter++) {
		symbolTable->addSymbol(iter->first, iter->second);
        	symbolCount++;
	}
	if (symbolCount != 0) {
		logInfoF("Added %d symbol(s)", symbolCount);
	}
#endif

	logDebug("Constructing memory...");
	memory = new Memory();
	logDebug("Memory constructed");
#if defined(DESKTOP)
	if (!memory->initialiseROMFileAndSymbolTable(romFile, symbolTable)) {
		delete linkFactory;
		exit(1);
	}
#endif
	logDebug("Initialising memory...");
	if (!memory->initialise(ramSize)) {
		logFatal("Memory initialisation failed");
		delete linkFactory;
		logInfo("END");
		doExit(1);
	}
	logDebug("Constructing CPU...");
	cpu = new CPU();
#if defined(DESKTOP)
	cpu->initialiseSymbolTable(symbolTable);
#endif
	logDebug("Initialising CPU");
	if (!cpu->initialise(memory, linkFactory)) {
		logFatal("CPU setup failed");
		delete linkFactory;
		delete memory;
		logInfo("END");
		doExit(1);
	}

#if defined(DESKTOP)
	for (set<WORD32>::const_iterator iter = breakpointAddresses.begin();
		 iter != breakpointAddresses.end(); iter++) {
		cpu->addBreakpoint(*iter);
	}
	if (IS_FLAG_SET(DebugFlags_eForth)) {
		cpu->seteForthStackAddresses(SPP, RPP);
	}
#endif
	logInfo("Start of emulation");

#if defined(DESKTOP)
	cpu->emulate(romFile != nullptr);
	fflush(stdout);
#else
#if defined(PICO)
	blink_interval_ms = BLINK_MOUNTED;
#endif

	cpu->emulate(false);
	logInfo("End of emulation");
#endif

	delete linkFactory;
	delete memory;
	delete cpu;
#ifdef DESKTOP
	delete symbolTable;
#endif
	logInfo("END");
	doExit(0);
}

