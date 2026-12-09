#pragma once

// Blackboard: a central store of named telemetry channels.
// Not thread-safe; use only from the main control loop.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>

// uint32_t holds times: Unix seconds from the RTC or milliseconds from millis()
using Value = std::variant<bool, int, uint32_t, float, double, std::string>;

// Whether a channel goes in the binary radio packet. Every channel goes to
// serial and the SD log either way.
enum class Radio { kSkip, kSend };

struct Channel {
    std::string name;
    Value value;
    Radio radio;
};

class Blackboard {
public:
    // Add a new channel of type T and return a reference to its value, so it
    // can be read/written like a plain variable with no name lookup. Pass
    // Radio::kSend to include it in the radio packet; the initial value is
    // optional (defaults to 0 / false / ""). Halts with an error over Serial
    // if the name is empty or already registered, or a string channel is
    // sent by radio (the Teensy builds without exceptions, and these are
    // always coding mistakes).
    // Example:
    //   float& roll = bb.registerChannel<float>("imu.roll", Radio::kSend);
    //   roll = 12.5f;
    //
    // The reference stays valid for the Blackboard's lifetime: channels_ never
    // moves existing elements, and a channel's type never changes (write()
    // rejects mismatched types), so the variant always holds this same T.
    template <typename T>
    T& registerChannel(const std::string& name, Radio radio = Radio::kSkip,
                       const T& initial = T{}) {
        if (name.empty()) halt("Blackboard: empty channel name");
        if (index_.count(name)) halt("Blackboard: duplicate channel '" + name + "'");
        if (std::is_same_v<T, std::string> && radio == Radio::kSend) {
            halt("Blackboard: string channel '" + name + "' can't go by radio");
        }
        index_[name] = channels_.size();
        channels_.push_back({name, Value{initial}, radio});
        return std::get<T>(channels_.back().value);
    }

    // Overwrite a channel's value. Returns false if the channel doesn't exist
    // or the value's type doesn't match the channel's type.
    bool write(const std::string& name, const Value& value);

    // Read a channel into `out`. Returns false if the channel doesn't exist
    // or T doesn't match the channel's type.
    template <typename T>
    bool read(const std::string& name, T& out) const {
        auto it = index_.find(name);
        if (it == index_.end()) return false;
        const T* v = std::get_if<T>(&channels_[it->second].value);
        if (!v) return false;
        out = *v;
        return true;
    }

    // All channels, in the order they were registered.
    const std::deque<Channel>& channels() const { return channels_; }

    // Write every channel as text, "name=value,name=value", into `out` (cap
    // includes the terminator). Floats get 3 decimals, bools 0/1. Stops at
    // the first channel that doesn't fit and returns the length written.
    // Used for serial and the SD log.
    size_t pack(char* out, size_t cap) const;

    // Write the Radio::kSend channels as one binary packet, for the radio:
    // each value in registration order, at its type's own size, little-endian
    // (bool 1 byte, int/uint32/float 4, double 8), with no separators.
    // Returns the length written, or 0 if it doesn't fit in cap.
    size_t encode(uint8_t* out, size_t cap) const;

    // Length of every encode() packet.
    size_t encodedSize() const;

    // The packet layout as text, "name:type,name:type,...", e.g.
    // "imu.roll_deg:float,imu.healthy:bool". main prints it over serial and
    // the SD log writes it at the top of each file, after "#schema ", so the
    // ground decoder knows how to read packets.
    std::string schema() const;

private:
    // Print `msg` over Serial once a second, forever, so it is seen whenever
    // a serial monitor connects.
    [[noreturn]] static void halt(const std::string& msg);

    // deque (not vector) so adding channels never moves existing ones,
    // which keeps the references returned by registerChannel valid.
    std::deque<Channel> channels_;
    std::unordered_map<std::string, size_t> index_;  // name -> position in channels_
};
