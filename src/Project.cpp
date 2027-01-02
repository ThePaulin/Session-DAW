#include "Project.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <stdexcept>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace daw {
namespace {

using juce::Array;
using juce::File;
using juce::Identifier;
using juce::Result;
using juce::String;
using juce::var;
constexpr int fileVersion = 6;
constexpr int preferencesVersion = 3;

var object(std::initializer_list<std::pair<Identifier, var>> fields)
{
    auto result = std::make_unique<juce::DynamicObject>();
    for (const auto& [name, value] : fields)
        result->setProperty(name, value);
    return var(result.release());
}

var number(std::int64_t value) { return var(static_cast<juce::int64>(value)); }

class Fields {
public:
    explicit Fields(const var& value)
    {
        data = value.getDynamicObject();
        if (!data)
            throw std::runtime_error("Expected a document object.");
    }

    std::int64_t integer(const Identifier& key) const
    {
        const auto& value = data->getProperty(key);
        if (!value.isInt() && !value.isInt64())
            fail(key);
        return static_cast<juce::int64>(value);
    }

    int integer32(const Identifier& key) const
    {
        const auto value = integer(key);
        if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max())
            fail(key);
        return static_cast<int>(value);
    }

    double decimal(const Identifier& key) const
    {
        const auto& value = data->getProperty(key);
        if (!value.isDouble() && !value.isInt() && !value.isInt64())
            fail(key);
        return static_cast<double>(value);
    }

    String string(const Identifier& key) const
    {
        const auto& value = data->getProperty(key);
        if (!value.isString())
            fail(key);
        return value.toString();
    }

    std::string text(const Identifier& key) const { return string(key).toStdString(); }

    const Array<var>& array(const Identifier& key) const
    {
        const auto* value = data->getProperty(key).getArray();
        if (!value)
            fail(key);
        return *value;
    }

    Fields child(const Identifier& key) const { return Fields(data->getProperty(key)); }
    bool has(const Identifier& key) const { return !data->getProperty(key).isVoid(); }

private:
    [[noreturn]] static void fail(const Identifier& key)
    {
        throw std::runtime_error("Invalid or missing field '" + key.toString().toStdString() + "'.");
    }
    const juce::DynamicObject* data{};
};

var encodeFormat(const ScoreFormat& format)
{
    Array<var> turns, systems;
    for (const auto tick : format.pageTurns)
        turns.add(number(tick));
    for (const auto tick : format.systemBreaks)
        systems.add(number(tick));
    return object({{"paper", static_cast<int>(format.paper)}, {"staffSpacing", format.staffSpacing},
                   {"barsPerSystem", format.barsPerSystem}, {"measureNumbers", format.measureNumbers},
                   {"landscape", static_cast<int>(format.landscape)}, {"groupRests", static_cast<int>(format.groupRests)},
                   {"showFilm", static_cast<int>(format.showFilm)}, {"concertPitch", static_cast<int>(format.concertPitch)},
                   {"pageTurns", var(turns)}, {"systemBreaks", var(systems)}});
}

ScoreFormat decodeFormat(const Fields& fields)
{
    ScoreFormat format;
    format.paper = static_cast<ScorePaper>(fields.integer32("paper"));
    format.staffSpacing = fields.integer32("staffSpacing");
    format.barsPerSystem = fields.integer32("barsPerSystem");
    format.measureNumbers = fields.integer32("measureNumbers");
    format.landscape = fields.integer32("landscape") != 0;
    format.groupRests = fields.integer32("groupRests") != 0;
    format.showFilm = fields.integer32("showFilm") != 0;
    format.concertPitch = fields.integer32("concertPitch") != 0;
    auto readBreaks = [&](const Identifier& name, std::vector<Tick>& breaks) {
        for (const auto& tick : fields.array(name)) {
            if (!tick.isInt() && !tick.isInt64())
                throw std::runtime_error("Invalid score break position.");
            breaks.push_back(static_cast<juce::int64>(tick));
        }
    };
    readBreaks("pageTurns", format.pageTurns);
    if (fields.has("systemBreaks"))
        readBreaks("systemBreaks", format.systemBreaks);
    return format;
}

