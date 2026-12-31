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

#if JUCE_MAC
 #include "PictureMac.h"
 #include <crt_externs.h>
 #include <cerrno>
 #include <fcntl.h>
 #include <pthread.h>
 #include <signal.h>
 #include <spawn.h>
 #include <sys/wait.h>
#endif

namespace daw {
using namespace juce;
using namespace std::chrono_literals;

namespace {
constexpr int previewWidth = 480, previewHeight = 270;
constexpr int frameBytes = previewWidth * previewHeight * 4;
#if JUCE_BIG_ENDIAN
constexpr auto pixelFormat = "argb";
#else
constexpr auto pixelFormat = "bgra";
#endif
constexpr Frame batchSize = 10, reserveFrames = 5;
constexpr std::size_t cacheSize = 28;
constexpr Frame maxThumbnails = 8;
constexpr int thumbnailWidth = 96, thumbnailHeight = 54;

StringArray command()
{
    return {ffmpegExecutable(), "-hide_banner", "-loglevel", "error", "-nostdin", "-y"};
}

Result run(const StringArray& args, std::chrono::steady_clock::duration timeout, const std::atomic_bool* cancel)
{
    const auto launchError = "FFmpeg could not start. Reinstall Session DAW or set SESSION_DAW_FFMPEG to a compatible executable.";
    const auto checkStop = [&] { return cancel && cancel->load(); };
    const auto stopError = [&] { return Result::fail(checkStop() ? "Picture operation cancelled." : "FFmpeg timed out."); };
    const auto childError = "FFmpeg could not read the picture. Check the file and the FFmpeg installation.";
    const auto deadline = std::chrono::steady_clock::now() + timeout;
#if JUCE_MAC
    // Start FFmpeg without forking the JUCE process and its audio/GUI threads.
    posix_spawn_file_actions_t actions{};
    if (posix_spawn_file_actions_init(&actions) != 0)
        return Result::fail(launchError);
    std::vector<char*> arguments;
    arguments.reserve(static_cast<std::size_t>(args.size()) + 1);
    for (const auto& arg : args)
        arguments.push_back(const_cast<char*>(arg.toRawUTF8()));
    arguments.push_back(nullptr);
    pid_t child{};
    const auto launch = posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0) == 0
        && posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0) == 0
        && posix_spawn_file_actions_adddup2(&actions, 1, 2) == 0
        && posix_spawnp(&child, arguments.front(), &actions, nullptr, arguments.data(), *_NSGetEnviron()) == 0;
    posix_spawn_file_actions_destroy(&actions);
    if (!launch)
        return Result::fail(launchError);

    int state{};
    for (;;) {
        const auto status = waitpid(child, &state, WNOHANG);
        if (status == child)
            return WIFEXITED(state) && WEXITSTATUS(state) == 0 ? Result::ok() : Result::fail(childError);
        if (status == -1 && errno != EINTR)
            return Result::fail(childError);
        if (checkStop() || std::chrono::steady_clock::now() >= deadline) {
            kill(child, SIGKILL);
            while (waitpid(child, &state, 0) == -1 && errno == EINTR) {}
            return stopError();
        }
        std::this_thread::sleep_for(1ms);
    }
#else
    ChildProcess process;
    if (!process.start(args, 0))
        return Result::fail(launchError);
    while (process.isRunning()) {
        if (checkStop() || std::chrono::steady_clock::now() >= deadline) {
            process.kill();
            process.waitForProcessToFinish(2000);
            return stopError();
        }
        std::this_thread::sleep_for(1ms);
    }
    return process.getExitCode() == 0 ? Result::ok() : Result::fail(childError);
#endif
}

struct Decoded { Frame frame; Image image; bool native{}; };

