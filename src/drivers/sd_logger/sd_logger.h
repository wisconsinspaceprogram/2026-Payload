#pragma once

// Logs every blackboard channel to the Teensy 4.1's built-in SD card slot,
// the full record of the flight (the radio only carries some channels).
//
// Each boot opens a new file, LOG000.TXT, LOG001.TXT, ... Its first line is
// "#schema ..." (the radio packet layout, for ground/decode_packet.py); each
// dispatch() then appends one line in the same text format as serial:
//   clock_time=1793200000,uptime_ms=1200,cycle_count=12,imu.yaw_deg=3.100,...
//
// Writes are flushed to the card once a second, so losing power loses at
// most about the last second. Use a FAT32 (or exFAT) card.

#include <SD.h>
#include <cstdint>

#include "blackboard/blackboard.h"

class SdLogger {
public:
    // The blackboard is read on every dispatch(), so it must outlive the
    // logger. Registers the logger's "sd.*" channels on the blackboard.
    explicit SdLogger(Blackboard& bb);

    // Mounts the card, opens the next unused LOG###.TXT, and writes the
    // schema line. Returns false if there's no card or the file can't be
    // created; dispatch() then only reports sd.healthy = 0.
    bool init();

    // Appends this cycle's line and updates the health channels. Call it
    // after the sensors so the line carries this cycle's values.
    void dispatch();

private:
    const Blackboard& bb_;

    // Blackboard channels
    bool& healthy_;      // the last write succeeded
    int& write_errors_;  // failed writes

    File file_;
    uint32_t last_flush_ms_ = 0;
    char line_[1024];  // room for the whole blackboard as text
};
