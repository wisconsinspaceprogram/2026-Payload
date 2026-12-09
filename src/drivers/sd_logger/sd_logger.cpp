#include "drivers/sd_logger/sd_logger.h"

#include <Arduino.h>
#include <cstdio>

namespace {

constexpr int kMaxFiles = 1000;  // LOG000 .. LOG999
constexpr uint32_t kFlushIntervalMs = 1000;

}  // namespace

SdLogger::SdLogger(Blackboard& bb)
    : bb_(bb),
      healthy_(bb.registerChannel<bool>("sd.healthy", Radio::kSend)),
      write_errors_(bb.registerChannel<int>("sd.write_errors")) {}

bool SdLogger::init() {
    if (!SD.begin(BUILTIN_SDCARD)) return false;

    char name[16];
    for (int i = 0; i < kMaxFiles; i++) {
        snprintf(name, sizeof name, "LOG%03d.TXT", i);
        if (!SD.exists(name)) {
            file_ = SD.open(name, FILE_WRITE);
            break;
        }
    }
    if (!file_) return false;

    file_.print("#schema ");
    file_.println(bb_.schema().c_str());
    file_.flush();
    last_flush_ms_ = millis();
    return true;
}

void SdLogger::dispatch() {
    healthy_ = static_cast<bool>(file_);
    if (!healthy_) return;

    // Replace pack()'s terminator with the newline; the file doesn't need one
    size_t len = bb_.pack(line_, sizeof line_);
    line_[len++] = '\n';

    healthy_ = file_.write(line_, len) == len;
    if (!healthy_) {
        write_errors_++;
        return;
    }

    if (millis() - last_flush_ms_ >= kFlushIntervalMs) {
        file_.flush();
        last_flush_ms_ = millis();
    }
}
