#include "PictureMedia.h"
#include "Project.h"
#include "Timeline.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

namespace daw {
using namespace juce;
using namespace std::chrono_literals;

namespace {
constexpr int previewWidth = 480, previewHeight = 270;
constexpr int frameBytes = previewWidth * previewHeight * 4;
constexpr Frame batchSize = 10, reserveFrames = 5;
constexpr std::size_t cacheSize = 28;

StringArray command()
{
    return {ffmpegExecutable(), "-hide_banner", "-loglevel", "error", "-nostdin", "-y"};
}

Result run(const StringArray& args, std::chrono::steady_clock::duration timeout, const std::atomic_bool* cancel)
{
    ChildProcess process;
    if (!process.start(args, 0))
        return Result::fail("FFmpeg could not start. Install FFmpeg 7.1 or later, or set SESSION_DAW_FFMPEG.");
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (process.isRunning()) {
        if ((cancel && cancel->load()) || std::chrono::steady_clock::now() >= deadline) {
            // POSIX kill notifications must be reaped even when no output is read.
            process.kill();
            process.waitForProcessToFinish(2000);
            return Result::fail((cancel && cancel->load()) ? "Picture operation cancelled." : "FFmpeg timed out.");
        }
        std::this_thread::sleep_for(1ms);
    }
    return process.getExitCode() == 0 ? Result::ok()
        : Result::fail("FFmpeg could not read the picture. Check the file and the FFmpeg installation.");
}

struct Decoded { Frame frame; Image image; };

Result decode(const PictureSource& source, Frame from, Frame count, std::vector<Decoded>& output,
              const std::atomic_bool* cancel)
{
    const auto first = source.timestamps[static_cast<std::size_t>(from)];
    const auto last = source.timestamps[static_cast<std::size_t>(from + count - 1)];
    TemporaryFile raw(".rgba");
    auto args = command();
    args.addArray({"-xerror", "-copyts", "-threads", "2", "-filter_threads", "1", "-protocol_whitelist", "file,pipe"});
    // Seeking backwards gives the decoder the preceding keyframe and enough
    // preroll for reordered frames. The filter selects exact presentation times.
    const auto coarse = std::max(0.0, static_cast<double>(first) * source.timebaseNumerator
        / source.timebaseDenominator - 1.0);
    if (coarse > 0 && source.picture.rate.seconds(from) > 1.0)
        args.addArray({"-noaccurate_seek", "-seek_timestamp", "1", "-ss", String(coarse, 6)});
    args.addArray({"-i", asText(source.picture.path), "-map", "0:V:0", "-vf",
        "select=between(pts\\," + String(first) + "\\," + String(last)
            + "),scale=w='if(gt(dar,16/9),480,max(2,trunc(270*dar/2)*2))':"
            "h='if(gt(dar,16/9),max(2,trunc(480/dar/2)*2),270)',setsar=1,pad=480:270:(ow-iw)/2:(oh-ih)/2",
        "-an", "-sn", "-dn", "-fps_mode", "passthrough", "-frames:v", String(count),
        "-threads:v", "1", "-pix_fmt", "rgba", "-f", "rawvideo", raw.getFile().getFullPathName()});
    if (const auto result = run(args, 5s, cancel); result.failed())
        return result;
    FileInputStream input(raw.getFile());
    if (!input.openedOk() || input.getTotalLength() != count * frameBytes)
        return Result::fail("The decoder did not return every requested source frame.");

    std::vector<uint8> pixels(frameBytes);
    for (Frame index = 0; index < count; ++index) {
        if (input.read(pixels.data(), frameBytes) != frameBytes)
            return Result::fail("A decoded preview frame is incomplete.");
        Image image(Image::ARGB, previewWidth, previewHeight, false, SoftwareImageType());
        const Image::BitmapData bitmap(image, Image::BitmapData::writeOnly);
        for (int y = 0; y < previewHeight; ++y) {
            auto* destination = reinterpret_cast<PixelARGB*>(bitmap.getLinePointer(y));
            const auto* pixel = pixels.data() + y * previewWidth * 4;
            for (int x = 0; x < previewWidth; ++x, pixel += 4)
                destination[x].setARGB(255, pixel[0], pixel[1], pixel[2]);
        }
        output.push_back({from + index, std::move(image)});
    }
    return Result::ok();
}
} // namespace

String ffmpegExecutable()
{
    const auto configured = SystemStats::getEnvironmentVariable("SESSION_DAW_FFMPEG", {});
    if (configured.isNotEmpty())
        return configured;
#if JUCE_MAC
    for (const auto* path : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"})
        if (File(path).existsAsFile())
            return path;
#endif
    return "ffmpeg";
}

Result probePicture(const File& file, PictureSource& source, const std::atomic_bool* cancel)
{
    if (!file.existsAsFile())
        return Result::fail("Picture file is missing. Choose Relink Picture to locate it.");
    if (!file.hasFileExtension(".mov;.mp4"))
        return Result::fail("Choose a constant-frame-rate H.264 MOV or MP4.");
    TemporaryFile packets(".framecrc"), metadata(".ffmetadata");
    auto args = command();
    args.addArray({"-copyts", "-protocol_whitelist", "file,pipe", "-i", file.getFullPathName(),
        "-map", "0:V:0", "-c:v", "copy", "-f", "framecrc", packets.getFile().getFullPathName(),
        "-map_metadata", "0:s:V:0", "-f", "ffmetadata", metadata.getFile().getFullPathName()});
    if (const auto result = run(args, 60s, cancel); result.failed())
        return result;

    FileInputStream rawPackets(packets.getFile());
    if (!rawPackets.openedOk())
        return Result::fail("Could not read the picture timestamp index.");
    BufferedInputStream packetStream(rawPackets, 32768);
    std::vector<std::int64_t> timestamps;
    int timebaseNumerator = 0, timebaseDenominator = 0;
    bool h264 = false;
    std::int64_t shortest = 0, longest = 0;
    while (!packetStream.isExhausted() && (!cancel || !cancel->load())) {
        const auto line = packetStream.readNextLine().trim();
        if (line.startsWith("#tb 0: ")) {
            const auto ratio = line.fromFirstOccurrenceOf(": ", false, false);
            timebaseNumerator = ratio.upToFirstOccurrenceOf("/", false, false).getIntValue();
            timebaseDenominator = ratio.fromFirstOccurrenceOf("/", false, false).getIntValue();
        } else if (line == "#codec_id 0: h264") {
            h264 = true;
        } else if (line.startsWith("0,")) {
            const auto parts = StringArray::fromTokens(line, ",", {});
            const auto pts = parts[2].trim();
            const auto duration = parts[3].trim();
            if (parts.size() < 6 || pts.isEmpty() || !pts.containsOnly("-0123456789")
                || !duration.containsOnly("0123456789") || timestamps.size() >= 2592000)
                return Result::fail("Picture timestamps are missing or exceed the supported timecode day.");
            const auto value = pts.getLargeIntValue();
            if (value < -1000000000000LL || value > 1000000000000LL)
                return Result::fail("Picture timestamps exceed the supported range.");
            timestamps.push_back(value);
            const auto length = duration.getLargeIntValue();
            if (length > 0) {
                shortest = shortest == 0 ? length : std::min(shortest, length);
                longest = std::max(longest, length);
            }
        }
    }
    if (cancel && cancel->load())
        return Result::fail("Picture operation cancelled.");
    if (!h264 || timestamps.empty() || timebaseNumerator <= 0 || timebaseDenominator <= 0)
        return Result::fail("Choose a constant-frame-rate H.264 MOV or MP4.");
    std::ranges::sort(timestamps);
    FrameRate rate{0, 1};
    double lowestError = 1.000001;
    const bool ordered = std::adjacent_find(timestamps.begin(), timestamps.end()) == timestamps.end();
    if (ordered && (timestamps.size() > 1 || shortest > 0)) {
        for (const auto candidate : {FrameRate{24, 1}, FrameRate{25, 1}, FrameRate{24000, 1001}, FrameRate{30000, 1001}}) {
            const auto period = candidate.seconds(1) * timebaseDenominator / timebaseNumerator;
            // MOV/MP4 can round constant-rate frames to an incompatible timebase
            // (for example 23.976 fps at 90 kHz). Compare cumulative timestamps
            // to the ideal cadence and retain the actual integer PTS for seeking.
            const auto roundingSlack = std::min(1.000001, period * 0.05);
            auto error = shortest > 0 ? std::max(std::abs(shortest - period), std::abs(longest - period)) : 0.0;
            for (std::size_t i = 1; error <= roundingSlack && error < lowestError && i < timestamps.size(); ++i)
                error = std::max(error, std::abs((timestamps[i] - timestamps.front()) - i * period));
            if (error <= roundingSlack && error < lowestError) {
                lowestError = error;
                rate = candidate;
            }
        }
    }
    if (!rate.supported())
        return Result::fail("Conform picture to constant 24, 25, 23.976 or 29.97 fps before importing.");

    std::string label = "00:00:00:00";
    for (const auto& line : StringArray::fromLines(metadata.getFile().loadFileAsString()))
        if (line.startsWithIgnoreCase("timecode=")) {
            label = line.substring(9).replace("\\;", ";").toStdString();
            if (!parseTimecode(rate, label))
                return Result::fail("The embedded source timecode is invalid for this frame rate.");
            break;
        }
    Picture picture{file.getFullPathName().toStdString(), rate, static_cast<Frame>(timestamps.size()), label};
    if (auto problem = picture.validate(); !problem.empty())
        return Result::fail(asText(problem));
    PictureSource candidate{std::move(picture), timebaseNumerator, timebaseDenominator, std::move(timestamps)};
    std::vector<Decoded> firstFrame;
    if (const auto result = decode(candidate, 0, 1, firstFrame, cancel); result.failed())
        return result;
    source = std::move(candidate);
    return Result::ok();
}

struct PicturePreview::Worker {
    explicit Worker(PicturePreview& component)
        : owner(component), safe(&component), thread([this] { work(); }) {}
    ~Worker()
    {
        {
            std::lock_guard lock(mutex);
            closing = true;
            cancelTask.store(true);
        }
        ready.notify_one();
        thread.join();
    }

    struct Probe { File file; ProbeCallback callback; };
    PicturePreview& owner;
    Component::SafePointer<PicturePreview> safe;
    std::mutex mutex;
    std::condition_variable ready;
    std::shared_ptr<const PictureSource> source;
    std::optional<Probe> probe;
    std::optional<Frame> desired;
    std::deque<Decoded> cache;
    std::optional<Frame> failed;
    String error;
    bool playing{}, dirty{}, inspecting{}, closing{};
    std::atomic_bool cancelTask{};
    std::thread thread;

    Image lookup(Frame index) const
    {
        const auto item = std::ranges::find(cache, index, &Decoded::frame);
        return item == cache.end() ? Image{} : item->image;
    }

    void work()
    {
        std::unique_lock lock(mutex);
        while (!closing) {
            ready.wait(lock, [&] { return closing || dirty; });
            if (closing)
                break;
            dirty = false;
            cancelTask.store(false);
            if (probe) {
                auto request = std::move(*probe);
                probe.reset();
                inspecting = true;
                const auto destination = safe;
                lock.unlock();
                auto inspected = std::make_shared<PictureSource>();
                auto result = probePicture(request.file, *inspected, &cancelTask);
                MessageManager::callAsync([destination, request = std::move(request), result, inspected] {
                    if (destination)
                        request.callback(result, result.wasOk() ? inspected : nullptr);
                });
                lock.lock();
                inspecting = false;
                dirty = true;
                continue;
            }
            if (!source || !desired || failed == desired)
                continue;
            auto first = *desired;
            if (playing)
                while (first < source->picture.frames && first <= *desired + reserveFrames && lookup(first).isValid())
                    ++first;
            if (first >= source->picture.frames || first == failed || (first != *desired && first > *desired + reserveFrames)
                || lookup(first).isValid())
                continue;
            const auto count = std::min(playing ? batchSize : Frame{1}, source->picture.frames - first);
            auto clip = source;
            lock.unlock();
            std::vector<Decoded> decoded;
            const auto result = decode(*clip, first, count, decoded, &cancelTask);
            lock.lock();
            if (closing || cancelTask.load() || source != clip)
                continue;
            if (result.failed()) {
                failed = first;
                error = result.getErrorMessage();
            } else {
                error.clear();
                for (auto& item : decoded) {
                    std::erase_if(cache, [&](const auto& entry) { return entry.frame == item.frame; });
                    cache.push_back(std::move(item));
                    if (cache.size() > cacheSize)
                        cache.pop_front();
                }
            }
            owner.triggerAsyncUpdate();
        }
    }
};

PicturePreview::PicturePreview() : worker(std::make_unique<Worker>(*this))
{
    setTitle("Picture preview");
    setOpaque(true);
}

PicturePreview::~PicturePreview()
{
    worker.reset();
    cancelPendingUpdate();
}

void PicturePreview::inspect(const File& file, ProbeCallback callback)
{
    std::lock_guard lock(worker->mutex);
    worker->cancelTask.store(true);
    worker->probe = Worker::Probe{file, std::move(callback)};
    worker->dirty = true;
    worker->ready.notify_one();
}

void PicturePreview::setSource(std::shared_ptr<const PictureSource> source)
{
    std::lock_guard lock(worker->mutex);
    if (worker->source == source)
        return;
    worker->source = std::move(source);
    worker->cache.clear();
    worker->error.clear();
    worker->failed.reset();
    worker->desired.reset();
    if (!worker->inspecting)
        worker->cancelTask.store(true);
    wantedFrame.reset();
    presentedFrame.reset();
    image = {};
    error.clear();
    repaint();
}

void PicturePreview::showFrame(std::optional<Frame> frame, bool playing, bool discontinuity)
{
    {
        std::lock_guard lock(worker->mutex);
        if (discontinuity && worker->desired != frame && worker->source) {
            // Completed frames from this clip remain reusable. An in-flight batch
            // for a previous seek is cancelled before it can display anything.
            if (!worker->inspecting)
                worker->cancelTask.store(true);
            worker->failed.reset();
            worker->error.clear();
        }
        if (frame != worker->desired || playing != worker->playing || discontinuity) {
            worker->desired = frame;
            worker->playing = playing;
            worker->dirty = true;
            worker->ready.notify_one();
        }
    }
    if (discontinuity || !frame || (wantedFrame && *frame < *wantedFrame)) {
        image = {};
        presentedFrame.reset();
    }
    wantedFrame = frame;
    handleAsyncUpdate();
}

void PicturePreview::handleAsyncUpdate()
{
    std::lock_guard lock(worker->mutex);
    error = wantedFrame == worker->failed ? worker->error : String{};
    if (wantedFrame)
        if (auto next = worker->lookup(*wantedFrame); next.isValid()) {
            image = std::move(next);
            presentedFrame = wantedFrame;
        }
    repaint();
}

void PicturePreview::setMessage(String text)
{
    message = std::move(text);
    repaint();
}

void PicturePreview::paint(Graphics& g)
{
    g.fillAll(Colour(0xff0b0f15));
    if (image.isValid()) {
        g.drawImageWithin(image, 0, 0, getWidth(), getHeight(), RectanglePlacement::centred);
    } else {
        g.setFont(ui::font(13));
        g.setColour(error.isEmpty() ? ui::muted : ui::amber);
        g.drawFittedText(error.isNotEmpty() ? error : message, getLocalBounds().reduced(12),
                         Justification::centred, 4);
    }
}

} // namespace daw
