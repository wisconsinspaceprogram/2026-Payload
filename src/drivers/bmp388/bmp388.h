#pragma once

// Driver for the Adafruit BMP388 barometric pressure breakout over I2C.
//
// The sensor runs in normal mode, measuring on its own at 50 Hz with 8x
// pressure / 1x temperature oversampling and IIR filter coefficient 3
// (Bosch's recommended "drone" settings, datasheet table 9), so each
// dispatch() is one 6-byte read of the latest raw sample. The raw values
// are compensated with the sensor's factory trim, read once in init().
//
// Wiring (Adafruit breakout -> Teensy), via STEMMA QT or the header pins:
//   VIN -> 3.3V, GND -> GND, SCK -> SCL (pin 19), SDI -> SDA (pin 18).
//   SDO left floating is pulled high on the breakout, selecting 0x77.
// Shares the I2C bus with the BNO055 (0x28).
//
// Data registers (24-bit unsigned, little-endian, raw ADC counts):
//   0x04 pressure, 0x07 temperature

#include <cstdint>

#include "blackboard/blackboard.h"
#include "i2c/i2c.h"

class Bmp388 {
public:
    // The bus must be wired to the sensor and outlive the driver.
    // Registers the driver's "baro.*" channels on the blackboard.
    Bmp388(Blackboard& bb, I2c& i2c);

    // Starts the bus, waits for the sensor to boot, resets it, reads its
    // calibration, and starts continuous measurement. Returns false if the
    // sensor didn't respond or rejected the configuration.
    bool init();

    // Reads the latest sample, compensates it into the blackboard, and
    // updates the health channels.
    void dispatch();

private:
    // Factory trim, already scaled to floating point (datasheet 9.1)
    struct Calibration {
        double t1, t2, t3;
        double p1, p2, p3, p4, p5, p6, p7, p8, p9, p10, p11;
    };

    I2c& i2c_;
    Calibration cal_{};

    // Blackboard channels
    float& pressure_hpa_;   // ~300 .. 1250, the sensor's range
    float& temperature_c_;  // die temperature, -40 .. 85
    float& altitude_m_;     // pressure altitude against 1013.25 hPa
    bool& healthy_;         // the last read succeeded
    int& read_errors_;      // failed reads
};
