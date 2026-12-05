//------------------------------------------------------------------------------
//
// File        : linkfactory.h
// Description : Factory for creating derived classes of Link
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 19/07/2005
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#ifndef LINKFACTORY_H
#define LINKFACTORY_H

#include "platformdetection.h"

#if defined(PLATFORM_PICO)
class GPIOTxRxPin; // Forward declaration
#endif // PLATFORM_PICO

class LinkFactory {
public:
	LinkFactory(bool isServer, bool isDebug);
	bool processCommandLine(int argc, char *argv[]);
	Link *createLink(int linkNo);
private:
	int myLinkTypes[4]{};
	std::string myLinkFileNames[4]; // Only when filenames of e.g. TTY links given on command line.
	bool bServer;
	bool bDebug;
	bool bTVS;
	std::string tvsProgram;
	std::string tvsInput;
	std::string tvsOutput;
#if defined(PLATFORM_PICO)
	GPIOTxRxPin *txRxPin; // TODO MULTIPLE GPIO.

#endif // PLATFORM_PICO
};

#endif // LINKFACTORY_H