var encodeScore(const ScoreSettings& score)
{
    Array<var> parts, rests, markings;
    for (const auto& part : score.parts)
        parts.add(object({{"track", number(part.track)}, {"format", encodeFormat(part.format)}}));
    for (const auto& rest : score.rests)
        rests.add(object({{"id", number(rest.id)}, {"track", number(rest.track)}, {"tick", number(rest.tick)},
                          {"length", number(rest.length)}, {"voice", rest.voice}}));
    for (const auto& marking : score.text)
        markings.add(object({{"id", number(marking.id)}, {"track", number(marking.track)}, {"tick", number(marking.tick)},
                             {"length", number(marking.length)}, {"kind", static_cast<int>(marking.kind)},
                             {"text", asText(marking.text)}}));
    return object({{"cueId", asText(score.cueId)}, {"credit", asText(score.credit)}, {"edition", asText(score.edition)},
                   {"finalBarline", static_cast<int>(score.finalBarline)}, {"conductor", encodeFormat(score.conductor)},
                   {"parts", var(parts)}, {"rests", var(rests)}, {"text", var(markings)}});
}

ScoreSettings decodeScore(const Fields& fields)
{
    ScoreSettings score;
    score.cueId = fields.text("cueId");
    if (fields.has("credit")) score.credit = fields.text("credit");
    if (fields.has("edition")) score.edition = fields.text("edition");
    if (fields.has("finalBarline")) score.finalBarline = fields.integer32("finalBarline") != 0;
    score.conductor = decodeFormat(fields.child("conductor"));
    for (const auto& value : fields.array("parts")) {
        const Fields part(value);
        score.parts.push_back({part.integer("track"), decodeFormat(part.child("format"))});
    }
    for (const auto& value : fields.array("rests")) {
        const Fields rest(value);
        score.rests.push_back({rest.integer("id"), rest.integer("track"), rest.integer("tick"),
                               rest.integer("length"), rest.integer32("voice")});
    }
    for (const auto& value : fields.array("text")) {
        const Fields mark(value);
        score.text.push_back({mark.integer("id"), mark.integer("track"), mark.integer("tick"), mark.integer("length"),
                              static_cast<ScoreTextKind>(mark.integer32("kind")), mark.text("text")});
    }
    return score;
}

bool windowsAbsolutePath(const String& path)
{
    return path.startsWith("\\\\") || (juce::CharacterFunctions::isLetter(path[0]) && path[1] == ':'
        && (path[2] == '\\' || path[2] == '/'));
}

String kindName(DocumentKind kind) { return kind == DocumentKind::project ? "project" : "orchestra"; }

