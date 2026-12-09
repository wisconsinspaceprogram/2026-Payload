#include "blackboard.h"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace {

// Write one value as text, snprintf-style: returns the length it needed
int formatValue(char* out, size_t cap, const Value& value) {
    return std::visit(
        [&](const auto& v) -> int {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::string>) {
                return snprintf(out, cap, "%s", v.c_str());
            } else if constexpr (std::is_same_v<T, uint32_t>) {
                return snprintf(out, cap, "%lu", static_cast<unsigned long>(v));
            } else if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, int>) {
                return snprintf(out, cap, "%d", static_cast<int>(v));
            } else {
                return snprintf(out, cap, "%.3f", static_cast<double>(v));
            }
        },
        value);
}

// Type names for schema(), in Value's alternative order
constexpr const char* kTypeNames[] = {"bool", "int", "uint32", "float", "double", "string"};

// Size of one value in an encode() packet
size_t encodedValueSize(const Value& value) {
    return std::visit([](const auto& v) -> size_t { return sizeof v; }, value);
}

}  // namespace

size_t Blackboard::encode(uint8_t* out, size_t cap) const {
    if (encodedSize() > cap) return 0;
    size_t len = 0;
    for (const Channel& ch : channels_) {
        if (ch.radio != Radio::kSend) continue;
        // The Teensy is little-endian, so copying the bytes is the wire format.
        // registerChannel refuses strings, so only fixed-size types get here.
        std::visit(
            [&](const auto& v) {
                if constexpr (!std::is_same_v<std::decay_t<decltype(v)>, std::string>) {
                    memcpy(out + len, &v, sizeof v);
                    len += sizeof v;
                }
            },
            ch.value);
    }
    return len;
}

size_t Blackboard::encodedSize() const {
    size_t len = 0;
    for (const Channel& ch : channels_) {
        if (ch.radio == Radio::kSend) len += encodedValueSize(ch.value);
    }
    return len;
}

std::string Blackboard::schema() const {
    std::string out;
    for (const Channel& ch : channels_) {
        if (ch.radio != Radio::kSend) continue;
        if (!out.empty()) out += ',';
        out += ch.name + ':' + kTypeNames[ch.value.index()];
    }
    return out;
}

size_t Blackboard::pack(char* out, size_t cap) const {
    if (cap == 0) return 0;
    out[0] = '\0';
    size_t len = 0;
    for (const Channel& ch : channels_) {
        size_t start = len;
        int n = snprintf(out + len, cap - len, "%s%s=", len ? "," : "", ch.name.c_str());
        if (n < 0 || static_cast<size_t>(n) >= cap - len) {
            out[start] = '\0';
            return start;
        }
        len += n;
        n = formatValue(out + len, cap - len, ch.value);
        if (n < 0 || static_cast<size_t>(n) >= cap - len) {
            out[start] = '\0';
            return start;
        }
        len += n;
    }
    return len;
}

void Blackboard::halt(const std::string& msg) {
    while (true) {
        Serial.println(msg.c_str());
        delay(1000);
    }
}

bool Blackboard::write(const std::string& name, const Value& value) {
    auto it = index_.find(name);
    if (it == index_.end()) return false;
    Channel& ch = channels_[it->second];
    if (ch.value.index() != value.index()) return false;
    ch.value = value;
    return true;
}
