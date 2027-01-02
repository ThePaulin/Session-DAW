#include "MixAudio.h"
#include "Project.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace daw {
using namespace juce;

std::shared_ptr<const RoomTone> readRoomTone(const File& file, String& error)
{
    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader || reader->numChannels == 0 || reader->sampleRate <= 0) {
        error = "Choose a readable WAV, AIFF or FLAC file.";
        return {};
    }
    if (reader->lengthInSamples < 2 || reader->lengthInSamples > 120 * reader->sampleRate
        || reader->lengthInSamples > 12000000) {
        error = "Room tone must be at most two minutes and 12 million sample frames.";
        return {};
    }
    auto tone = std::make_shared<RoomTone>();
    tone->rate = reader->sampleRate;
    const auto length = static_cast<int>(reader->lengthInSamples);
    tone->samples.setSize(std::min(2u, reader->numChannels), length);
    if (!reader->read(&tone->samples, 0, length, 0, true, true)) {
        error = "The room-tone file could not be decoded.";
        return {};
    }
    error.clear();
    return tone;
}

EffectVoice::EffectVoice(std::unique_ptr<AudioPluginInstance> instance, AudioSetup setup) : plugin(std::move(instance))
{
    for (const bool input : {true, false})
        for (int bus = 1; bus < plugin->getBusCount(input); ++bus)
            plugin->getBus(input, bus)->enable(false);
    if (plugin->getBusCount(true) > 0 && plugin->getBusCount(false) > 0) {
        auto layout = plugin->getBusesLayout();
        for (const auto& set : {AudioChannelSet::stereo(), AudioChannelSet::mono()}) {
            layout.inputBuses.set(0, set);
            layout.outputBuses.set(0, set);
            if (plugin->setBusesLayout(layout))
                break;
        }
    }
    inputs = plugin->getMainBusNumInputChannels();
    outputs = plugin->getMainBusNumOutputChannels();
    buffer.setSize(std::max({1, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()}), setup.block);
    midi.ensureSize(4096);
    plugin->addListener(this);
    plugin->setRateAndBufferSizeDetails(setup.rate, setup.block);
    plugin->prepareToPlay(setup.rate, setup.block);
    latencySamples.store(plugin->getLatencySamples());
}

EffectVoice::~EffectVoice()
{
    plugin->removeListener(this);
    plugin->releaseResources();
}

void EffectVoice::audioProcessorChanged(AudioProcessor* processor, const ChangeDetails& changed)
{
    if (changed.latencyChanged)
        latencySamples.store(processor->getLatencySamples(), std::memory_order_relaxed);
}

void EffectHost::reset() { entries.clear(); }

void EffectHost::synchronise(const Session& cue, AudioSetup next)
{
    if (setup != next) {
        reset();
        setup = next;
    }
    std::set<Id> present;
    auto update = [&](const MixChannel& channel) {
        for (const auto& slot : channel.effects) {
            present.insert(slot.id);
            auto& entry = entries[slot.id];
            if (entry.slot.path != slot.path || entry.slot.descriptor != slot.descriptor || entry.slot.state != slot.state)
                entry = Entry{slot};
        }
    };
    for (const auto& track : cue.tracks)
        update(track.mix);
    for (const auto& [name, channel] : cue.mix.sections)
        if (std::ranges::any_of(cue.tracks, [&](const Track& track) { return track.section == name; }))
            update(channel);
    update(cue.mix.room);
    update(cue.mix.master);
    std::erase_if(entries, [&](const auto& item) { return !present.contains(item.first); });
}