Result atomicWrite(const File& file, const String& contents)
{
    if (file == File{} || file.isDirectory())
        return Result::fail("Choose a file to save.");
    const auto temporary = file.getSiblingFile(".session-daw-" + juce::Uuid().toString() + ".tmp");
    juce::TemporaryFile cleanup(file, temporary);
    {
        juce::FileOutputStream stream(temporary);
        if (stream.getStatus().failed())
            return stream.getStatus();
        if (!stream.writeText(contents + "\n", false, false, "\n"))
            return Result::fail("Could not write " + file.getFileName() + ".");
        stream.flush();
        if (stream.getStatus().failed())
            return stream.getStatus();
    }
#if JUCE_WINDOWS
    const bool replaced = MoveFileExW(temporary.getFullPathName().toWideCharPointer(),
                                      file.getFullPathName().toWideCharPointer(),
                                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    const bool replaced = std::rename(temporary.getFullPathName().toRawUTF8(),
                                      file.getFullPathName().toRawUTF8()) == 0;
#endif
    return replaced ? Result::ok() : Result::fail("Could not replace " + file.getFullPathName() + ".");
}

Result readJson(const File& file, var& value)
{
    juce::FileInputStream stream(file);
    if (!stream.openedOk())
        return stream.getStatus();
    return juce::JSON::parse(stream.readEntireStreamAsString(), value);
}

var encodeMember(const MidiMember& member)
{
    return object({{"identifier", asText(member.device.identifier)}, {"name", asText(member.device.name)},
                   {"channel", member.channel}, {"filter", static_cast<int>(member.filter)}});
}

MidiMember decodeMember(const Fields& member)
{
    return {{member.text("identifier"), member.text("name")}, member.integer32("channel"),
            static_cast<MidiFilter>(member.integer32("filter"))};
}

var encodePoint(StagePoint point)
{
    return object({{"x", point.x}, {"depth", point.depth}});
}

StagePoint decodePoint(const Fields& point) { return {point.decimal("x"), point.decimal("depth")}; }

var encodeChannel(const MixChannel& channel)
{
    Array<var> effects;
    for (const auto& effect : channel.effects)
        effects.add(object({{"id", number(effect.id)}, {"name", asText(effect.name)},
            {"descriptor", asText(effect.descriptor)}, {"path", asText(effect.path)},
            {"state", asText(effect.state.text())}, {"bypass", static_cast<int>(effect.bypass)}}));
    return object({{"level", channel.level}, {"balance", channel.balance},
        {"mute", static_cast<int>(channel.mute)}, {"solo", static_cast<int>(channel.solo)}, {"effects", var(effects)}});
}

var encodeMix(const MixSettings& mix)
{
    Array<var> sections, microphones;
    for (const auto& [name, channel] : mix.sections)
        sections.add(object({{"name", asText(name)}, {"channel", encodeChannel(channel)}}));
    for (auto point : mix.microphones)
        microphones.add(encodePoint(point));
    const auto& room = mix.acoustics;
    return object({{"sections", var(sections)}, {"room", encodeChannel(mix.room)},
        {"master", encodeChannel(mix.master)}, {"microphones", var(microphones)},
        {"stageEnabled", static_cast<int>(mix.stageEnabled)},
        {"acoustics", object({{"model", static_cast<int>(room.model)}, {"size", room.size},
            {"decay", room.decay}, {"reflections", room.reflections}, {"wet", room.wet},
            {"tonePath", asText(room.tonePath)}, {"toneLevel", room.toneLevel},
            {"airLevel", room.airLevel}, {"playerLevel", room.playerLevel},
            {"toneMuted", static_cast<int>(room.toneMuted)}, {"continuous", static_cast<int>(room.continuous)}})}});
}

var encode(const Session& session, DocumentKind kind)
{
    Array<var> tracks, regions, events, resources, noteSelection, groups;
    for (const auto& group : session.midiGroups) {
        Array<var> members;
        for (const auto& member : group.members)
            members.add(encodeMember(member));
        groups.add(object({{"id", number(group.id)}, {"name", asText(group.name)}, {"members", var(members)}}));
    }
    for (const auto& track : session.tracks) {
        Array<var> patches;
        for (const auto& patch : track.patches)
            patches.add(object({{"articulation", static_cast<int>(patch.articulation)},
                {"descriptor", asText(patch.descriptor)}, {"name", asText(patch.name)},
                {"path", asText(patch.path)}, {"state", asText(patch.state.text())}, {"libraryPath", asText(patch.libraryPath)},
                {"channel", patch.channel}, {"expression", patch.expression}, {"modulation", patch.modulation}}));
        const auto& input = track.input;
        tracks.add(object({{"id", number(track.id)}, {"name", asText(track.name)},
                           {"shortName", asText(track.shortName)}, {"section", asText(track.section)},
                           {"kind", static_cast<int>(track.kind)}, {"clef", asText(track.clef)},
                           {"transposition", track.transposition}, {"low", track.low}, {"high", track.high},
                           {"patches", var(patches)}, {"mix", encodeChannel(track.mix)}, {"roomSend", track.roomSend},
                           {"stage", track.stage ? encodePoint(*track.stage) : var{}},
                           {"input", object({{"group", number(input.group)}, {"device", encodeMember(input.individual)},
                               {"armed", static_cast<int>(input.armed)}, {"monitor", static_cast<int>(input.monitor)},
                               {"articulation", static_cast<int>(input.articulation)},
                               {"percussionKey", input.percussionKey}, {"percussionPitch", input.percussionPitch}})}}));
    }
    for (const auto& region : session.regions) {
        Array<var> notes, controllers;
        for (const auto& note : region.notes)
            notes.add(object({{"id", number(note.id)}, {"start", number(note.start)}, {"length", number(note.length)},
                {"pitch", note.pitch}, {"velocity", note.velocity}, {"articulation", static_cast<int>(note.articulation)},
                {"voice", note.voice}, {"ornament", static_cast<int>(note.ornament)}}));
        for (const auto& point : region.controllers)
            controllers.add(object({{"id", number(point.id)}, {"tick", number(point.tick)},
                                    {"number", point.number}, {"value", point.value}}));
        regions.add(object({{"id", number(region.id)}, {"track", number(region.track)},
                            {"name", asText(region.name)}, {"start", number(region.start)},
                            {"length", number(region.length)}, {"notes", var(notes)}, {"controllers", var(controllers)}}));
    }
    for (auto id : session.noteSelection)
        noteSelection.add(number(id));
    for (const auto& event : session.events)
        events.add(object({{"id", number(event.id)}, {"lane", static_cast<int>(event.lane)},
                           {"tick", number(event.tick)}, {"bpm", event.bpm},
                           {"numerator", event.numerator}, {"denominator", event.denominator},
                           {"text", asText(event.text)}, {"frame", event.frame ? number(*event.frame) : var{}}}));
    for (const auto& item : session.resources)
        resources.add(object({{"id", number(item.id)}, {"track", number(item.track)},
                              {"kind", static_cast<int>(item.kind)}, {"name", asText(item.name)},
                              {"identity", asText(item.identity)}, {"path", asText(item.path)},
                              {"opaqueState", asText(item.opaqueState)}}));
    var picture;
    if (const auto& clip = session.picture) {
        var loop;
        if (clip->loop)
            loop = object({{"in", number(clip->loop->in)}, {"out", number(clip->loop->out)},
                           {"enabled", static_cast<int>(clip->loop->enabled)}});
        picture = object({{"path", asText(clip->path)}, {"rateNumerator", clip->rate.numerator},
            {"rateDenominator", clip->rate.denominator}, {"frames", number(clip->frames)},
            {"startTimecode", asText(clip->startTimecode)}, {"offset", number(clip->offset)}, {"loop", loop}});
    }
    return object({{"format", "Session DAW"}, {"kind", kindName(kind)}, {"version", fileVersion},
                   {"nextId", number(session.nextId)}, {"tracks", var(tracks)}, {"regions", var(regions)},
                   {"events", var(events)}, {"resources", var(resources)}, {"playhead", number(session.playhead)},
                   {"midiGroups", var(groups)}, {"allocation", static_cast<int>(session.allocation)},
                   {"chordWindowMs", session.chordWindowMs}, {"score", encodeScore(session.score)},
                   {"mix", encodeMix(session.mix)},
                   {"picture", picture}, {"playheadSeconds", session.playheadSeconds ? var(*session.playheadSeconds) : var{}},
                   {"selection", object({{"kind", static_cast<int>(session.selection.kind)},
                                         {"id", number(session.selection.id)}, {"notes", var(noteSelection)}})}});
}

std::string projectPath(String path, const File& file)
{
    if (path.isNotEmpty() && !isAbsoluteResourcePath(path))
        path = file.getParentDirectory().getChildFile(path).getFullPathName();
    return path.toStdString();
}

bool readSwitch(const Fields& fields, const Identifier& field)
{
    const auto value = fields.integer32(field);
    if (value != 0 && value != 1)
        throw std::runtime_error("Invalid mixer switch.");
    return value != 0;
}

MixChannel decodeChannel(const Fields& fields, const File& file)
{
    MixChannel channel{fields.decimal("level"), fields.decimal("balance"),
        readSwitch(fields, "mute"), readSwitch(fields, "solo")};
    for (const auto& value : fields.array("effects")) {
        const Fields effect(value);
        channel.effects.push_back({effect.integer("id"), effect.text("descriptor"), effect.text("name"),
            projectPath(effect.string("path"), file), effect.text("state"), readSwitch(effect, "bypass")});
    }
    return channel;
}

MixSettings decodeMix(const Fields& fields, const File& file)
{
    MixSettings mix;
    mix.room = decodeChannel(fields.child("room"), file);
    mix.master = decodeChannel(fields.child("master"), file);
    mix.stageEnabled = readSwitch(fields, "stageEnabled");
    for (const auto& value : fields.array("sections")) {
        const Fields section(value);
        if (!mix.sections.emplace(section.text("name"), decodeChannel(section.child("channel"), file)).second)
            throw std::runtime_error("Duplicate section mixer channel.");
    }
    const auto& microphones = fields.array("microphones");
    if (microphones.size() != static_cast<int>(mix.microphones.size()))
        throw std::runtime_error("Invalid microphone layout.");
    for (int index = 0; index < microphones.size(); ++index)
        mix.microphones[static_cast<std::size_t>(index)] = decodePoint(Fields(microphones[index]));
    const auto room = fields.child("acoustics");
    mix.acoustics = {static_cast<RoomModel>(room.integer32("model")), room.decimal("size"), room.decimal("decay"),
        room.decimal("reflections"), room.decimal("wet"), projectPath(room.string("tonePath"), file),
        room.decimal("toneLevel"), room.decimal("airLevel"), room.decimal("playerLevel"),
        readSwitch(room, "toneMuted"), readSwitch(room, "continuous")};
    return mix;
}

Session decode(const var& json, const File& file, DocumentKind kind)
{
    const Fields root(json);
    if (root.string("format") != "Session DAW" || root.string("kind") != kindName(kind))
        throw std::runtime_error("This file is not a Session DAW " + kindName(kind).toStdString() + ".");
    const auto version = root.integer("version");
    if (version < 1 || version > fileVersion)
        throw std::runtime_error("This file uses an unsupported Session DAW version.");

    Session session;
    if (version >= 6)
        session.mix = decodeMix(root.child("mix"), file);
    else
        session.mix.stageEnabled = false;
    if (version >= 5)
        session.score = decodeScore(root.child("score"));
    if (version >= 4) {
        session.allocation = static_cast<AllocationMode>(root.integer32("allocation"));
        session.chordWindowMs = root.integer32("chordWindowMs");
        for (const auto& value : root.array("midiGroups")) {
            const Fields fields(value);
            MidiGroup group{fields.integer("id"), fields.text("name")};
            for (const auto& item : fields.array("members"))
                group.members.push_back(decodeMember(Fields(item)));
            session.midiGroups.push_back(std::move(group));
        }
    }
    session.nextId = root.integer("nextId");
    session.playhead = root.integer("playhead");
    if (version >= 3 && root.has("playheadSeconds"))
        session.playheadSeconds = root.decimal("playheadSeconds");
    if (version >= 3 && root.has("picture")) {
        const auto fields = root.child("picture");
        auto& clip = session.picture.emplace();
        clip.path = projectPath(fields.string("path"), file);
        clip.rate = {fields.integer32("rateNumerator"), fields.integer32("rateDenominator")};
        clip.frames = fields.integer("frames");
        clip.startTimecode = fields.text("startTimecode");
        clip.offset = fields.integer("offset");
        if (fields.has("loop")) {
            const auto loop = fields.child("loop");
            const auto enabled = loop.integer32("enabled");
            if (enabled != 0 && enabled != 1)
                throw std::runtime_error("Invalid picture loop switch.");
            clip.loop = FrameLoop{loop.integer("in"), loop.integer("out"), enabled == 1};
        }
    }
    const auto selection = root.child("selection");
    session.selection = {static_cast<SelectionKind>(selection.integer32("kind")), selection.integer("id")};
    if (version >= 2)
        for (const auto& id : selection.array("notes")) {
            if (!id.isInt() && !id.isInt64())
                throw std::runtime_error("Invalid selected note ID.");
            session.noteSelection.push_back(static_cast<juce::int64>(id));
        }
    for (const auto& value : root.array("tracks")) {
        const Fields fields(value);
        session.tracks.push_back({fields.integer("id"), fields.text("name"), fields.text("shortName"),
                                  fields.text("section"), static_cast<TrackKind>(fields.integer32("kind")),
                                  fields.text("clef"), fields.integer32("transposition"),
                                  fields.integer32("low"), fields.integer32("high")});
        if (version >= 6) {
            auto& track = session.tracks.back();
            track.mix = decodeChannel(fields.child("mix"), file);
            track.roomSend = fields.decimal("roomSend");
            if (fields.has("stage"))
                track.stage = decodePoint(fields.child("stage"));
        }
        if (version >= 4) {
            const auto fieldsInput = fields.child("input");
            const int armed = fieldsInput.integer32("armed"), monitor = fieldsInput.integer32("monitor");
            if ((armed != 0 && armed != 1) || (monitor != 0 && monitor != 1))
                throw std::runtime_error("Invalid MIDI arm or monitor switch.");
            session.tracks.back().input = {decodeMember(fieldsInput.child("device")), fieldsInput.integer("group"),
                armed == 1, monitor == 1, static_cast<Articulation>(fieldsInput.integer32("articulation")),
                fieldsInput.integer32("percussionKey"), fieldsInput.integer32("percussionPitch")};
        }
        if (version >= 2)
            for (const auto& item : fields.array("patches")) {
                const Fields patch(item);
                session.tracks.back().patches.push_back({static_cast<Articulation>(patch.integer32("articulation")),
                    patch.text("descriptor"), patch.text("name"), projectPath(patch.string("path"), file),
                    patch.text("state"), projectPath(patch.string("libraryPath"), file),
                    patch.integer32("channel"), patch.integer32("expression"), patch.integer32("modulation")});
            }
    }
    for (const auto& value : root.array("regions")) {
        const Fields fields(value);
        session.regions.push_back({fields.integer("id"), fields.integer("track"), fields.text("name"),
                                   fields.integer("start"), fields.integer("length")});
        if (version >= 2) {
            auto& region = session.regions.back();
            for (const auto& item : fields.array("notes")) {
                const Fields note(item);
                region.notes.push_back({note.integer("id"), note.integer("start"), note.integer("length"),
                    note.integer32("pitch"), note.integer32("velocity"),
                    static_cast<Articulation>(note.integer32("articulation"))});
                if (version >= 5) {
                    region.notes.back().voice = note.integer32("voice");
                    region.notes.back().ornament = static_cast<Note::Ornament>(note.integer32("ornament"));
                }
            }
            for (const auto& item : fields.array("controllers")) {
                const Fields point(item);
                region.controllers.push_back({point.integer("id"), point.integer("tick"),
                                              point.integer32("number"), point.integer32("value")});
            }
        }
    }
    for (const auto& value : root.array("events")) {
        const Fields fields(value);
        session.events.push_back({fields.integer("id"), static_cast<Lane>(fields.integer32("lane")),
                                  fields.integer("tick"), fields.decimal("bpm"), fields.integer32("numerator"),
                                  fields.integer32("denominator"), fields.text("text")});
        if (version >= 3 && fields.has("frame"))
            session.events.back().frame = fields.integer("frame");
    }
    for (const auto& value : root.array("resources")) {
        const Fields fields(value);
        session.resources.push_back({fields.integer("id"), fields.integer("track"),
                                     static_cast<ResourceKind>(fields.integer32("kind")), fields.text("name"),
                                     fields.text("identity"), projectPath(fields.string("path"), file), fields.text("opaqueState")});
    }
    session.sortEvents();
    if (const auto error = session.validate(); !error.empty())
        throw std::runtime_error(error);
    return session;
}

TemplateChoice factoryChoice() { return {"Factory Orchestra", {}}; }

} // namespace

