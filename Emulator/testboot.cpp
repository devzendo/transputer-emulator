//------------------------------------------------------------------------------
//
// File        : testboot.cpp
// Description : Tests the peek/poke boot protocol over links to memory.
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 19/04/2026
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include <thread>
#include <atomic>

#include "gtest/gtest.h"
using namespace std;
#include "boot.h"
#include "inmemorylink.h"
#include "log.h"
#include "memory.h"
#include "types.h"
#include "memloc.h"

WORD32 flags;
#include "flags.h"

class PeekPokeBootTest : public ::testing::Test {
public:
    PeekPokeBootTest()  {
    }
protected:

    Memory *myMemory;
    InMemoryLinkFactory *m_linkFactory[4];
    Link *myBootLinks[4];
    Link *myControlLinks[4];
    Boot *myBoot = nullptr;
    std::thread *m_thread = nullptr;
    std::atomic<bool> setupDone{false};
    std::atomic<bool> done{false};
    std::atomic<int> bootLen{0};


    void SetUp() override {
        setLogLevel(LOGLEVEL_DEBUG);
        // Flags is a global, so needs completely blanking before each test! Else the terminate flag won't be isolated
        // between tests.
        flags = 0;
        SET_FLAGS(DebugFlags_LinkComms | MemAccessDebug_Full | DebugFlags_TerminateOnMemViol);
        logDebug("SetUp start");
	    myMemory = new Memory();
        if (!myMemory->initialise(1024)) {
            logError("Memory initialisation failed");
            FAIL();
        }
	    SymbolTable * symbolTable = new SymbolTable();
        myMemory->initialiseROMFileAndSymbolTable(nullptr, symbolTable);

        logDebug("Link setup");
        for (int i = 0; i < 4; i++) {
            m_linkFactory[i] = new InMemoryLinkFactory(i, i);
            myControlLinks[i] = dynamic_cast<InMemoryLink *>(m_linkFactory[i]->linkB());
            myControlLinks[i]->initialise();
            myBootLinks[i] = dynamic_cast<InMemoryLink *>(m_linkFactory[i]->linkA());
            myBootLinks[i]->setDebug(true);
            myBootLinks[i]->initialise();
        }

        logDebug("Setup complete");
        logFlush();
        logDebug("vvvvv TEST vvvvv");
        // Individual tests may do their own setup (memory, etc) before calling startBoot() below, but they MUST
        // store true in the setupDone atomic flag before calling startBoot.
    }

