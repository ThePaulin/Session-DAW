#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace daw {

using Frame = std::int64_t;

struct FrameRate {
    int numerator{24}, denominator{1};
    bool supported() const;
    int nominal() const;
    double seconds(Frame frame) const;
    bool operator==(const FrameRate&) const = default;
};

std::optional<Frame> parseTimecode(FrameRate, std::string_view);
std::string formatTimecode(FrameRate, bool drop, Frame);
Frame timecodeDay(FrameRate, bool drop);

struct FrameLoop {
    Frame in{}, out{}; // Out is exclusive.
    bool enabled{};
    bool operator==(const FrameLoop&) const = default;
};

struct TimeLoop {
    double in{}, out{};
    bool enabled() const { return out > in; }
    double wrap(double seconds) const;
};

struct Picture {
    std::string path;
    FrameRate rate;
    Frame frames{};
    std::string startTimecode;
    Frame offset{}; // Signed placement in frames at the source rate, relative to cue zero.
    std::optional<FrameLoop> loop;

    std::string validate() const;
    double secondsAt(Frame sourceFrame) const;
    double frameAt(double seconds) const;
    std::optional<Frame> displayedFrame(double seconds) const;
    std::string timecodeAt(Frame sourceFrame) const;
    std::optional<Frame> sourceFrame(std::string_view timecode) const;
    TimeLoop playbackLoop() const;
    bool operator==(const Picture&) const = default;
};

} // namespace daw
