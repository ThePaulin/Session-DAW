#include "Instruments.h"

#include <algorithm>

namespace daw {
using namespace juce;
namespace {
File localFile(const std::string& path)
{
    Resource ref;
    ref.path = path;
    return localResourceFile(ref);
}

String dependencies(const Patch& patch)
{
    const auto bundle = localFile(patch.path);
    if (!bundle.hasFileExtension(".vst3") || !bundle.exists())
        return "VST3 instrument is missing. Locate its installed bundle.";
    if (!patch.libraryPath.empty() && !localFile(patch.libraryPath).exists())
        return "Sample library location is missing. Relink it before loading the patch.";
    return {};
}

bool sameInstance(const Patch& a, const Patch& b)
{
    return a.descriptor == b.descriptor && a.path == b.path && a.libraryPath == b.libraryPath && a.state == b.state;
}

} // namespace

InstrumentHost::InstrumentHost() = default;
InstrumentHost::~InstrumentHost()
{
    stopScanner.store(true);
    if (scanner.joinable())
        scanner.join();
}

String slotStatusName(SlotStatus state)
{
    switch (state) {
        case SlotStatus::unassigned: return "Unassigned";
        case SlotStatus::disabled: return "Disabled";
        case SlotStatus::loading: return "Loading";
        case SlotStatus::ready: return "Ready";
        case SlotStatus::unavailable: return "Unavailable";
    }
    return {};
}

void InstrumentHost::reset()
{
    slots.clear();
    loaded.clear();
    queue.clear();
    changed = true;
}

void InstrumentHost::synchronise(const Session& session, AudioSetup next)
{
    const bool deviceChange = setup != next;
    setup = next;
    std::set<Route> configured;
    for (const auto& track : session.tracks) {
        for (const auto& patch : track.patches) {
            const Route route{track.id, patch.articulation};
            configured.insert(route);
            auto entry = slots.try_emplace(route).first;
            auto& slot = entry->second;
            const auto currentStatus = slot.info.status;
            const bool reload = deviceChange || !sameInstance(slot.patch, patch);
            slot.patch = patch;
            if (reload) {
                const auto wanted = currentStatus == SlotStatus::loading || currentStatus == SlotStatus::ready;
                changed |= loaded.erase(route) != 0;
                std::erase(queue, route);
                slot.info = {SlotStatus::disabled, {}};
                if (wanted && !slot.dormant)
                    request(route);
            }
            if (route.articulation == Articulation::sustain && !slot.dormant
                && slot.info.status == SlotStatus::disabled)
                request(route);
            else if (slot.info.status == SlotStatus::disabled)
                slot.info.detail = dependencies(patch);
        }
    }
    std::erase_if(slots, [&](const auto& item) {
        if (configured.contains(item.first))
            return false;
        changed |= loaded.erase(item.first) != 0;
        std::erase(queue, item.first);
        return true;
    });
}

void InstrumentHost::request(Route route, bool retry)
{
    const auto found = slots.find(route);
    if (found == slots.end())
        return;
    auto& slot = found->second;
    slot.used = std::chrono::steady_clock::now();
    if (retry)
        slot.dormant = false;
    if (slot.dormant || (slot.info.status != SlotStatus::disabled
        && !(retry && slot.info.status == SlotStatus::unavailable)))
        return;
    const auto problem = dependencies(slot.patch);
    if (problem.isNotEmpty()) {
        slot.info = {SlotStatus::unavailable, problem};
    } else {
        slot.info = {SlotStatus::loading, {}};
        if (retry)
            queue.push_front(route);
        else
            queue.push_back(route);
    }
}

void InstrumentHost::deactivate(Route route)
{
    if (const auto found = slots.find(route); found != slots.end()) {
        found->second.dormant = true;
        found->second.info = {SlotStatus::disabled, {}};
        changed |= loaded.erase(route) != 0;
        std::erase(queue, route);
    }
}

bool InstrumentHost::prime(const Session& session, const TimeMap& timing, Tick position, bool rearm)
{
    const auto seconds = timing.secondsAt(position);
    const auto horizon = timing.tickAt(seconds + 3.0);
    const auto imminent = timing.tickAt(seconds + 0.12);
    std::set<Route> needed;
    std::set<Route> starting;
    struct Pedal { std::pair<Tick, Id> last; Tick released{}; bool down{}; };
    std::map<Id, Pedal> pedals;
    // A held pedal can make an earlier note audible at the locate position.
    for (const auto& region : session.regions) {
        for (const auto& point : region.controllers) {
            if ((point.number != 64 && point.number != 120 && point.number != 121)
                || point.tick >= region.length || point.tick + region.start >= position)
                continue;
            auto& pedal = pedals[region.track];
            const auto at = point.tick + region.start;
            const auto down = point.number == 64 && point.value >= 64;
            if (!down)
                pedal.released = std::max(pedal.released, at);
            if (point.number != 120 && pedal.last < std::pair{at, point.id}) {
                pedal.last = {at, point.id};
                pedal.down = down;
            }
        }
    }
    for (const auto& region : session.regions) {
        if (region.start > horizon)
            continue;
        const auto pedal = pedals[region.track];
        for (const auto& note : region.notes) {
            const auto onset = region.start + note.start;
            const auto end = region.start + std::min(note.start + note.length, region.length);
            const bool pedalChase = pedal.down && end >= pedal.released;
            if (note.start < region.length && onset <= horizon && (end > position || pedalChase)) {
                const Route route{region.track, note.articulation};
                needed.insert(route);
                if (onset <= imminent)
                    starting.insert(route);
            }
        }
    }
    for (auto route : needed) {
        if (rearm)
            if (const auto found = slots.find(route); found != slots.end())
                found->second.dormant = false;
        request(route);
    }
    for (auto it = starting.rbegin(); it != starting.rend(); ++it)
        if (auto queued = std::ranges::find(queue, *it); queued != queue.end()) {
            queue.erase(queued);
            queue.push_front(*it);
        }
    // Give released voices and their effect tails a brief idle window before reclaiming memory.
    const auto idle = std::chrono::steady_clock::now() - std::chrono::seconds(15);
    for (auto it = loaded.begin(); it != loaded.end();) {
        auto& [route, voice] = *it;
        auto& slot = slots.at(route);
        if (route.articulation != Articulation::sustain && !needed.contains(route) && !monitoring.contains(route) && slot.used < idle
            && voice->plugin->getActiveEditor() == nullptr) {
            slot.info = {SlotStatus::disabled, {}};
            it = loaded.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    return std::ranges::any_of(starting, [this](Route route) { return info(route).status == SlotStatus::loading; });
}

bool InstrumentHost::service()
{
    for (const auto& [route, voice] : loaded) {
        auto& slot = slots.at(route);
        const auto latency = voice->latency();
        changed |= std::exchange(slot.latency, latency) != latency;
    }
    if (!queue.empty()) {
        const auto route = queue.front();
        queue.pop_front();
        auto& slot = slots.at(route);
        auto fail = [&](String error) { slot.info = {SlotStatus::unavailable, std::move(error)}; };
        const auto& patch = slot.patch;
        auto xml = parseXML(asText(patch.descriptor));
        PluginDescription description;
        MemoryBlock state;
        if (auto problem = dependencies(patch); problem.isNotEmpty()) {
            fail(problem);
        } else if (!xml || !description.loadFromXml(*xml) || description.pluginFormatName != "VST3"
            || !description.isInstrument) {
            fail("The saved VST3 instrument description is invalid.");
        } else if (!patch.state.empty() && !state.fromBase64Encoding(asText(patch.state.text()))) {
            fail("The saved plug-in state is unreadable.");
        } else {
            description.fileOrIdentifier = localFile(patch.path).getFullPathName();
            String error;
            auto instance = format.createInstanceFromDescription(description, setup.rate, setup.block, error);
            if (!instance) {
                fail(error.isNotEmpty() ? error : "The VST3 instrument could not be started.");
            } else {
                if (state.getSize() != 0)
                    instance->setStateInformation(state.getData(), static_cast<int>(state.getSize()));
                auto voice = std::make_shared<PluginVoice>(std::move(instance), setup);
                if (voice->outputs == 0 || !voice->plugin->acceptsMidi()) {
                    fail("This instrument needs a main audio output and a MIDI input.");
                } else {
                    slot.latency = voice->latency();
                    loaded[route] = std::move(voice);
                    slot.info = {SlotStatus::ready, {}};
                    changed = true;
                }
            }
        }
    }
    return std::exchange(changed, false);
}

SlotInfo InstrumentHost::info(Route route) const
{
    const auto found = slots.find(route);
    if (found == slots.end())
        return {SlotStatus::unassigned, route.articulation == Articulation::sustain
            ? String("Enabled by default. Assign a VST3 instrument to play Sustain notes.") : String{}};
    if (found->second.info.status == SlotStatus::disabled && found->second.info.detail.isNotEmpty())
        return {SlotStatus::unavailable, found->second.info.detail};
    return found->second.info;
}

void InstrumentHost::updateSavedState(Route route, const std::string& state)
{
    if (const auto found = slots.find(route); found != slots.end())
        found->second.patch.state = state;
}

FileSearchPath InstrumentHost::locations() { return format.getDefaultLocationsToSearch(); }

StringArray InstrumentHost::installedBundles()
{
    auto files = format.searchPathsForPlugins(locations(), true, false);
    files.sortNatural();
    return files;
}

bool InstrumentHost::scan(const File& bundle, ScanResult result, bool instrument)
{
    if (scanning.exchange(true))
        return false;
    if (scanner.joinable())
        scanner.join();
    scanner = std::thread([this, bundle, result = std::move(result), instrument] {
        const TemporaryFile report(".xml");
        const auto executable = File::getSpecialLocation(File::currentExecutableFile).getFullPathName();
        ChildProcess worker;
        std::vector<PluginDescription> instruments;
        String error;
        if (!worker.start({executable, instrument ? "--scan-vst3" : "--scan-vst3-effects",
                           bundle.getFullPathName(), report.getFile().getFullPathName()}, 0)) {
            error = "Could not start the VST3 scanner.";
        } else {
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            while (!stopScanner.load() && std::chrono::steady_clock::now() < limit && worker.isRunning())
                worker.waitForProcessToFinish(50);
            if (worker.isRunning()) {
                worker.kill();
                error = "The VST3 scanner timed out.";
            } else if (const auto xml = parseXML(report.getFile()); xml && xml->hasTagName("INSTRUMENTS")) {
                for (const auto* item : xml->getChildIterator()) {
                    PluginDescription description;
                    if (description.loadFromXml(*item))
                        instruments.push_back(std::move(description));
                }
                if (instruments.empty())
                    error = instrument ? "This bundle does not expose a VST3 instrument."
                                       : "This bundle does not expose a VST3 effect.";
            } else {
                error = "The scanner could not read this VST3 bundle.";
            }
        }
        if (!stopScanner.load())
            MessageManager::callAsync([result, instruments = std::move(instruments), error]() mutable {
                result(std::move(instruments), error);
            });
        scanning.store(false);
    });
    return true;
}

int InstrumentHost::scanWorker(const File& bundle, const File& result, bool instrument)
{
    VST3PluginFormat scanner;
    OwnedArray<PluginDescription> descriptions;
    scanner.findAllTypesForFile(descriptions, bundle.getFullPathName());
    XmlElement report("INSTRUMENTS");
    for (const auto* description : descriptions)
        if (description->isInstrument == instrument)
            report.addChildElement(description->createXml().release());
    return report.writeTo(result) ? 0 : 1;
}

} // namespace daw