bool EffectHost::service()
{
    bool changed = false;
    for (auto& [id, entry] : entries) {
        if (!entry.voice)
            continue;
        const auto latency = entry.voice->latency();
        changed |= std::exchange(entry.latency, latency) != latency;
    }
    const auto next = std::ranges::find_if(entries, [](const auto& item) { return item.second.pending; });
    if (next == entries.end())
        return changed;
    auto& entry = next->second;
    entry.pending = false;
    const auto& slot = entry.slot;
    const auto bundle = localResourceFile({0, 0, ResourceKind::plugin, {}, {}, slot.path});
    PluginDescription description;
    const auto xml = parseXML(asText(slot.descriptor));
    MemoryBlock state;
    if (!bundle.hasFileExtension(".vst3") || !bundle.exists()) {
        entry.detail = "Missing VST3 bundle. Use Locate to relink it.";
    } else if (!xml || !description.loadFromXml(*xml) || description.pluginFormatName != "VST3" || description.isInstrument) {
        entry.detail = "Invalid VST3 audio effect description.";
    } else if (!slot.state.empty() && !state.fromBase64Encoding(asText(slot.state.text()))) {
        entry.detail = "Unreadable plug-in state.";
    } else {
        description.fileOrIdentifier = bundle.getFullPathName();
        auto instance = format.createInstanceFromDescription(description, setup.rate, setup.block, entry.detail);
        if (instance) {
            if (state.getSize() > 0)
                instance->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            auto voice = std::make_shared<EffectVoice>(std::move(instance), setup);
            if (voice->inputs < 1 || voice->inputs > 2 || voice->outputs < 1 || voice->outputs > 2) {
                entry.detail = "The effect needs a mono or stereo main input and output.";
            } else if (voice->latency() > setup.rate * 2) {
                entry.detail = "The effect reports more than two seconds of processing latency.";
            } else {
                entry.latency = voice->latency();
                entry.voice = std::move(voice);
                entry.detail.clear();
            }
        } else if (entry.detail.isEmpty()) {
            entry.detail = "The VST3 effect could not be started.";
        }
    }
    return true;
}

void EffectHost::updateSavedState(Id id, const std::string& state)
{
    if (auto found = entries.find(id); found != entries.end())
        found->second.slot.state = state;
}

void EffectHost::retry(Id id)
{
    if (auto found = entries.find(id); found != entries.end() && !found->second.voice) {
        found->second.pending = true;
        found->second.detail.clear();
    }
}

std::shared_ptr<EffectVoice> EffectHost::voice(Id id) const
{
    const auto found = entries.find(id);
    if (found != entries.end() && found->second.voice && found->second.voice->latency() <= setup.rate * 2)
        return found->second.voice;
    return {};
}

String EffectHost::status(Id id) const
{
    const auto found = entries.find(id);
    if (found == entries.end())
        return "Unavailable";
    if (found->second.pending)
        return "Loading";
    if (const auto loaded = voice(id))
        return loaded->latency() ? String(1000.0 * loaded->latency() / setup.rate, 1) + " ms latency" : "Ready";
    if (found->second.voice)
        return "The effect reports more than two seconds of processing latency.";
    return found->second.detail;
}

namespace {
using Buffer = AudioBuffer<float>;

struct Delay {
    explicit Delay(int frames) : history(static_cast<std::size_t>(frames)) {}
    void reset() { valid = 0; }
    void process(Buffer& buffer, int frames)
    {
        if (history.empty())
            return;
        auto* left = buffer.getWritePointer(0);
        auto* right = buffer.getWritePointer(1);
        for (int i = 0; i < frames; ++i) {
            const auto previous = valid < history.size() ? StereoPeak{} : history[index];
            history[index] = {left[i], right[i]};
            left[i] = previous.left;
            right[i] = previous.right;
            valid += valid < history.size();
            if (++index == history.size())
                index = 0;
        }
    }
    std::vector<StereoPeak> history;
    std::size_t index{}, valid{};
};

using DelayPtr = std::shared_ptr<Delay>;
DelayPtr delay(int frames, const DelayPtr& previous = {})
{
    if (frames == 0)
        return {};
    if (previous && previous->history.size() == static_cast<std::size_t>(frames))
        return previous;
    return std::make_shared<Delay>(frames);
}

void applyDelay(const DelayPtr& line, Buffer& buffer, int frames)
{
    if (line)
        line->process(buffer, frames);
}

void resetDelay(const DelayPtr& line)
{
    if (line)
        line->reset();
}

struct Insert {
    Id id{};
    std::shared_ptr<EffectVoice> voice;
    DelayPtr bypassDelay;
    bool bypass{};
    int latency{};