String asText(const std::string& text) { return String::fromUTF8(text.data(), static_cast<int>(text.size())); }

Result writeDocument(const File& file, const Session& session, DocumentKind kind)
{
    if (const auto error = session.validate(); !error.empty())
        return Result::fail(asText(error));
    auto format = juce::JSON::FormatOptions{}.withMaxDecimalPlaces(17);
    return atomicWrite(file, juce::JSON::toString(encode(session, kind), format));
}

Result readDocument(const File& file, Session& destination, DocumentKind kind)
{
    var json;
    if (auto result = readJson(file, json); result.failed())
        return result;
    try {
        destination = decode(json, file, kind);
        return Result::ok();
    } catch (const std::exception& problem) {
        return Result::fail(String::fromUTF8(problem.what()));
    }
}

bool isAbsoluteResourcePath(const String& path)
{
    return path.startsWithChar('/') || windowsAbsolutePath(path);
}

File localResourceFile(const Resource& resource)
{
    const auto path = asText(resource.path);
#if JUCE_WINDOWS
    if (windowsAbsolutePath(path))
#else
    if (path.startsWithChar('/'))
#endif
        return File(path);
    return {};
}

ResourceStatus resourceStatus(const Resource& resource)
{
    if (resource.path.empty())
        return ResourceStatus::unassigned;
    return localResourceFile(resource).exists() ? ResourceStatus::located : ResourceStatus::missing;
}

