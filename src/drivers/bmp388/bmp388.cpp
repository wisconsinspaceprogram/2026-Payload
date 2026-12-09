#include "drivers/bmp388/bmp388.h"

#include <Arduino.h>
#include <cmath>

namespace {

constexpr uint8_t kAddr = 0x77;

// Registers
constexpr uint8_t kRegChipId = 0x00;
constexpr uint8_t kRegErr = 0x02;
constexpr uint8_t kRegData = 0x04;  // pressure 0x04-0x06, temperature 0x07-0x09
constexpr uint8_t kRegPwrCtrl = 0x1B;
constexpr uint8_t kRegOsr = 0x1C;
constexpr uint8_t kRegOdr = 0x1D;
constexpr uint8_t kRegConfig = 0x1F;
constexpr uint8_t kRegCalib = 0x31;  // 21 bytes, 0x31-0x45
constexpr uint8_t kRegCmd = 0x7E;

constexpr uint8_t kChipId = 0x50;
constexpr uint8_t kCmdSoftReset = 0xB6;
constexpr uint8_t kErrConf = 0x04;  // ERR_REG conf_err bit

// OSR: pressure x8 (bits 2-0 = 3), temperature x1 (bits 5-3 = 0)
constexpr uint8_t kOsr = 0x03;
// ODR: 50 Hz. A x8/x1 measurement takes ~19 ms, so this is the fastest
// rate those settings allow (datasheet 3.9.2).
constexpr uint8_t kOdr50Hz = 0x02;
// CONFIG: IIR filter coefficient 3 (bits 3-1 = 2)
constexpr uint8_t kConfigIir3 = 0x04;
// PWR_CTRL: pressure on, temperature on, normal mode (bits 5-4 = 3)
constexpr uint8_t kPwrNormal = 0x33;

// The sensor needs ~2 ms after power-on or reset before it answers
// (datasheet 1, t_startup). Wait one measurement period after starting
// normal mode so the first dispatch() doesn't see the reset values.
constexpr uint32_t kBootTimeoutMs = 1000;
constexpr uint32_t kResetMs = 10;
constexpr uint32_t kFirstSampleMs = 40;

constexpr uint8_t kCalibLen = 21;

// Standard atmosphere, for altitude from pressure
constexpr double kSeaLevelHpa = 1013.25;

uint16_t readU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

int16_t readI16(const uint8_t* p) {
    return static_cast<int16_t>(readU16(p));
}

uint32_t readU24(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16);
}

}  // namespace

Bmp388::Bmp388(Blackboard& bb, I2c& i2c)
    : i2c_(i2c),
      pressure_hpa_(bb.registerChannel<float>("baro.pressure_hpa", Radio::kSend)),
      temperature_c_(bb.registerChannel<float>("baro.temperature_c", Radio::kSend)),
      altitude_m_(bb.registerChannel<float>("baro.altitude_m", Radio::kSend)),
      healthy_(bb.registerChannel<bool>("baro.healthy", Radio::kSend)),
      read_errors_(bb.registerChannel<int>("baro.read_errors")) {}

bool Bmp388::init() {
    i2c_.begin();

    uint8_t id = 0;
    uint32_t start = millis();
    while (!i2c_.read(kAddr, kRegChipId, &id, 1) || id != kChipId) {
        if (millis() - start > kBootTimeoutMs) return false;
        delay(10);
    }

    // Reset so a warm restart (Teensy reset without power cycle) starts from
    // sleep mode, where the measurement settings can be changed
    if (!i2c_.write(kAddr, kRegCmd, kCmdSoftReset)) return false;
    delay(kResetMs);

    uint8_t c[kCalibLen];
    if (!i2c_.read(kAddr, kRegCalib, c, sizeof c)) return false;

    // Datasheet 9.1: NVM integers to floating-point coefficients
    cal_.t1 = readU16(&c[0]) * 0x1p8;
    cal_.t2 = readU16(&c[2]) * 0x1p-30;
    cal_.t3 = static_cast<int8_t>(c[4]) * 0x1p-48;
    cal_.p1 = (readI16(&c[5]) - 0x1p14) * 0x1p-20;
    cal_.p2 = (readI16(&c[7]) - 0x1p14) * 0x1p-29;
    cal_.p3 = static_cast<int8_t>(c[9]) * 0x1p-32;
    cal_.p4 = static_cast<int8_t>(c[10]) * 0x1p-37;
    cal_.p5 = readU16(&c[11]) * 0x1p3;
    cal_.p6 = readU16(&c[13]) * 0x1p-6;
    cal_.p7 = static_cast<int8_t>(c[15]) * 0x1p-8;
    cal_.p8 = static_cast<int8_t>(c[16]) * 0x1p-15;
    cal_.p9 = readI16(&c[17]) * 0x1p-48;
    cal_.p10 = static_cast<int8_t>(c[19]) * 0x1p-48;
    cal_.p11 = static_cast<int8_t>(c[20]) * 0x1p-65;

    // Settings must be written in sleep mode, before switching to normal
    if (!i2c_.write(kAddr, kRegOsr, kOsr)) return false;
    if (!i2c_.write(kAddr, kRegOdr, kOdr50Hz)) return false;
    if (!i2c_.write(kAddr, kRegConfig, kConfigIir3)) return false;
    if (!i2c_.write(kAddr, kRegPwrCtrl, kPwrNormal)) return false;

    // The sensor refuses normal mode if the ODR is too fast for the OSR
    uint8_t err = 0;
    if (!i2c_.read(kAddr, kRegErr, &err, 1) || (err & kErrConf)) return false;

    delay(kFirstSampleMs);
    return true;
}

void Bmp388::dispatch() {
    uint8_t buf[6];
    healthy_ = i2c_.read(kAddr, kRegData, buf, sizeof buf);
    if (!healthy_) {
        read_errors_++;
        return;
    }

    double raw_p = readU24(&buf[0]);
    double raw_t = readU24(&buf[3]);

    // Datasheet 9.2. Doubles: the coefficients span 2^-65 .. 2^8, and the
    // Teensy 4.1's FPU does double precision in hardware.
    double dt = raw_t - cal_.t1;
    double t = dt * cal_.t2 + dt * dt * cal_.t3;  // deg C

    double t2 = t * t;
    double t3 = t2 * t;
    double offset = cal_.p5 + cal_.p6 * t + cal_.p7 * t2 + cal_.p8 * t3;
    double sens = raw_p * (cal_.p1 + cal_.p2 * t + cal_.p3 * t2 + cal_.p4 * t3);
    double p2 = raw_p * raw_p;
    double p = offset + sens + p2 * (cal_.p9 + cal_.p10 * t) + p2 * raw_p * cal_.p11;  // Pa

    double hpa = p / 100.0;
    temperature_c_ = static_cast<float>(t);
    pressure_hpa_ = static_cast<float>(hpa);
    altitude_m_ = static_cast<float>(44330.0 * (1.0 - pow(hpa / kSeaLevelHpa, 0.190295)));
}