    void process(Buffer& signal, Buffer& dry, int frames)
    {
        if (bypassDelay) {
            for (int channel = 0; channel < 2; ++channel)
                dry.copyFrom(channel, 0, signal, channel, 0, frames);
            bypassDelay->process(dry, frames);
        }
        // A state operation can hold the lock. Keep the aligned dry path running.
        const ScopedTryLock lock(voice->plugin->getCallbackLock());
        if (lock.isLocked()) {
            auto& audio = voice->buffer;
            audio.setSize(audio.getNumChannels(), frames, false, false, true);
            audio.clear();
            if (voice->inputs == 1) {
                audio.copyFrom(0, 0, signal, 0, 0, frames);
                audio.addFrom(0, 0, signal, 1, 0, frames);
                audio.applyGain(0, 0, frames, 0.5f);
            } else {
                for (int channel = 0; channel < 2; ++channel)
                    audio.copyFrom(channel, 0, signal, channel, 0, frames);
            }
            voice->midi.clear();
            voice->plugin->processBlock(audio, voice->midi);
            if (!bypass && voice->latency() == latency) {
                for (int channel = 0; channel < 2; ++channel)
                    signal.copyFrom(channel, 0, audio, std::min(channel, voice->outputs - 1), 0, frames);
                return;
            }
        }
        if (bypassDelay)
            for (int channel = 0; channel < 2; ++channel)
                signal.copyFrom(channel, 0, dry, channel, 0, frames);
    }
};

struct Meter {
    std::atomic<float> left{}, right{};
    void observe(const Buffer& signal, int frames, double rate)
    {
        const auto decay = static_cast<float>(std::exp(-frames / (rate * 0.23)));
        left.store(std::max(signal.getMagnitude(0, 0, frames), left.load(std::memory_order_relaxed) * decay),
                   std::memory_order_relaxed);
        right.store(std::max(signal.getMagnitude(1, 0, frames), right.load(std::memory_order_relaxed) * decay),
                    std::memory_order_relaxed);
    }
};

struct Channel {
    Buffer signal;
    std::vector<Insert> inserts;
    std::shared_ptr<Meter> meter;
    int latency{};
    float left{1}, right{1};

    Channel(const MixChannel& config, bool silent, float balance, float level, const EffectHost* host,
            AudioSetup setup, const Channel* previous)
        : signal(2, setup.block), meter(previous ? previous->meter : std::make_shared<Meter>())
    {
        const auto gain = silent ? 0.0f : level * Decibels::decibelsToGain(static_cast<float>(config.level));
        balance = std::clamp(balance + static_cast<float>(config.balance), -1.0f, 1.0f);
        left = gain * std::sqrt(1.0f - std::max(0.0f, balance));
        right = gain * std::sqrt(1.0f + std::min(0.0f, balance));
        if (host)
            for (const auto& slot : config.effects) {
                auto voice = host->voice(slot.id);
                if (!voice)
                    continue;
                const int samples = std::max(0, voice->latency());
                if (samples > setup.rate * 2)
                    continue;
                latency += samples;
                DelayPtr old;
                if (previous)
                    if (const auto item = std::ranges::find(previous->inserts, slot.id, &Insert::id);
                        item != previous->inserts.end() && item->voice == voice)
                        old = item->bypassDelay;
                inserts.push_back({slot.id, std::move(voice), delay(samples, old), slot.bypass, samples});
            }
    }

    void process(Buffer& dry, int frames)
    {
        for (auto& insert : inserts)
            insert.process(signal, dry, frames);
        signal.applyGain(0, 0, frames, left);
        signal.applyGain(1, 0, frames, right);
    }

    void reset()
    {
        for (auto& insert : inserts)
            resetDelay(insert.bypassDelay);
    }
};

void add(Buffer& destination, const Buffer& source, int frames, float gain = 1.0f)
{
    for (int channel = 0; channel < 2; ++channel)
        destination.addFrom(channel, 0, source, channel, 0, frames, gain);
}

struct RoomTail {
    explicit RoomTail(double rate)
    {
        for (auto& line : lines)
            line.samples.resize(static_cast<std::size_t>(std::ceil(rate * 0.17)) + 1);
    }

    struct Line {
        std::vector<float> samples;
        std::size_t cursor{}, valid{};
        float read(int offset) const
        {
            return static_cast<std::size_t>(offset) > valid ? 0.0f
                : samples[(cursor + samples.size() - static_cast<std::size_t>(offset)) % samples.size()];
        }
        void write(float value)
        {
            samples[cursor] = value;
            if (++cursor == samples.size())
                cursor = 0;
            valid += valid < samples.size();
        }
    };
    std::array<Line, 6> lines;