Result decode(const PictureSource& source, Frame from, Frame count, std::vector<Decoded>& output,
              const std::atomic_bool* cancel)
{
    const auto first = source.timestamps[static_cast<std::size_t>(from)];
    const auto last = source.timestamps[static_cast<std::size_t>(from + count - 1)];
    TemporaryFile raw(".preview");
    auto args = command();
    args.addArray({"-xerror", "-copyts", "-threads", "2", "-filter_threads", "1", "-protocol_whitelist", "file,pipe"});
    args.addArray({"-probesize", "65536", "-analyzeduration", "100000"});
    const auto tickSeconds = static_cast<double>(source.timebaseNumerator) / source.timebaseDenominator;
    const auto time = static_cast<double>(first) * tickSeconds;
    const auto lead = source.reorderLead * tickSeconds + source.picture.rate.seconds(1);
    const auto seek = std::max(0.0, time - lead);
    const bool seekable = seek > 0 && source.picture.rate.seconds(from) > lead;
    auto withSeek = [&](double timestamp) {
        auto invocation = args;
        if (timestamp > 0)
            invocation.addArray({"-noaccurate_seek", "-seek_timestamp", "1", "-ss", String(timestamp, 6)});
        return invocation;
    };
    const StringArray filters{"-i", asText(source.picture.path), "-map", "0:V:0", "-vf",
        "select=between(pts\\," + String(first) + "\\," + String(last)
            + "),scale=w='if(gt(dar,16/9),480,max(2,trunc(270*dar/2)*2))':"
            "h='if(gt(dar,16/9),max(2,trunc(480/dar/2)*2),270)':flags=bilinear,"
            "setsar=1,pad=480:270:(ow-iw)/2:(oh-ih)/2",
        "-an", "-sn", "-dn", "-fps_mode", "passthrough", "-frames:v", String(count),
        "-threads:v", "1", "-pix_fmt", pixelFormat, "-f", "rawvideo", raw.getFile().getFullPathName()};
    const auto read = [&](double timestamp) {
        auto invocation = withSeek(timestamp);
        invocation.addArray(filters);
        return run(invocation, 5s, cancel);
    };
    auto result = read(seekable ? seek : 0.0);
    // On malformed edit lists, retry from further back when the demuxer
    // does not make the first requested presentation timestamp available.
    if (seekable && (!cancel || !cancel->load()) && result.wasOk() && raw.getFile().getSize() != count * frameBytes)
        result = read(source.picture.rate.seconds(from) > 1.0 ? std::max(0.0, time - 1.0) : 0.0);
    if (result.failed())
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
        for (int y = 0; y < previewHeight; ++y)
            std::memcpy(bitmap.getLinePointer(y), pixels.data() + y * previewWidth * 4, previewWidth * 4);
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

    const auto executable = File::getSpecialLocation(File::currentExecutableFile);
#if JUCE_MAC
    const auto bundled = executable.getParentDirectory().getSiblingFile("Helpers").getChildFile("ffmpeg");
#elif JUCE_WINDOWS
    const auto bundled = executable.getSiblingFile("Tools").getChildFile("ffmpeg.exe");
#else
    const File bundled;
#endif
    if (bundled.existsAsFile())
        return bundled.getFullPathName();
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
    std::int64_t shortest = 0, longest = 0, reorderLead = 0;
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
            const auto dts = parts[1].trim();
            const auto pts = parts[2].trim();
            const auto duration = parts[3].trim();
            if (parts.size() < 6 || pts.isEmpty() || !pts.containsOnly("-0123456789")
                || !duration.containsOnly("0123456789") || timestamps.size() >= 2592000)
                return Result::fail("Picture timestamps are missing or exceed the supported timecode day.");
            const auto value = pts.getLargeIntValue();
            if (value < -1000000000000LL || value > 1000000000000LL)
                return Result::fail("Picture timestamps exceed the supported range.");
            timestamps.push_back(value);
            const auto decoding = dts.getLargeIntValue();
            if (dts.isNotEmpty() && dts.containsOnly("-0123456789")
                && decoding >= -1000000000000LL && decoding <= 1000000000000LL)
                reorderLead = std::max(reorderLead, value - decoding);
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
    PictureSource candidate{std::move(picture), timebaseNumerator, timebaseDenominator, std::move(timestamps), reorderLead};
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
    std::vector<PictureThumbnail> thumbnails;
    Frame thumbnailIndex{};
    std::optional<Frame> failed;
    String error;
    bool playing{}, dirty{}, inspecting{}, makingThumbnail{}, closing{};
    std::atomic_bool cancelTask{};
    std::thread thread;

    const Decoded* lookup(Frame index) const
    {
        const auto item = std::ranges::find(cache, index, &Decoded::frame);
        return item == cache.end() ? nullptr : &*item;
    }

    std::optional<Frame> nextPreview() const
    {
        if (!desired || failed == desired)
            return {};
        auto first = *desired;
        if (playing)
            while (first < source->picture.frames && first <= *desired + reserveFrames && lookup(first))
                ++first;
        if (first >= source->picture.frames || first == failed || first > *desired + reserveFrames || lookup(first))
            return {};
        return first;
    }

    void work()
    {
#if JUCE_MAC
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
        MacPictureDecoder nativeDecoder;
#endif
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
            if (!source)
                continue;
            const auto preview = nextPreview();
            const auto total = std::min(source->picture.frames, maxThumbnails);
            // Fill the filmstrip between preview requests, one bounded sample at a time.
            const bool thumbnail = !preview && !playing && thumbnailIndex < total;
            if (!preview && !thumbnail)
                continue;
            const auto first = preview ? *preview : source->picture.frames * (2 * thumbnailIndex + 1) / (2 * total);
            const auto count = std::min(playing ? batchSize : Frame{1}, source->picture.frames - first);
            auto clip = source;
            makingThumbnail = thumbnail;
            Image sampled;
            if (thumbnail)
                if (const auto* cached = lookup(first))
                    sampled = cached->image;
            lock.unlock();
            std::vector<Decoded> decoded;
#if JUCE_MAC
            std::vector<Image> nativeFrames;
            if (!sampled.isValid() && nativeDecoder.decode(clip, first, count, nativeFrames, cancelTask))
                for (auto& frame : nativeFrames)
                    decoded.push_back({first + static_cast<Frame>(decoded.size()), std::move(frame), true});
#endif
            const auto result = !sampled.isValid() && decoded.empty() && !cancelTask.load()
                ? decode(*clip, first, count, decoded, &cancelTask) : Result::ok();
            if (thumbnail) {
                if (!sampled.isValid() && !decoded.empty())
                    sampled = decoded.front().image;
                if (sampled.isValid())
                    sampled = sampled.rescaled(thumbnailWidth, thumbnailHeight);
            }
            lock.lock();
            makingThumbnail = false;
            if (closing || cancelTask.load() || source != clip)
                continue;
            if (thumbnail) {
                ++thumbnailIndex;
                if (sampled.isValid()) {
                    thumbnails.push_back({first, std::move(sampled)});
                    owner.triggerAsyncUpdate();
                }
                dirty = true;
                continue;
            }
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
            if (!playing)
                dirty = true;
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
    {
        std::lock_guard lock(worker->mutex);
        if (worker->source == source)
            return;
        worker->source = std::move(source);
        worker->cache.clear();
        worker->thumbnails.clear();
        worker->thumbnailIndex = 0;
        worker->error.clear();
        worker->failed.reset();
        worker->desired.reset();
        if (!worker->inspecting)
            worker->cancelTask.store(true);
    }
    wantedFrame.reset();
    presentedFrame.reset();
    image = {};
    nativeFrame = false;
    error.clear();
    publishedThumbnails = 0;
    if (thumbnailsChanged)
        thumbnailsChanged({});
    repaint();
}

void PicturePreview::showFrame(std::optional<Frame> frame, bool playing, bool discontinuity)
{
    {
        std::lock_guard lock(worker->mutex);
        if (worker->makingThumbnail && (frame != worker->desired || playing))
            worker->cancelTask.store(true);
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
        nativeFrame = false;
        presentedFrame.reset();
    }
    wantedFrame = frame;
    handleAsyncUpdate();
}

void PicturePreview::handleAsyncUpdate()
{
    std::vector<PictureThumbnail> updated;
    {
        std::lock_guard lock(worker->mutex);
        error = wantedFrame == worker->failed ? worker->error : String{};
        if (wantedFrame)
            if (const auto* next = worker->lookup(*wantedFrame)) {
                image = next->image;
                nativeFrame = next->native;
                if (presentedFrame != wantedFrame)
                    presentedAt = std::chrono::steady_clock::now();
                presentedFrame = wantedFrame;
            }
        if (publishedThumbnails != worker->thumbnails.size()) {
            publishedThumbnails = worker->thumbnails.size();
            updated = worker->thumbnails;
        }
    }
    if (!updated.empty() && thumbnailsChanged)
        thumbnailsChanged(updated);
    repaint();
}

void PicturePreview::setMessage(String text)
{
    message = std::move(text);
    repaint();
}

void PicturePreview::paint(Graphics& g)
{
    g.fillAll(ui::background);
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
