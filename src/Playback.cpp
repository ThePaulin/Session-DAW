#include "Playback.h"
#include "MixAudio.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

namespace daw {
namespace {
using Frame = std::int64_t;
using Bytes = std::array<std::uint8_t, 3>;
constexpr int noteOff = 0x80, noteOn = 0x90, control = 0xb0;
constexpr std::size_t checkpointInterval = 128;
constexpr std::array pedalNumbers{64, 66, 69};

int pedalIndex(int number)
{
    const auto found = std::ranges::find(pedalNumbers, number);
    return found == pedalNumbers.end() ? -1 : static_cast<int>(found - pedalNumbers.begin());
}

struct Message {
    Frame frame{};
    Bytes bytes{};
    bool operator==(const Message&) const = default;
};

struct ChaseState {
    std::array<int, 128> controls, held{}, sustained{};
    ChaseState(int expression, int modulation)
    {
        controls.fill(-1);
        controls[1] = modulation;
        controls[11] = expression;
        controls[64] = 0;
        controls[66] = 0;
        controls[69] = 0;
    }

    void apply(Bytes bytes, const std::array<int, 128>& defaults)
    {
        const auto [status, key, value] = bytes;
        switch (status & 0xf0) {
            case noteOn:
                held[key] = value;
                sustained[key] = 0;
                break;
            case noteOff:
                sustained[key] = controls[64] >= 64 ? held[key] : 0;
                held[key] = 0;
                break;
            case control:
                if (key <= 119)
                    controls[key] = value;
                if ((key == 64 && value < 64) || key == 121 || key == 120)
                    sustained.fill(0);
                if (key == 123) {
                    if (controls[64] >= 64)
                        for (std::size_t pitch = 0; pitch < held.size(); ++pitch)
                            if (held[pitch] != 0)
                                sustained[pitch] = held[pitch];
                    held.fill(0);
                }
                if (key == 120)
                    held.fill(0);
                if (key == 121) {
                    const auto bank = controls[0], bankLSB = controls[32];
                    controls = defaults;
                    controls[0] = bank;
                    controls[32] = bankLSB;
                    controls[1] = 0;
                    controls[11] = 127;
                }
                break;
            default: break;
        }
    }
};

struct Score {
    std::vector<Message> events;
    std::vector<ChaseState> checkpoints;
    std::array<int, 128> defaults{};
    int channel{}, expression{}, modulation{};
    std::size_t midiBytes{};
};

Score compile(const Session& session, const TimeMap& timing, Route route, const Patch& patch, AudioSetup setup)
{
    struct Event { Frame frame; int type, key, value; Id id; };
    std::vector<Event> sorted;
    for (const auto& region : session.regions) {
        if (region.track != route.track)
            continue;
        for (const auto& point : region.controllers)
            if (point.tick < region.length)
                sorted.push_back({timing.sampleAt(region.start + point.tick, setup.rate),
                                  control, point.number, point.value, point.id});
        for (const auto& note : region.notes) {
            if (note.articulation != route.articulation || note.start >= region.length)
                continue;
            const auto start = timing.sampleAt(region.start + note.start, setup.rate);
            const auto end = timing.sampleAt(region.start + std::min(note.start + note.length, region.length), setup.rate);
            sorted.push_back({start, noteOn, note.pitch, note.velocity, note.id});
            sorted.push_back({std::max(start + 1, end), noteOff, note.pitch, 0, note.id});
        }
    }
    auto order = [](int type) { return type == control ? 0 : type == noteOff ? 1 : 2; };
    std::ranges::sort(sorted, [&](const Event& a, const Event& b) {
        return std::tuple(a.frame, order(a.type), a.id) < std::tuple(b.frame, order(b.type), b.id);
    });
    Score result;
    result.channel = patch.channel - 1;
    result.expression = patch.expression;
    result.modulation = patch.modulation;
    std::array<int, 128> outstanding{};
    ChaseState state(patch.expression, patch.modulation);
    for (const auto& event : sorted)
        if (event.type == control && event.key < 120 && state.controls[event.key] < 0)
            state.controls[event.key] = event.key == 7 ? 100 : event.key == 10 ? 64 : 0;
    result.defaults = state.controls;
    std::size_t first = 0, maxPerBlock = 0;
    for (const auto& event : sorted) {
        if (event.type == noteOn && outstanding[event.key]++ > 0)
            continue;
        if (event.type == noteOff && --outstanding[event.key] != 0)
            continue;
        if (result.events.size() % checkpointInterval == 0)
            result.checkpoints.push_back(state);
        const Bytes bytes{static_cast<std::uint8_t>(event.type + result.channel),
                          static_cast<std::uint8_t>(event.key), static_cast<std::uint8_t>(event.value)};
        result.events.push_back({event.frame, bytes});
        state.apply(bytes, result.defaults);
        while (event.frame - result.events[first].frame >= setup.block)
            ++first;
        maxPerBlock = std::max(maxPerBlock, result.events.size() - first);
    }
    if (result.events.size() % checkpointInterval == 0)
        result.checkpoints.push_back(state);
    result.midiBytes = (maxPerBlock + 560) * 16;
    return result;
}

struct LaneRender {
    Route key;
    std::shared_ptr<PluginVoice> voice;
    std::shared_ptr<const Score> score;
    juce::MidiBuffer midi;
    std::size_t next{};
    std::size_t mixInput{};
    int monitorTail{};
    bool running{}, rebuild{true}, retryFlush{}, liveInitialized{};
    ChaseState sent{127, 0};
    ChaseState live{127, 0};
    std::array<int, 128> liveCount{}, sequenced{};
    std::array<int, 3> sequencedPedals{};