    void reset()
    {
        for (auto& line : lines)
            line.valid = 0;
    }

    void process(Buffer& signal, int count, const RoomMix& room, double rate)
    {
        if (room.model == RoomModel::external)
            return;
        const auto size = std::sqrt(room.size / 75.0);
        constexpr std::array taps{0.013, 0.019, 0.031, 0.037, 0.043, 0.049};
        std::array<int, taps.size()> offsets{};
        std::array<float, taps.size()> feedback{};
        for (std::size_t line = 0; line < taps.size(); ++line) {
            offsets[line] = std::max(1, roundToInt(taps[line] * size * rate));
            feedback[line] = static_cast<float>(std::pow(0.001, offsets[line] / (rate * room.decay)));
        }
        auto* left = signal.getWritePointer(0);
        auto* right = signal.getWritePointer(1);
        const auto early = static_cast<float>(room.reflections);
        for (int i = 0; i < count; ++i) {
            const auto l = left[i], r = right[i];
            const auto earlyL = lines[0].read(offsets[0]), earlyR = lines[1].read(offsets[1]);
            lines[0].write(l * 0.8f + r * 0.2f);
            lines[1].write(r * 0.8f + l * 0.2f);
            const auto shared = (l + r) * 0.1f;
            std::array<float, 2> late{};
            for (std::size_t line = 2; line < lines.size(); ++line) {
                const auto side = line % 2;
                const auto sample = lines[line].read(offsets[line]);
                lines[line].write(shared + (side == 0 ? l : r) * 0.16f + sample * feedback[line]);
                late[side] += sample;
            }
            left[i] = earlyL * early + late[0] * 0.36f;
            right[i] = earlyR * early + late[1] * 0.36f;
        }
    }
};

struct TonePlay {
    explicit TonePlay(std::shared_ptr<const RoomTone> source) : tone(std::move(source)) {}
    std::shared_ptr<const RoomTone> tone;
    double position{};
    uint32_t seed{123456789};
    float air{}, rustle{}, envelope{};

    void render(Buffer& buffer, const RoomMix& room, int frames, double rate)
    {
        buffer.clear(0, frames);
        if (room.toneMuted)
            return;
        const auto toneGain = Decibels::decibelsToGain(static_cast<float>(room.toneLevel));
        const auto airGain = Decibels::decibelsToGain(static_cast<float>(room.airLevel), -72.0f);
        const auto rustleGain = Decibels::decibelsToGain(static_cast<float>(room.playerLevel), -72.0f);
        const auto length = tone ? tone->samples.getNumSamples() : 0;
        const auto fade = length > 8 ? std::min(length / 4, roundToInt(tone->rate * 0.02)) : 0;
        const auto step = tone ? tone->rate / rate : 0;
        for (int i = 0; i < frames; ++i) {
            if (tone) {
                const auto base = static_cast<int>(position);
                const auto fraction = static_cast<float>(position - base);
                for (int channel = 0; channel < 2; ++channel) {
                    const auto* samples = tone->samples.getReadPointer(std::min(channel, tone->samples.getNumChannels() - 1));
                    const auto next = std::min(base + 1, length - 1);
                    auto sample = samples[base] + fraction * (samples[next] - samples[base]);
                    if (fade > 0 && base >= length - fade) {
                        const auto head = base - (length - fade);
                        const auto mix = static_cast<float>(head + fraction) / fade;
                        sample = sample * (1 - mix) + mix * (samples[head] + fraction * (samples[head + 1] - samples[head]));
                    }
                    buffer.setSample(channel, i, sample * toneGain);
                }
                position += step;
                if (position >= length)
                    position = fade + std::fmod(position - fade, length - fade);
            }
            if (airGain > 0 || rustleGain > 0) {
                seed = seed * 1664525u + 1013904223u;
                const float noise = static_cast<float>(seed >> 8) / 8388608.0f - 1.0f;
                air += (noise - air) * static_cast<float>(std::min(0.9, 1250.0 / rate));
                rustle += (noise - rustle) * static_cast<float>(std::min(0.9, 7500.0 / rate));
                if ((seed & 0x3ffffu) == 0)
                    envelope = 1;
                envelope *= static_cast<float>(1.0 - 5.0 / rate);
                const auto player = (rustle - air) * envelope * rustleGain;
                buffer.addSample(0, i, air * airGain + player);
                buffer.addSample(1, i, air * airGain + player * 0.72f);
            }
        }
    }
};

struct TrackSignal {
    Id id{};
    std::size_t section{};
    Channel channel;
    DelayPtr align;
    int sourceLatency{};
    float send{};
};

struct SectionSignal {
    std::string name;
    Channel channel;
    Buffer send;
    DelayPtr align, alignSend;
    int upstream{};
};

struct InputSignal {
    Route route;
    std::size_t track{};
    DelayPtr align;
};

} // namespace

