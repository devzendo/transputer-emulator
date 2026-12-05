//------------------------------------------------------------------------------
//
// File        : linkfactory.cpp
// Description : Factory for creating derived classes of Link
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 19/07/2005
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include <cstdlib>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>
#include "platformdetection.h"
#include "link.h"

#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
#include "fifolink.h"
#include "ttylink.h"
#elif defined(PLATFORM_WINDOWS)
#include <windows.h>
#include "namedpipelink.h"
#include "commlink.h"
#elif defined(PLATFORM_PICO)
#include "../PicoUSBCDC/picousbseriallink.h"
#include "gpioasynclink.h"
#endif

#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_WINDOWS)
#include "tvslink.h"
#include "inmemorylink.h"
#endif

#include "nulllink.h"

#include "linkfactory.h"
#include "log.h"

#if defined(PLATFORM_PICO)
constexpr int TX_PIN = 2;
constexpr int RX_PIN = 3;
#endif // PLATFORM_PICO

LinkFactory::LinkFactory(bool isServer, bool isDebug) {
	logDebug("LinkFactory CTOR");
	bServer = isServer;
	bDebug = isDebug;
	bTVS = false;
#if defined(PLATFORM_PICO)
	logInfo("Initialising GPIOTxRxPin");
	txRxPin = new GPIOTxRxPin(TX_PIN, RX_PIN); // TODO MULTIPLE GPIO
	myLinkTypes[0] = LinkType_USBCDC;
	myLinkTypes[1] = LinkType_GPIO; // TODO MULTIPLE GPIO.
	for (int i = 2; i < 4; i++) {
		myLinkTypes[i] = LinkType_Null; // for now, until we have PIO links
	}
#else
	for (int i = 0; i < 4; i++) {
		myLinkTypes[i] = LinkType_FIFO;
	}
#endif
	for (int i = 0; i < 4; i++) {
		myLinkFileNames[i] = std::string();
	}
}

#if defined(DESKTOP)
static void linkConfigError(char *arg, const char *reason) {
	logFatalF("Command line option '%s' is not of the form -L<0..3><F|S|M> (%s)", arg, reason);
}

bool LinkFactory::processCommandLine(int argc, char *argv[]) {
	for (int i = 1; i < argc; i++) {
		if (argv[i][0] == '-' && argv[i][1] == 'L') {
			if (strlen(argv[i]) != 4) {
				linkConfigError(argv[i], "not four characters long");
				return false;
			}
			char n = argv[i][2];
			char t = argv[i][3];
			if (!isdigit(n)) {
				linkConfigError(argv[i], "not -L<number>");
				return false;
			}
			if (n > '3') {
				linkConfigError(argv[i], "not in range -L<0..3>");
				return false;
			}
			if ((t != 'F' && t != 'S' && t != 'M' && t != 'T')) {
				linkConfigError(argv[i], "type not F, S, M, T");
				return false;
			}
			switch (t) {
				case 'F': myLinkTypes[n - '0'] = LinkType_FIFO; break;
				case 'S': myLinkTypes[n - '0'] = LinkType_Socket; break;
				case 'M': myLinkTypes[n - '0'] = LinkType_SharedMemory; break;
				case 'T': myLinkTypes[n - '0'] = LinkType_TTY; break;
			}
		}
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
		if (argv[i][0] == '-' && argv[i][1] == 'T') {
			if (strlen(argv[i]) <= 3) {
				logFatalF("%s must supply a TTY device filename", argv[i]);
				return false;
			}
			char n = argv[i][2];
			if (!isdigit(n)) {
				logFatalF("%s is not of the form -T<number>...", argv[i]);
				return false;
			}
			if (n > '3') {
				logFatalF("%s is not in range -T<0..3>", argv[i]);
				return false;
			}
			myLinkFileNames[n - '0'] = std::string(argv[i] + 3);
			myLinkTypes[n - '0'] = LinkType_TTY;
			logDebugF("Link %d COM device filename: %s", n - '0', myLinkFileNames[n - '0'].c_str());
		}
#endif
#if defined(PLATFORM_WINDOWS)
		if (argv[i][0] == '-' && argv[i][1] == 'T') {
			if (strlen(argv[i]) <= 3) {
				logFatalF("%s must supply a COM port number (e.g. -T3 for COM3:)", argv[i]);
				return false;
			}
			char n;
			int com;
			if (sscanf_s(argv[i], "-T%1c%d", &n, (unsigned)sizeof(char), &com) != 2) {
				logFatalF("%s is not of the form -T<link><COM-number> (e.g. -T03 for Link 0 = COM3:)...", argv[i]);
				return false;
			}
			if (n > '3') {
				logFatalF("%s is not in range -T<0..3><COM-number>", argv[i]);
				return false;
			}
			std::ostringstream comfile;
			// See https://www.systutorials.com/com-port-programming-in-win32/
			comfile << "\\\\.\\COM" << com;
			myLinkFileNames[n - '0'] = comfile.str();
			myLinkTypes[n - '0'] = LinkType_TTY;
			logDebugF("Link %d COM device filename: %s", n - '0', myLinkFileNames[n - '0'].c_str());
		}
#endif
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_WINDOWS)
		if (std::string(argv[i]) == "-tvs") {
			if (bServer) {
				logFatal("TVS support is only for the emulator, not iserver");
				return false;
			}
			// -tvs  program-file optional-input-file output-file
			// i     i+1          i+2                 i+3
			if (argc < i+4) {
				logFatal("-tvs requires program-file optional-input-file output-file");
				return false;
			}
			bTVS = true;
			tvsProgram = std::string(argv[++i]);
			tvsInput = std::string(argv[++i]);
			tvsOutput = std::string(argv[++i]);
			logInfoF("TVS Program [%s] Input [%s] Output [%s]", tvsProgram.c_str(), tvsInput.c_str(), tvsOutput.c_str());
			myLinkTypes[0] = LinkType_TVS;
			myLinkTypes[1] = LinkType_Null;
			myLinkTypes[2] = LinkType_Null;
			myLinkTypes[3] = LinkType_Null;
		}
#endif
	}

	// Validation
	bool linksAllGood = true;
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_WINDOWS)
	for (int i = 0; i < 4; i++) {
		if (myLinkTypes[i] == LinkType_TTY && myLinkFileNames[i].empty()) {
			logFatalF("TTY/COM link %d has not been given a device filename", i);
			linksAllGood = false;
		}
	}