    void send(int status, int keyNumber, int value, int offset = 0)
    {
        const Bytes bytes{static_cast<std::uint8_t>(status + score->channel),
                          static_cast<std::uint8_t>(keyNumber), static_cast<std::uint8_t>(value)};
        midi.addEvent(bytes.data(), 3, offset);
    }

    void silence()
    {
        send(control, 64, 0);
        send(control, 66, 0);
        send(control, 69, 0);
        for (int pitch = 0; pitch < 128; ++pitch)
            if (sent.held[pitch] != 0 || sent.sustained[pitch] != 0)
                send(noteOff, pitch, 0);
        send(control, 123, 0);
        send(control, 120, 0);
        running = false;
    }

    bool hasLiveNotes() const
    {
        return std::ranges::any_of(live.held, [](int v) { return v != 0; })
            || std::ranges::any_of(live.sustained, [](int v) { return v != 0; })
            || live.controls[64] >= 64 || live.controls[66] >= 64 || live.controls[69] >= 64;
    }

    int combinedPedal(int keyNumber, int value, bool liveChange) const
    {
        const auto index = pedalIndex(keyNumber);
        if (index < 0)
            return value;
        const auto other = liveChange ? sequencedPedals[index] : live.controls[keyNumber];
        return other >= 64 ? std::max(value, other) : value;
    }

    void restoreLive(bool transportPlaying)
    {
        if (transportPlaying && !hasLiveNotes())
            return;
        for (int cc = 0; cc < 120; ++cc)
            if (live.controls[cc] >= 0)
                send(control, cc, combinedPedal(cc, live.controls[cc], true));
        for (int keyNumber = 0; keyNumber < 128; ++keyNumber) {
            if (sequenced[keyNumber] != 0)
                continue;
            if (live.held[keyNumber] != 0)
                send(noteOn, keyNumber, live.held[keyNumber]);
            else if (live.sustained[keyNumber] != 0) {
                send(noteOn, keyNumber, live.sustained[keyNumber]);
                send(noteOff, keyNumber, 0);
            }
        }
    }

    void applyLive(MidiEventType type, int keyNumber, int value)
    {
        if (type == MidiEventType::control) {
            live.apply({control, static_cast<std::uint8_t>(keyNumber), static_cast<std::uint8_t>(value)}, score->defaults);
            send(control, keyNumber, combinedPedal(keyNumber, value, true));
        } else if (type == MidiEventType::noteOn) {
            if (!running && !liveInitialized) {
                if (live.controls[1] < 0)
                    send(control, 1, score->modulation);
                if (live.controls[11] < 0)
                    send(control, 11, score->expression);
                liveInitialized = true;
            }
            if (liveCount[keyNumber]++ == 0) {
                live.apply({noteOn, static_cast<std::uint8_t>(keyNumber), static_cast<std::uint8_t>(value)}, score->defaults);
                if (sequenced[keyNumber] == 0)
                    send(noteOn, keyNumber, value);
            }
        } else if (liveCount[keyNumber] > 0 && --liveCount[keyNumber] == 0) {
            live.apply({noteOff, static_cast<std::uint8_t>(keyNumber), 0}, score->defaults);
            if (sequenced[keyNumber] == 0)
                send(noteOff, keyNumber, 0);
        }
    }