    void startBoot() {
        logDebug("Boot setup waiting for initial setup");
        while (!setupDone.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        logDebug("Initial setup done; booting...");
        myBoot = new Boot();
        myBoot->initialise(myMemory, myBootLinks);
        // It reads from the 'client' links, this test writes to the 'control' (server) links.

        // Boot has to run in a separate thread for historic reasons - these used to be only synchronous links that
        // boot would read without sensing that they have any data (current behaviour) and this will block. So if we
        // called start, the first byte read will block... and the test setup will never be able to send the
        // peek/poke/boot.
        // Now we sense for the links having data for each item of the boot protocol - but it's still cleaner to run
        // the boot in a separate thread. It's guarded by atomics.
        logDebug("Starting thread");
        m_thread = new std::thread([this] {
            logDebug("Thread started, booting...");
            myBoot->start();
            logDebug("Boot finished");
            bootLen.store(myBoot->bootLen(), std::memory_order_release);
            logDebug("Boot thread ending");
            done.store(true, std::memory_order_release);
        });
    }

    void waitUntilEndOfBoot() const {
        while (!done.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        if (m_thread != nullptr) {
            logDebug("Joining thread");
            m_thread->join();
            logDebug("Thread joined");
        }
    }

    void TearDown() override {
        logDebug("^^^^^ TEST ^^^^^");
        logDebug("TearDown start");
        // notify?
        for (int i = 0; i < 4; i++) {
            myBootLinks[i]->resetLink();
            delete myBootLinks[i];
            myControlLinks[i]->resetLink();
            delete myControlLinks[i];
            delete m_linkFactory[i];
        }
        delete myMemory;
        delete myBoot;
        logDebug("TearDown complete");
        logFlush();
    }

    static void littleSleep() {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }

    void terminateBootLoop() const {
        logDebug("Terminating boot loop");
        // Terminate boot loop by booting:
        myControlLinks[0]->writeByte(2); // Shortest boot code
        myControlLinks[0]->writeByte(0xDE);
        myControlLinks[0]->writeByte(0xAD);
        logDebug("Boot loop should be ended now");
    }

    void bootFromLink(const int linkNo) {
        setupDone.store(true, std::memory_order_release);
        startBoot();

        const int boot_length = 7;
        myControlLinks[linkNo]->writeByte(boot_length);
        myControlLinks[linkNo]->writeByte(0x00);
        myControlLinks[linkNo]->writeByte(0x01);
        myControlLinks[linkNo]->writeByte(0x02);
        myControlLinks[linkNo]->writeByte(0x03);
        myControlLinks[linkNo]->writeByte(0x04);
        myControlLinks[linkNo]->writeByte(0x05);
        myControlLinks[linkNo]->writeByte(0x06);

        littleSleep();
        waitUntilEndOfBoot();

        // The boot loop will have terminated.
        EXPECT_EQ(myMemory->getByte(MemStart + 0), 0x00);
        EXPECT_EQ(myMemory->getByte(MemStart + 1), 0x01);
        EXPECT_EQ(myMemory->getByte(MemStart + 2), 0x02);
        EXPECT_EQ(myMemory->getByte(MemStart + 3), 0x03);
        EXPECT_EQ(myMemory->getByte(MemStart + 4), 0x04);
        EXPECT_EQ(myMemory->getByte(MemStart + 5), 0x05);
        EXPECT_EQ(myMemory->getByte(MemStart + 6), 0x06);

        EXPECT_EQ(myMemory->getByte(MemStart + 7), 0x00);

        EXPECT_EQ(myBoot->bootLen(), 7);
        EXPECT_EQ(myBoot->bootLinkNumber(), linkNo);
    }
};

// For characterising the basic functionality, we only use Link0. There's a test later that exercises the
// full boot protocol over a variety of links, and the above test is used to boot over any link.

TEST_F(PeekPokeBootTest, PeekAWordFromLegalMemory) {
    myMemory->setWord(MemStart + 20, 0xCAFEF00D);

    setupDone.store(true, std::memory_order_release);
    startBoot();

    myControlLinks[0]->writeByte(BOOT_PEEK);
    myControlLinks[0]->writeWord(MemStart + 20);

    littleSleep();
    WORD32 word = myControlLinks[0]->readWord();

    terminateBootLoop();
    waitUntilEndOfBoot();
    EXPECT_EQ(word, 0xCAFEF00D);
}

TEST_F(PeekPokeBootTest, PeekAWordFromOutsideLegalMemory) {
    setupDone.store(true, std::memory_order_release);
    startBoot();

    myControlLinks[0]->writeByte(BOOT_PEEK);
    myControlLinks[0]->writeWord(MemStart + 1025);

    littleSleep();
    WORD32 word = myControlLinks[0]->readWord();

    terminateBootLoop();
    waitUntilEndOfBoot();
    EXPECT_EQ(word, 0xDEADF00D);
}

TEST_F(PeekPokeBootTest, PokeAWordToLegalMemory) {
    setupDone.store(true, std::memory_order_release);
    startBoot();

    myControlLinks[0]->writeByte(BOOT_POKE);
    myControlLinks[0]->writeWord(MemStart + 20);
    myControlLinks[0]->writeWord(0x12345678);

    littleSleep();

    terminateBootLoop();
    waitUntilEndOfBoot();
    const WORD32 word = myMemory->getWord(MemStart + 20);
    EXPECT_EQ(word, 0x12345678);
}

// We are setting the flags so that memory violations cause the terminate
// flag to be set. The boot code will not allow writes outside memory, so
// this attempt will NOT cause the terminate flag to be set, but cannot
// otherwise be detected- a warning diag is reported. Manually observe this:
TEST_F(PeekPokeBootTest, PokeAWordOutsideLegalMemory) {
    setupDone.store(true, std::memory_order_release);
    startBoot();

    myControlLinks[0]->writeByte(BOOT_POKE);
    myControlLinks[0]->writeWord(MemStart + 1025);
    myControlLinks[0]->writeWord(0x12345678);

    littleSleep();

    terminateBootLoop();
    waitUntilEndOfBoot();
    EXPECT_EQ(IS_FLAG_SET(EmulatorState_Terminate), false);
}

TEST_F(PeekPokeBootTest, InitialConditions) {
    logDebug("Start of InitialConditions");
    setupDone.store(true, std::memory_order_release);
    startBoot();
    EXPECT_EQ(myBoot->bootLinkNumber(), -1);
    logDebug("Terminating boot loop");

    terminateBootLoop(); // sends a minimum 2-byte boot file
    logDebug("Waiting a bit");

    littleSleep();
    logDebug("Waiting for end of boot");
    waitUntilEndOfBoot();
    EXPECT_EQ(bootLen.load(), 2);
}

TEST_F(PeekPokeBootTest, BootItFromLink0) {
    bootFromLink(0);
}

TEST_F(PeekPokeBootTest, BootItFromLink1) {
    bootFromLink(1);
}

TEST_F(PeekPokeBootTest, BootItFromLink2) {
    bootFromLink(2);
}

TEST_F(PeekPokeBootTest, BootItFromLink3) {
    bootFromLink(3);
}

TEST_F(PeekPokeBootTest, BootTerminated) {
    setupDone.store(true, std::memory_order_release);
    startBoot();

    littleSleep();

    // Reset like emuserver does...
    logDebug("Terminating boot loop and resetting link");
	SET_FLAGS(EmulatorState_Terminate); // Boot senses this...
    myBootLinks[0]->resetLink();
    logDebug("Sleep then waiting for end of boot");

    littleSleep();
    waitUntilEndOfBoot();

    EXPECT_EQ(myBoot->bootLen(), 0);
}

TEST_F(PeekPokeBootTest, BootProtocolOnAnyLink) {
    myMemory->setWord(MemStart + 40, 0xCAFEF00D);

    setupDone.store(true, std::memory_order_release);
    startBoot();

    // Poke on link 1
    myControlLinks[1]->writeByte(BOOT_POKE);
    myControlLinks[1]->writeWord(MemStart + 20);
    myControlLinks[1]->writeWord(0x12345678);
    littleSleep();

    // Peek on link 2
    myControlLinks[2]->writeByte(BOOT_PEEK);
    myControlLinks[2]->writeWord(MemStart + 40);
    littleSleep();
    const WORD32 peekedWord = myControlLinks[2]->readWord();

    // Boot on link 3
    int boot_length = 7;
    myControlLinks[3]->writeByte(boot_length);
    myControlLinks[3]->writeByte(0x00);
    myControlLinks[3]->writeByte(0x01);
    myControlLinks[3]->writeByte(0x02);
    myControlLinks[3]->writeByte(0x03);
    myControlLinks[3]->writeByte(0x04);
    myControlLinks[3]->writeByte(0x05);
    myControlLinks[3]->writeByte(0x06);
    littleSleep();
    waitUntilEndOfBoot();

    // The boot loop will have terminated.
    EXPECT_EQ(myMemory->getByte(MemStart + 0), 0x00);
    EXPECT_EQ(myMemory->getByte(MemStart + 1), 0x01);
    EXPECT_EQ(myMemory->getByte(MemStart + 2), 0x02);
    EXPECT_EQ(myMemory->getByte(MemStart + 3), 0x03);
    EXPECT_EQ(myMemory->getByte(MemStart + 4), 0x04);
    EXPECT_EQ(myMemory->getByte(MemStart + 5), 0x05);
    EXPECT_EQ(myMemory->getByte(MemStart + 6), 0x06);
    EXPECT_EQ(myMemory->getByte(MemStart + 7), 0x00);

    EXPECT_EQ(myBoot->bootLen(), 7);
    EXPECT_EQ(myBoot->bootLinkNumber(), 3);

    // This was poked on link 1
    const WORD32 pokedWord = myMemory->getWord(MemStart + 20);
    EXPECT_EQ(pokedWord, 0x12345678);
    // Peeked on link 2
    EXPECT_EQ(peekedWord, 0xCAFEF00D);
}