struct MixRender::Graph {
    Graph(AudioSetup audio, const Session& cue, const EffectHost* host, std::shared_ptr<const RoomTone> tone,
          const Graph* old)
        : setup(audio), dry(2, audio.block), input(2, audio.block), toneBuffer(2, audio.block),
          room(cue.mix.room, cue.mix.room.mute, 0, static_cast<float>(cue.mix.acoustics.wet),
               host, audio, old ? &old->room : nullptr),
          master(cue.mix.master, cue.mix.master.mute, 0, 1, host, audio, old ? &old->master : nullptr),
          acoustics(cue.mix.acoustics),
          tail(old ? old->tail : std::make_shared<RoomTail>(audio.rate)),
          tonePlayer(old && old->tonePlayer->tone == tone ? old->tonePlayer : std::make_shared<TonePlay>(std::move(tone)))
    {}

    AudioSetup setup;
    Buffer dry, input, toneBuffer;
    std::vector<TrackSignal> tracks;
    std::vector<SectionSignal> sections;
    std::vector<InputSignal> inputs;
    Channel room, master;
    RoomMix acoustics;
    std::shared_ptr<RoomTail> tail;
    std::shared_ptr<TonePlay> tonePlayer;
    DelayPtr dryToMaster, toneToMaster;
    int total{};
};

