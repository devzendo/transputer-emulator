//------------------------------------------------------------------------------
//
// File        : picolinkadapter.cpp
// Description : An adapter between a Pico USB CDC link and a GPIO Asynclink.
// License     : Apache License v2.0 - see LICENSE.txt for more details
// Created     : 29/11/2025
//
// (C) 2005-2026 Matt J. Gumbley
// matt.gumbley@devzendo.org
// http://devzendo.github.io/parachute
//
//------------------------------------------------------------------------------

#include "pico/stdlib.h"

#include "tusb.h"
#include "cdc_app.h"
#include "log.h"
#include "gpioasynclink.h"
#include "picousbseriallink.h"

using namespace std;

#include "types.h"
#include "link.h"
#include "ringbuffer.h"

constexpr int CLOCK_PIN = 0;
constexpr int TX_PIN = 2;
constexpr int RX_PIN = 3;
constexpr int LED_PIN = 25;
constexpr WORD32 WPTR = 0xCAFEF00D;
constexpr std::size_t RING_BUFFER_SIZE = 128;

static void end() {
    logFatal("Startup has ended with error");
    blink_interval_ms = BLINK_SUSPENDED;
    while (true) {
        usb_poll();
    }
}

[[noreturn]] int main() {
    setLogLevel(LOGLEVEL_DEBUG);
	blink_interval_ms = BLINK_NOT_MOUNTED;

    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);
    usb_cdc_initialise();

    usb_log_wait_for_connected();

    // Two ring buffers, one for each direction between the two links.
    const auto usbToGPIOMemory = static_cast<BYTE8 *>(malloc(RING_BUFFER_SIZE));
    if (usbToGPIOMemory == nullptr) {
        logError("Out of memory allocating USB->GPIO memory");
        end();
    }
    auto * usbToGPIORingBuffer = new RingBuffer<BYTE8>(usbToGPIOMemory, RING_BUFFER_SIZE, 0x00);

    const auto gpioToUSBMemory = static_cast<BYTE8 *>(malloc(RING_BUFFER_SIZE));
    if (gpioToUSBMemory == nullptr) {
        logError("Out of memory allocating GPIO->USB memory");
        end();
    }
    auto * gpioToUSBRingBuffer = new RingBuffer<BYTE8>(gpioToUSBMemory, RING_BUFFER_SIZE, 0x00);

    // A possible improvement for a future version of the link adapter: initialise two USB CDC ports
    // and two links, with link and log info being sent over USB. Add a log link to those embedded
    // emulator implementations that don't use two USB CDC ports.
    
    bool debugLink = true;
	blink_interval_ms = BLINK_MOUNTED;

    // Initialise USB Serial Link
    logDebugF("Link %d USB CDC", 0);
    auto * usbLink = new PicoUSBSerialLink(0, true);
    usbLink->setDebug(debugLink);
    usbLink->initialise();

    // Initialise GPIO Link
    logDebugF("Link %d GPIO", 1);
    GPIOTxRxPin txRxPin = GPIOTxRxPin(TX_PIN, RX_PIN);
    auto *gpioLink = new GPIOAsyncLink(1, false, txRxPin);
    gpioLink->setDebug(debugLink);
    gpioLink->initialise();

    logDebug("Adding GPIO link to handler");
    MultipleClockableClocker handler;
    handler.addClockable(gpioLink);

    logDebug("Creating and starting GPIO clock");
    AsyncLinkClock clock(CLOCK_PIN, handler);
    clock.start();

    logDebug("Entering main transfer loop");
	blink_interval_ms = BLINK_STREAMING;
    while (true) {
        usb_poll();
        if (usbLink->readAvailable()) {
            usbToGPIORingBuffer->push(usbLink->readByte());
        }
        if (gpioLink->readAvailable()) {
            gpioToUSBRingBuffer->push(gpioLink->readByte());
        }
        if (gpioLink->writeAvailable() && !usbToGPIORingBuffer->empty()) {
            gpioLink->writeByte(usbToGPIORingBuffer->pop());
        }
        if (usbLink->writeAvailable() && !gpioToUSBRingBuffer->empty()) {
            usbLink->writeByte(gpioToUSBRingBuffer->pop());
        }
    }
}
