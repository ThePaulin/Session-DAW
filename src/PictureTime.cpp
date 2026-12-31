#include "PictureTime.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace daw {

bool FrameRate::supported() const
{
    return *this == FrameRate{24, 1} || *this == FrameRate{25, 1}
        || *this == FrameRate{24000, 1001} || *this == FrameRate{30000, 1001};
}

int FrameRate::nominal() const { return (numerator + denominator / 2) / denominator; }
double FrameRate::seconds(Frame frame) const { return static_cast<double>(frame) * denominator / numerator; }

Frame timecodeDay(FrameRate rate, bool drop)
{
    return 86400 * rate.nominal() - (drop ? 2 * (1440 - 144) : 0);
}

std::optional<Frame> parseTimecode(FrameRate rate, std::string_view label)
{
    if (!rate.supported() || label.size() != 11 || label[2] != ':' || label[5] != ':'
        || (label[8] != ':' && label[8] != ';'))
        return {};
    std::array<int, 4> fields{};
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const auto* first = label.data() + i * 3;
        const auto [end, error] = std::from_chars(first, first + 2, fields[i]);
        if (error != std::errc{} || end != first + 2 || *first < '0' || *first > '9')
            return {};
    }
    const auto [hours, minutes, seconds, frame] = fields;
    if (hours >= 24 || minutes >= 60 || seconds >= 60 || frame >= rate.nominal())
        return {};
    const auto allMinutes = hours * 60 + minutes;
    const auto count = (allMinutes * 60 + seconds) * rate.nominal() + frame;
    if (label[8] == ':')
        return count;
    if (rate != FrameRate{30000, 1001} || (minutes % 10 != 0 && seconds == 0 && frame < 2))
        return {};
    return count - 2 * (allMinutes - allMinutes / 10);
}

std::string formatTimecode(FrameRate rate, bool drop, Frame frame)
{
    const auto day = timecodeDay(rate, drop);
    frame = (frame % day + day) % day;
    if (drop) {
        constexpr Frame tenMinutes = 17982;
        const auto remainder = frame % tenMinutes;
        frame += 18 * (frame / tenMinutes) + 2 * (std::max<Frame>(0, remainder - 2) / 1798);
    }
    const auto seconds = static_cast<int>(frame / rate.nominal());
    char label[32]{};
    std::snprintf(label, sizeof(label), "%02d:%02d:%02d%c%02d", seconds / 3600,
        (seconds / 60) % 60, seconds % 60, drop ? ';' : ':', static_cast<int>(frame % rate.nominal()));
    return label;
}

double TimeLoop::wrap(double seconds) const
{
    return enabled() && seconds >= out ? in + std::fmod(seconds - out, out - in) : seconds;
}

std::string Picture::validate() const
{
    if (path.empty() || !rate.supported() || frames <= 0 || !parseTimecode(rate, startTimecode)
        || frames > timecodeDay(rate, startTimecode[8] == ';') || offset < -18000000 || offset > 18000000)
        return "Picture needs a supported constant frame rate, a local file and valid source timecode and placement.";
    if (loop && (loop->in < 0 || loop->out > frames || loop->in >= loop->out || secondsAt(loop->in) < 0))
        return "The picture loop needs an in frame at or after cue zero and a later exclusive out frame.";
    return {};
}

double Picture::secondsAt(Frame sourceFrame) const { return rate.seconds(offset + sourceFrame); }

double Picture::frameAt(double seconds) const
{
    return seconds * rate.numerator / rate.denominator - static_cast<double>(offset);
}

std::optional<Frame> Picture::displayedFrame(double seconds) const
{
    const auto frame = std::floor(frameAt(seconds) + 1.0e-8);
    if (frame >= 0 && frame < static_cast<double>(frames))
        return static_cast<Frame>(frame);
    return {};
}

std::string Picture::timecodeAt(Frame sourceFrame) const
{
    return formatTimecode(rate, startTimecode[8] == ';', *parseTimecode(rate, startTimecode) + sourceFrame);
}

std::optional<Frame> Picture::sourceFrame(std::string_view label) const
{
    const auto frame = parseTimecode(rate, label);
    if (!frame || label[8] != startTimecode[8])
        return {};
    const auto day = timecodeDay(rate, label[8] == ';');
    const auto index = (*frame - *parseTimecode(rate, startTimecode) + day) % day;
    return index < frames ? std::optional<Frame>(index) : std::nullopt;
}

TimeLoop Picture::playbackLoop() const
{
    return loop && loop->enabled ? TimeLoop{secondsAt(loop->in), secondsAt(loop->out)} : TimeLoop{};
}

} // namespace daw