    void playEvent(const Message& event, int offset)
    {
        const auto [status, keyNumber, value] = event.bytes;
        switch (status & 0xf0) {
            case noteOn:
                sequenced[keyNumber] = value;
                if (liveCount[keyNumber] != 0)
                    return;
                break;
            case noteOff:
                sequenced[keyNumber] = 0;
                if (liveCount[keyNumber] != 0)
                    return;
                break;
            case control:
                if (const auto index = pedalIndex(keyNumber); index >= 0) {
                    sequencedPedals[index] = value;
                    send(control, keyNumber, combinedPedal(keyNumber, value, false), offset);
                    return;
                }
                if (keyNumber == 120 || keyNumber == 123)
                    sequenced.fill(0);
                break;
            default: break;
        }
        midi.addEvent(event.bytes.data(), 3, offset);
    }

    void chase(Frame frame)
    {
        const auto first = std::ranges::lower_bound(score->events, frame, {}, &Message::frame);
        next = static_cast<std::size_t>(first - score->events.begin());
        const auto index = next / checkpointInterval;
        auto state = score->checkpoints[index];
        for (auto i = index * checkpointInterval; i < next; ++i)
            state.apply(score->events[i].bytes, score->defaults);
        // Banks precede other controller values. Sustain precedes chased note releases.
        if (state.controls[0] >= 0)
            send(control, 0, state.controls[0]);
        if (state.controls[32] >= 0)
            send(control, 32, state.controls[32]);
        for (int cc = 1; cc < 120; ++cc)
            if (cc != 32 && state.controls[cc] >= 0)
                send(control, cc, state.controls[cc]);
        for (int pitch = 0; pitch < 128; ++pitch) {
            if (state.held[pitch] != 0)
                send(noteOn, pitch, state.held[pitch]);
            else if (state.sustained[pitch] != 0) {
                send(noteOn, pitch, state.sustained[pitch]);
                send(noteOff, pitch, 0);
            }
        }
        sequenced = state.held;
        for (std::size_t i = 0; i < pedalNumbers.size(); ++i)
            sequencedPedals[i] = state.controls[pedalNumbers[i]];
        running = true;
    }