MixRender::MixRender(const Session& cue, const Voices& voices, const EffectHost* host,
                     std::shared_ptr<const RoomTone> tone, AudioSetup setup, const MixRender* previous)
{
    const auto* old = previous && previous->graph->setup == setup ? previous->graph.get() : nullptr;
    graph = std::make_unique<Graph>(setup, cue, host, std::move(tone), old);
    auto& g = *graph;
    const auto sectionSolo = [&](std::string_view name) {
        const auto found = cue.mix.sections.find(std::string(name));
        return found != cue.mix.sections.end() && found->second.solo;
    };
    const auto anySolo = std::ranges::any_of(cue.tracks, [&](const Track& track) {
        return track.mix.solo || sectionSolo(track.section);
    });
    std::map<Id, int> instrumentLatency;
    std::map<Route, int> voiceLatency;
    for (const auto& [route, voice] : voices) {
        const auto latency = std::clamp(voice->latency(), 0, static_cast<int>(setup.rate * 2));
        voiceLatency.emplace(route, latency);
        instrumentLatency[route.track] = std::max(instrumentLatency[route.track], latency);
    }

    const auto& microphones = cue.mix.microphones;
    for (const auto& track : cue.tracks) {
        auto section = std::ranges::find(g.sections, track.section, &SectionSignal::name);
        if (section == g.sections.end()) {
            const auto* settings = cue.channel({MixKind::section, 0, track.section});
            const Channel* earlier = nullptr;
            if (old)
                if (const auto item = std::ranges::find(old->sections, track.section, &SectionSignal::name); item != old->sections.end())
                    earlier = &item->channel;
            g.sections.push_back({track.section, Channel(*settings, settings->mute, 0, 1, host, setup, earlier),
                                  Buffer(2, setup.block)});
            section = std::prev(g.sections.end());
        }
        const TrackSignal* earlier = nullptr;
        if (old)
            if (const auto item = std::ranges::find(old->tracks, track.id, &TrackSignal::id); item != old->tracks.end())
                earlier = &*item;
        const auto position = cue.stagePosition(track.id);
        const auto distance = [&](StagePoint mic) {
            return std::hypot((position.x - mic.x) * 10.0, 2.0 + std::abs(position.depth - mic.depth) * 14.0);
        };
        float pan = 0, gain = 1, send = static_cast<float>(track.roomSend) * 0.35f;
        if (cue.mix.stageEnabled) {
            const auto d = distance(microphones[1]);
            const auto stereo = (distance(microphones[0]) - distance(microphones[2])) * 0.09;
            pan = static_cast<float>(std::clamp((position.x - microphones[1].x) * 1.06 + stereo, -1.0, 1.0));
            gain = static_cast<float>(3.5 / (3.5 + d * 0.15) + 0.16 / (1 + distance(microphones[3]) * 0.5));
            send = static_cast<float>(track.roomSend * (0.18 + std::min(d / 24.0, 0.65)
                                                          + 0.28 / (1 + distance(microphones[4]) * 0.15)));
        }
        const bool silent = track.mix.mute || (anySolo && !track.mix.solo && !sectionSolo(track.section));
        const auto source = instrumentLatency[track.id];
        g.tracks.push_back({track.id, static_cast<std::size_t>(section - g.sections.begin()),
            Channel(track.mix, silent, pan, gain, host, setup, earlier ? &earlier->channel : nullptr), {}, source, send});
        section->upstream = std::max(section->upstream, source + g.tracks.back().channel.latency);
    }

    for (const auto& [route, latency] : voiceLatency) {
        const auto track = std::ranges::find(g.tracks, route.track, &TrackSignal::id);
        if (track == g.tracks.end())
            continue;
        DelayPtr earlier;
        if (old) {
            const auto item = std::ranges::lower_bound(old->inputs, route, {}, &InputSignal::route);
            if (item != old->inputs.end() && item->route == route)
                earlier = item->align;
        }
        g.inputs.push_back({route, static_cast<std::size_t>(track - g.tracks.begin()),
                           delay(track->sourceLatency - latency, earlier)});
    }

    int allSections = 0;
    for (const auto& section : g.sections)
        allSections = std::max(allSections, section.upstream + section.channel.latency);
    for (auto& track : g.tracks) {
        DelayPtr earlier;
        if (old)
            if (const auto item = std::ranges::find(old->tracks, track.id, &TrackSignal::id); item != old->tracks.end())
                earlier = item->align;
        track.align = delay(g.sections[track.section].upstream - track.sourceLatency - track.channel.latency, earlier);
    }
    for (auto& section : g.sections) {
        const SectionSignal* earlier = nullptr;
        if (old)
            if (const auto item = std::ranges::find(old->sections, section.name, &SectionSignal::name); item != old->sections.end())
                earlier = &*item;
        section.align = delay(allSections - section.upstream - section.channel.latency, earlier ? earlier->align : nullptr);
        section.alignSend = delay(allSections - section.upstream, earlier ? earlier->alignSend : nullptr);
    }
    g.dryToMaster = delay(g.room.latency, old ? old->dryToMaster : nullptr);
    g.total = allSections + g.room.latency + g.master.latency;
    g.toneToMaster = delay(g.total - g.master.latency, old ? old->toneToMaster : nullptr);
}

MixRender::~MixRender() = default;

int MixRender::latency() const { return graph->total; }

std::size_t MixRender::input(Route route) const
{
    return static_cast<std::size_t>(std::ranges::lower_bound(graph->inputs, route, {}, &InputSignal::route) - graph->inputs.begin());
}

void MixRender::begin(int frames)
{
    auto& g = *graph;
    for (auto& track : g.tracks)
        track.channel.signal.clear(0, frames);
    for (auto& section : g.sections) {
        section.channel.signal.clear(0, frames);
        section.send.clear(0, frames);
    }
    g.room.signal.clear(0, frames);
    g.master.signal.clear(0, frames);
}

void MixRender::sum(std::size_t input, const Buffer& voice, int outputs, int frames)
{
    auto& g = *graph;
    if (input >= g.inputs.size())
        return;
    const auto& route = g.inputs[input];
    for (int channel = 0; channel < 2; ++channel)
        g.input.copyFrom(channel, 0, voice, std::min(channel, outputs - 1), 0, frames);
    applyDelay(route.align, g.input, frames);
    add(g.tracks[route.track].channel.signal, g.input, frames, 0.5f);
}