#endif
	return linksAllGood;
}
#else // DESKTOP
// Embedded version..
bool LinkFactory::processCommandLine(int argc, char *argv[]) {
	return true;
}
#endif // DESKTOP

Link *LinkFactory::createLink(int linkNo) {
	Link *newLink = nullptr;
	logDebugF("Creating Link %d of type %d...", linkNo, myLinkTypes[linkNo]);
	switch (myLinkTypes[linkNo]) {
		case LinkType_FIFO:
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
			logDebugF("Link %d FIFO", linkNo);
			newLink = new FIFOLink(linkNo, bServer);
#elif defined(PLATFORM_WINDOWS)
			logDebugF("Link %d Named Pipe", linkNo);
			newLink = new NamedPipeLink(linkNo, bServer);
#endif
			break;
		case LinkType_Socket:
			logFatal("Socket links not yet implemented");
			return nullptr;
		case LinkType_SharedMemory:
			logFatal("Shared memory links not yet implemented");
			return nullptr;
		case LinkType_TVS:
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX) || defined(PLATFORM_WINDOWS)
			logDebugF("Link %d TVS", linkNo);
			newLink = new TVSLink(linkNo, tvsProgram, tvsInput, tvsOutput);
#else
			logFatal("TVS links not implemented on this platform");
			return nullptr;
#endif
			break;
		case LinkType_Null:
			logDebugF("Link %d Null", linkNo);
			newLink = new NullLink(linkNo, bServer);
			break;
#if defined(PLATFORM_PICO)
		case LinkType_USBCDC:
			logDebugF("Link %d USB CDC", linkNo);
			newLink = new PicoUSBSerialLink(linkNo, bServer);
			break;
		case LinkType_GPIO:
			logDebugF("Link %d GPIO", linkNo);
			// TODO MULTIPLE GPIO. At the moment we only have one GPIO link available, using the one TxRxPin,
			// MultipleClockableClocker and AsyncLinkClocker that are in the LinkFactory. There's one clock pin,
			// one TX and one RX pin. Revisit this to permit multiple GPIOs, with different TX/RX pins, sharing
			// the same clock objects. Maybe the clock objects would be needed outside the LinkFactory, say for
			// representing the passing of time for the CPU's timers?
			newLink = new GPIOAsyncLink(linkNo, false, *txRxPin);
			break;
#endif
		case LinkType_TTY:
			logDebugF("Link %d TTY/COM", linkNo);
#if defined(PLATFORM_OSX) || defined(PLATFORM_LINUX)
			newLink = new TTYLink(linkNo, bServer, myLinkFileNames[linkNo]);
#endif
#if defined(PLATFORM_WINDOWS)
			newLink = new CommLink(linkNo, bServer, myLinkFileNames[linkNo]);
#endif
			break;
		case LinkType_InMemory:
			logFatal("InMemory links not available via the LinkFactory");
			// Use the InMemoryLinkFactory as it gives you a linked pair of InMemoryLinks.
			// With the other 'paired' links like FIFO, Named Pair, you can create either side independently of the
			// other (as the link material changes with respect to bServer). Not so with InMemoryLinks - they're
			// not individually creatable.
			break;
		default:
			logFatal("Unknown link type requested");
			return nullptr;
	}
	newLink->setDebug(bDebug);
	return newLink;
}


