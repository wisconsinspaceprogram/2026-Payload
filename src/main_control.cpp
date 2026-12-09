#include <Arduino.h>
#include <cstdint>
#include "blackboard/blackboard.h"
#include "drivers/bmp388/bmp388.h"
#include "drivers/bno055/bno055.h"
#ifndef NO_RADIO
#include "drivers/rfm95/rfm95.h"
#endif
#include "i2c/i2c.h"
#ifndef NO_RADIO
#include "spi/spi.h"
#endif
#ifdef DUMMY_DATA
#include "drivers/dummy/dummy.h"
#endif

// The Teensy core provides main(): it calls setup() once, then loop() forever.
// Everything below is global so both can reach it. Constructors only register
// blackboard channels; hardware is touched in setup().

// 10 Hz means 100 milliseconds per cycle
constexpr uint32_t kIntervalMs = 100;

// How long setup() waits for a serial monitor before running without one
constexpr uint32_t kSerialWaitMs = 2000;

// initialize blackboard
Blackboard bb;
// Unix time in seconds from the Teensy's RTC (for logging/telemetry only).
// Uploading from Teensyduino sets the RTC to the PC's clock; it keeps
// time across resets only with a coin cell on VBAT.
uint32_t& clock_time = bb.registerChannel<uint32_t>("clock_time", Radio::kSend);
// Milliseconds since boot when the current cycle started
uint32_t& uptime_ms = bb.registerChannel<uint32_t>("uptime_ms", Radio::kSend);
int& cycle_count = bb.registerChannel<int>("cycle_count");

I2c i2c(Wire);
Bno055 bno055(bb, i2c);
Bmp388 bmp388(bb, i2c);
#ifndef NO_RADIO
Spi radio_spi(SPI, 10);
Rfm95 rfm95(bb, radio_spi);
#endif
#ifdef DUMMY_DATA
DummyData dummy(bb);
#endif

// Room for the whole blackboard as text; unlike the radio, serial has no
// 255-byte limit
char serial_line[1024];

// Schedule on millis(), which never jumps; the RTC can jump when GPS
// sets the time, which would stall or burst the loop.
uint32_t next_cycle;

void setup() {
    // USB serial ignores the baud rate. Wait briefly so init messages aren't
    // lost, but never block flight on a missing monitor.
    Serial.begin(115200);
    while (!Serial && millis() < kSerialWaitMs) {
    }

    // run init() of all drivers
    if (!bno055.init()) {
        Serial.println("BNO055 init failed");
    }
    if (!bmp388.init()) {
        Serial.println("BMP388 init failed");
    }
#ifndef NO_RADIO
    if (!rfm95.init()) {
        Serial.println("RFM95 init failed");
    }
#endif

    next_cycle = millis();
}

void loop() {
    // Return early rather than busy-wait, so the core's yield() keeps running
    // between calls. Signed difference so this keeps working when millis()
    // wraps (~49 days).
    if (static_cast<int32_t>(millis() - next_cycle) < 0) return;
    next_cycle += kIntervalMs;

    clock_time = Teensy3Clock.get();
    uptime_ms = millis();
    cycle_count++;

    // simpleRTK2B dispatch()
    bno055.dispatch();
    bmp388.dispatch();
#ifdef DUMMY_DATA
    dummy.dispatch();
#endif

    // Publish the whole blackboard over USB serial, one line per cycle, in
    // the same format as the radio packet. Skipped when no monitor is
    // connected so a full USB buffer never stalls the loop.
    if (Serial) {
        bb.pack(serial_line, sizeof serial_line);
        Serial.println(serial_line);
    }

    // Radio last, so the packet carries this cycle's values
#ifndef NO_RADIO
    rfm95.dispatch();
#endif
}