void MixRender::silence(std::size_t input, int frames)
{
    auto& g = *graph;
    if (input >= g.inputs.size() || !g.inputs[input].align)
        return;
    const auto& route = g.inputs[input];
    g.input.clear(0, frames);
    route.align->process(g.input, frames);
    add(g.tracks[route.track].channel.signal, g.input, frames, 0.5f);
}

void MixRender::finish(float* const* output, int channels, int frames, bool playing)
{
    auto& g = *graph;
    for (auto& track : g.tracks) {
        track.channel.process(g.dry, frames);
        track.channel.meter->observe(track.channel.signal, frames, g.setup.rate);
        applyDelay(track.align, track.channel.signal, frames);
        auto& section = g.sections[track.section];
        add(section.channel.signal, track.channel.signal, frames);
        add(section.send, track.channel.signal, frames, track.send);
    }
    for (auto& section : g.sections) {
        section.channel.process(g.dry, frames);
        section.channel.meter->observe(section.channel.signal, frames, g.setup.rate);
        applyDelay(section.align, section.channel.signal, frames);
        add(g.master.signal, section.channel.signal, frames);
        // Sends branch before family inserts, and follow family mute, balance and level.
        section.send.applyGain(0, 0, frames, section.channel.left);
        section.send.applyGain(1, 0, frames, section.channel.right);
        applyDelay(section.alignSend, section.send, frames);
        add(g.room.signal, section.send, frames);
    }
    applyDelay(g.dryToMaster, g.master.signal, frames);
    g.tail->process(g.room.signal, frames, g.acoustics, g.setup.rate);
    g.room.process(g.dry, frames);
    g.room.meter->observe(g.room.signal, frames, g.setup.rate);
    add(g.master.signal, g.room.signal, frames);
    if (playing || g.acoustics.continuous)
        g.tonePlayer->render(g.toneBuffer, g.acoustics, frames, g.setup.rate);
    else
        g.toneBuffer.clear(0, frames);
    applyDelay(g.toneToMaster, g.toneBuffer, frames);
    add(g.master.signal, g.toneBuffer, frames);
    g.master.process(g.dry, frames);
    g.master.meter->observe(g.master.signal, frames, g.setup.rate);
    for (int channel = 0; channel < channels; ++channel)
        if (output[channel]) {
            auto* destination = output[channel];
            const auto* left = g.master.signal.getReadPointer(channel % 2);
            const auto* right = g.master.signal.getReadPointer(1);
            for (int sample = 0; sample < frames; ++sample) {
                const auto value = channels == 1 ? (left[sample] + right[sample]) * 0.5f : left[sample];
                destination[sample] = std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
            }
        }
}

void MixRender::locate()
{
    auto& g = *graph;
    for (const auto& input : g.inputs)
        resetDelay(input.align);
    for (auto& track : g.tracks) {
        resetDelay(track.align);
        track.channel.reset();
    }
    for (auto& section : g.sections) {
        resetDelay(section.align);
        resetDelay(section.alignSend);
        section.channel.reset();
    }
    g.room.reset();
    g.master.reset();
    resetDelay(g.dryToMaster);
    resetDelay(g.toneToMaster);
    g.tail->reset();
}

StereoPeak MixRender::peak(const MixTarget& target) const
{
    const auto& g = *graph;
    const Meter* meter = nullptr;
    switch (target.kind) {
        case MixKind::master: meter = g.master.meter.get(); break;
        case MixKind::room: meter = g.room.meter.get(); break;
        case MixKind::section:
            if (const auto item = std::ranges::find(g.sections, target.section, &SectionSignal::name); item != g.sections.end())
                meter = item->channel.meter.get();
            break;
        case MixKind::instrument:
            if (const auto item = std::ranges::find(g.tracks, target.track, &TrackSignal::id); item != g.tracks.end())
                meter = item->channel.meter.get();
            break;
    }
    return meter ? StereoPeak{meter->left.load(std::memory_order_relaxed), meter->right.load(std::memory_order_relaxed)}
                 : StereoPeak{};
}

} // namespace daw