TemplateLibrary::TemplateLibrary(File appData) : root(std::move(appData)) {}

File TemplateLibrary::defaultAppData()
{
    auto directory = File::getSpecialLocation(File::userApplicationDataDirectory);
#if JUCE_MAC
    directory = directory.getChildFile("Application Support");
#endif
    return directory.getChildFile("Session DAW");
}

File TemplateLibrary::folder() const { return root.getChildFile("Templates"); }

std::vector<TemplateChoice> TemplateLibrary::choices() const
{
    std::vector<TemplateChoice> list{factoryChoice()};
    auto files = folder().findChildFiles(File::findFiles | File::ignoreHiddenFiles, false, "*.orchestra");
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) {
        return a.getFileName().compareNatural(b.getFileName()) < 0;
    });
    for (const auto& file : files)
        list.push_back({file.getFileNameWithoutExtension(), file});
    return list;
}

Result TemplateLibrary::newSession(const TemplateChoice& choice, Session& destination) const
{
    if (choice.isFactory()) {
        destination = factoryOrchestra();
        return Result::ok();
    }
    return readDocument(choice.file, destination, DocumentKind::orchestra);
}

Result TemplateLibrary::save(const File& file, const Session& session) const
{
    if (file.getParentDirectory() != folder() || !file.hasFileExtension("orchestra"))
        return Result::fail("Save orchestra templates in the Session DAW Templates folder.");
    if (auto result = folder().createDirectory(); result.failed())
        return result;
    return writeDocument(file, orchestraTemplate(session), DocumentKind::orchestra);
}