    void process(MixRender* mix, int frames)
    {
        voice->audio.setSize(voice->audio.getNumChannels(), frames, false, false, true);
        voice->audio.clear();
        // Device processing never waits for the UI to finish a plug-in state operation.
        const juce::ScopedTryLock lock(voice->plugin->getCallbackLock());
        if (lock.isLocked()) {
            for (const auto event : midi)
                if (event.numBytes == 3)
                    sent.apply({event.data[0], event.data[1], event.data[2]}, score->defaults);
            voice->plugin->processBlock(voice->audio, midi);
            retryFlush = false;
            if (mix && voice->outputs > 0)
                mix->sum(mixInput, voice->audio, voice->outputs, frames);
        } else {
            retryFlush = true;
            running = false;
            if (mix)
                mix->silence(mixInput, frames);
        }
        midi.clear();
    }
};

} // namespace

struct Playback::Plan {
    AudioSetup setup;
    std::vector<LaneRender> routes;
    std::shared_ptr<MixRender> mix;
    Plan* retiredNext{};
};

PluginVoice::PluginVoice(std::unique_ptr<juce::AudioPluginInstance> instance, AudioSetup setup)
    : plugin(std::move(instance))
{
    for (int bus = 1; bus < plugin->getBusCount(false); ++bus)
        plugin->getBus(false, bus)->enable(false);
    outputs = plugin->getMainBusNumOutputChannels();
    audio.setSize(std::max({1, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()}), setup.block);
    plugin->setRateAndBufferSizeDetails(setup.rate, setup.block);
    plugin->addListener(this);
    plugin->prepareToPlay(setup.rate, setup.block);
    latencySamples.store(plugin->getLatencySamples());
}

PluginVoice::~PluginVoice()
{
    plugin->removeListener(this);
    plugin->releaseResources();
}

void PluginVoice::audioProcessorChanged(juce::AudioProcessor* processor, const ChangeDetails& changed)
{
    if (changed.latencyChanged)
        latencySamples.store(processor->getLatencySamples(), std::memory_order_relaxed);
}

Playback::Playback() = default;

Playback::~Playback()
{
    delete pending.exchange(nullptr);
    delete active;
    collect();
}

void Playback::collect()
{
    auto* plan = retired.exchange(nullptr);
    while (plan != nullptr) {
        auto* next = plan->retiredNext;
        delete plan;
        plan = next;
    }
}

void Playback::prepare(const Session& session, const TimeMap& timing, const Voices& voices, AudioSetup setup,
                       const EffectHost* effects, std::shared_ptr<const RoomTone> tone)
{
    collect();
    auto plan = std::make_unique<Plan>();
    plan->setup = setup;
    plan->mix = std::make_shared<MixRender>(session, voices, effects, std::move(tone), setup,
                                           reference ? reference->mix.get() : nullptr);
    for (const auto& [route, voice] : voices) {
        const auto* track = session.track(route.track);
        const auto* patch = track ? patchFor(*track, route.articulation) : nullptr;
        if (patch == nullptr)
            continue;
        auto compiled = compile(session, timing, route, *patch, setup);
        std::shared_ptr<const Score> score;
        if (reference && reference->setup == setup) {
            const auto previous = std::ranges::find(reference->routes, route, &LaneRender::key);
            if (previous != reference->routes.end() && previous->score->events == compiled.events
                && previous->score->channel == compiled.channel && previous->score->expression == compiled.expression
                && previous->score->modulation == compiled.modulation)
                score = previous->score;
        }
        if (!score)
            score = std::make_shared<Score>(std::move(compiled));
        auto& lane = plan->routes.emplace_back(route, voice, std::move(score));
        lane.mixInput = plan->mix->input(route);
        lane.live.controls.fill(-1);
        lane.midi.ensureSize(lane.score->midiBytes + liveCapacity * 16);
    }
    reference = std::make_unique<Plan>();
    reference->setup = setup;
    reference->mix = plan->mix;
    for (const auto& lane : plan->routes)
        reference->routes.emplace_back(lane.key, nullptr, lane.score);
    delete pending.exchange(plan.release());
}

void Playback::newMixerCue() { reference.reset(); }

StereoPeak Playback::peak(const MixTarget& target) const
{
    return reference ? reference->mix->peak(target) : StereoPeak{};
}

int Playback::latency() const { return reference ? reference->mix->latency() : 0; }

void Playback::setTransport(double position, bool newPlaying, TimeLoop newLoop)
{
    change.fetch_add(1);
    requestedSeconds.store(position);
    requestedPlaying.store(newPlaying);
    requestedLoopIn.store(newLoop.in);
    requestedLoopOut.store(newLoop.out);
    change.fetch_add(1);
}

bool Playback::monitor(const MidiDelivery& event)
{
    const auto scope = liveQueue.write(1);
    if (scope.blockSize1 == 0) {
        resetMonitor();
        return false;
    }
    liveMessages[scope.startIndex1] = {{event.track, event.articulation}, event.type, event.key, event.value, ++liveSerial};
    return true;
}

void Playback::resetMonitor() { flushThrough.store(liveSerial); }

int Playback::render(float* const* output, int channels, int frames, double rate) noexcept
{
    const juce::ScopedNoDenormals noDenormals;
    for (int channel = 0; channel < channels; ++channel)
        if (output[channel] != nullptr)
            juce::FloatVectorOperations::clear(output[channel], frames);

    const auto sequence = change.load();
    bool locate = rate != renderRate;
    if (locate) {
        renderRate = rate;
        cursor = audibleCursor = std::llround(seconds * rate);
    }
    if (sequence != appliedChange && sequence % 2 == 0) {
        const auto position = requestedSeconds.load();
        const auto shouldPlay = requestedPlaying.load();
        const TimeLoop bounds{requestedLoopIn.load(), requestedLoopOut.load()};
        if (change.load() == sequence) {
            seconds = position;
            cursor = audibleCursor = std::llround(seconds * rate);
            playing = shouldPlay;
            loop = bounds;
            appliedChange = sequence;
            locate = true;
        }
    }

    // Acquire the queued batch before the plan. A newly published route is then
    // visible by the time its first live event reaches this callback.
    const auto liveBatch = liveQueue.read(liveQueue.getNumReady());
    const auto discard = flushThrough.load();
    const bool resetLive = discard != flushedThrough;
    if (auto* next = pending.exchange(nullptr)) {
        const auto changedLatency = active == nullptr || active->mix->latency() != next->mix->latency();
        if (active != nullptr) {
            for (auto& old : active->routes) {
                const auto incoming = std::ranges::lower_bound(next->routes, old.key, {}, &LaneRender::key);
                const bool sameVoice = incoming != next->routes.end()
                    && incoming->key == old.key && incoming->voice == old.voice;
                if (sameVoice && incoming->score->channel == old.score->channel) {
                    incoming->sent = old.sent;
                    incoming->running = old.running;
                    incoming->retryFlush = old.retryFlush;
                    incoming->live = old.live;
                    incoming->liveInitialized = old.liveInitialized;
                    incoming->monitorTail = old.monitorTail;
                    incoming->liveCount = old.liveCount;
                    incoming->sequenced = old.sequenced;
                    incoming->sequencedPedals = old.sequencedPedals;
                    if (incoming->score == old.score) {
                        incoming->next = old.next;
                        incoming->rebuild = old.rebuild;
                    }
                } else if (old.running || old.retryFlush || old.hasLiveNotes()) {
                    old.silence();
                    old.process(nullptr, std::min(frames, active->setup.block));
                }
            }
            auto* head = retired.load();
            do {
                active->retiredNext = head;
            } while (!retired.compare_exchange_weak(head, active));
        }
        active = next;
        if (playing && changedLatency) {
            locate = true;
            cursor = audibleCursor;
        }
    }

    if (active == nullptr || active->setup.rate != rate) {
        if (playing) {
            seconds = loop.wrap(seconds + frames / rate);
            cursor = audibleCursor = std::llround(seconds * rate);
        }
        return frames;
    }
    flushedThrough = discard;
    if (locate) {
        active->mix->locate();
        warmup = playing ? active->mix->latency() : 0;
    }

    const auto loopIn = std::llround(loop.in * rate);
    const auto loopOut = std::llround(loop.out * rate);
    int held = 0;
    for (int offset = 0; offset < frames;) {
        int count = std::min(active->setup.block, frames - offset);
        if (playing && loopOut > loopIn) {
            if (cursor >= loopOut) {
                cursor = loopIn + (cursor - loopOut) % (loopOut - loopIn);
                locate = true;
            }
            count = static_cast<int>(std::min<std::int64_t>(count, loopOut - cursor));
        }
        std::array<float*, 64> outputs{};
        const auto usedChannels = std::min(channels, static_cast<int>(outputs.size()));
        for (int channel = 0; channel < usedChannels; ++channel)
            if (output[channel] != nullptr)
                outputs[channel] = output[channel] + offset;
        for (auto& lane : active->routes) {
            const bool reset = resetLive && offset == 0;
            if (reset || lane.retryFlush || (playing && (locate || !lane.running || lane.rebuild))
                || (!playing && lane.running)) {
                if (lane.running || lane.retryFlush || lane.hasLiveNotes()) {
                    // VST3 groups controllers by parameter. Flush before chasing
                    // so a pedal release reaches the instrument on its own.
                    lane.silence();
                    lane.process(nullptr, 1);
                }
                lane.sequenced.fill(0);
                lane.sequencedPedals.fill(0);
                if (reset) {
                    lane.live = ChaseState{127, 0};
                    lane.live.controls.fill(-1);
                    lane.liveCount.fill(0);
                    lane.liveInitialized = false;
                }
                if (playing)
                    lane.chase(cursor);
                lane.restoreLive(playing);
                lane.rebuild = false;
            }
        }
        if (offset == 0)
            liveBatch.forEach([&](int index) {
                const auto& item = liveMessages[index];
                if (item.serial <= discard)
                    return;
                auto lane = std::ranges::lower_bound(active->routes, item.route, {}, &LaneRender::key);
                if (lane != active->routes.end() && lane->key == item.route)
                    lane->applyLive(item.type, item.key, item.value);
            });
        active->mix->begin(count);
        for (auto& lane : active->routes) {
            if (playing)
                while (lane.next < lane.score->events.size() && lane.score->events[lane.next].frame < cursor + count) {
                    const auto& event = lane.score->events[lane.next++];
                    lane.playEvent(event, static_cast<int>(event.frame - cursor));
                }
            if (playing || !lane.midi.isEmpty() || lane.monitorTail > 0) {
                if (!lane.midi.isEmpty() || lane.hasLiveNotes())
                    lane.monitorTail = static_cast<int>(rate * 4);
                else
                    lane.monitorTail -= count;
                lane.process(active->mix.get(), count);
            } else
                active->mix->silence(lane.mixInput, count);
        }
        active->mix->finish(outputs.data(), usedChannels, count, playing);
        if (playing) {
            const auto settling = std::min(warmup, count);
            for (int channel = 0; channel < usedChannels; ++channel)
                if (outputs[channel] && settling)
                    juce::FloatVectorOperations::clear(outputs[channel], settling);
            warmup -= settling;
            held += settling;
            cursor += count;
            audibleCursor += count - settling;
            if (loopOut > loopIn && audibleCursor >= loopOut)
                audibleCursor = loopIn + (audibleCursor - loopOut) % (loopOut - loopIn);
            seconds = audibleCursor / rate;
        }
        locate = false;
        offset += count;
    }
    return frames - held;
}

} // namespace daw