TemplateChoice TemplateLibrary::defaultChoice() const
{
    var preferences;
    if (readJson(root.getChildFile("preferences.json"), preferences).wasOk()) {
        try {
            const Fields fields(preferences);
            const auto filename = fields.string("defaultTemplate");
            if (fields.integer("version") >= 1 && fields.integer("version") <= preferencesVersion && filename.isNotEmpty())
                for (const auto& option : choices())
                    if (!option.isFactory() && option.file.getFileName() == filename)
                        return option;
        } catch (const std::runtime_error&) {
            return factoryChoice();
        }
    }
    return factoryChoice();
}

Result TemplateLibrary::setDefault(const TemplateChoice& choice) const
{
    if (!choice.isFactory()) {
        if (choice.file.getParentDirectory() != folder() || !choice.file.hasFileExtension("orchestra"))
            return Result::fail("Choose a template from the Templates folder.");
        Session candidate;
        if (auto result = newSession(choice, candidate); result.failed())
            return result;
    }
    if (auto result = root.createDirectory(); result.failed())
        return result;
    return atomicWrite(root.getChildFile("preferences.json"), juce::JSON::toString(object({
        {"version", preferencesVersion}, {"defaultTemplate", choice.isFactory() ? String{} : choice.file.getFileName()}
    })));
}

} // namespace daw
