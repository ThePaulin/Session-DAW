#include "Sync.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <set>
#include <tuple>

namespace daw {
namespace {

constexpr double epsilon = 1.0e-6;
constexpr std::size_t beamWidth = 20;
constexpr int surroundingBeats = 10;

const Event& activeEvent(const Session& cue, Lane lane, Tick position)
{
    return *std::find_if(cue.events.rbegin(), cue.events.rend(), [=](const Event& item) {
        return item.lane == lane && item.tick <= position;
    });
}

void setEvent(Session& cue, const Session& original, Event value)
{
    const auto matches = [&](const Event& event) { return event.lane == value.lane && event.tick == value.tick; };
    const auto previous = std::ranges::find_if(cue.events, matches);
    if (previous != cue.events.end()) {
        value.id = previous->id;
        *previous = value;
    } else {
        const auto old = std::ranges::find_if(original.events, matches);
        value.id = old == original.events.end() ? cue.allocateId() : old->id;
        cue.events.push_back(value);
    }
    cue.sortEvents();
}

bool locked(const SyncOptions& options, Tick tick, bool meter)
{
    return std::ranges::any_of(options.locks, [=](const auto& lock) {
        return tick >= lock.start && tick < lock.end && (meter ? lock.meter : lock.tempo);
    });
}

bool legalMeters(const Session& cue)
{
    Tick start = 0, length = 4 * quarter;
    for (const auto& meter : cue.events)
        if (meter.lane == Lane::meter) {
            if ((meter.tick - start) % length != 0)
                return false;
            start = meter.tick;
            length = meter.numerator * beatLength(meter.denominator);
        }
    return true;
}

bool respectsMeterLocks(const Session& candidate, const Session& original, const SyncOptions& options)
{
    const TimeMap proposed(candidate), before(original);
    for (const auto& lock : options.locks) {
        if (!lock.meter)
            continue;
        auto matchesAt = [&](Tick tick) {
            const auto& a = activeEvent(candidate, Lane::meter, tick);
            const auto& b = activeEvent(original, Lane::meter, tick);
            return a.numerator == b.numerator && a.denominator == b.denominator
                && proposed.barStart(tick) == before.barStart(tick);
        };
        if (!matchesAt(lock.start))
            return false;
        for (const auto* cue : {&candidate, &original})
            for (const auto& event : cue->events)
                if (event.lane == Lane::meter && event.tick > lock.start && event.tick < lock.end
                    && !matchesAt(event.tick))
                    return false;
    }
    return true;
}

struct MeterChoice { Session cue; Tick change{-1}; };

std::vector<MeterChoice> meterChoices(const Session& cue, const Session& original, const SyncOptions& options,
                                     Tick previous, Tick expected, std::optional<BarBeat> target)
{
    std::vector<MeterChoice> choices{{cue}};
    if (options.meters.empty())
        return choices;
    const TimeMap timing(cue);
    std::set<Tick> starts;
    auto first = timing.barStart(previous) == previous ? previous : timing.nextBar(previous);
    for (int count = 0; count < 2 && first < endOfTimeline; ++count, first = timing.nextBar(first))
        starts.insert(first);
    const auto center = timing.barStart(expected);
    for (auto position : {center > 0 ? timing.barStart(center - 1) : center, center})
        if (position >= previous && position < endOfTimeline)
            starts.insert(position);
    if (target)
        if (auto explicitStart = timing.tickAtBarBeat(target->bar, 1); explicitStart
            && *explicitStart >= previous && *explicitStart < endOfTimeline) {
            starts.insert(*explicitStart);
            if (*explicitStart > previous) {
                const auto preceding = timing.barStart(*explicitStart - 1);
                if (preceding >= previous)
                    starts.insert(preceding);
            }
        }
    for (const auto start : starts) {
        if (locked(options, start, true))
            continue;
        const auto bar = timing.barBeatAt(start).bar;
        if (target && bar > target->bar)
            continue;
        for (const auto meter : options.meters) {
            const auto& current = activeEvent(cue, Lane::meter, start);
            if (meter.numerator == current.numerator && meter.denominator == current.denominator)
                continue;
            auto candidate = cue;
            setEvent(candidate, original, {0, Lane::meter, start, 120, meter.numerator, meter.denominator, {}});
            if (legalMeters(candidate) && respectsMeterLocks(candidate, original, options))
                choices.push_back({std::move(candidate), start});
        }
    }
    return choices;
}

std::vector<Tick> hitPositions(const TimeMap& map, Tick from, Tick center, Tick baseline, Tick slow, Tick fast,
                               std::optional<BarBeat> target)
{
    if (target)
        if (const auto tick = map.tickAtBarBeat(target->bar, target->beat, target->offset);
            tick && *tick >= from && *tick < endOfTimeline)
            return {*tick};

    std::set<Tick> positions;
    auto insert = [&](Tick tick) {
        if (tick >= from && tick < endOfTimeline)
            positions.insert(tick);
    };
    if (target) {
        // The nearest legal beat still makes an impossible explicit target diagnosable.
        insert(from);
        if (const auto start = map.tickAtBarBeat(target->bar, 1); start) {
            auto tick = *start;
            while (map.barBeatAt(tick).beat < target->beat && map.nextBeat(tick) < map.nextBar(*start))
                tick = map.nextBeat(tick);
            insert(tick);
        } else {
            insert(map.barStart(endOfTimeline - 1));
        }
    } else {
        auto left = map.nextBeat(center);
        for (int n = 0; n < surroundingBeats && left > 0; ++n) {
            const auto point = left - 1;
            const auto at = map.barBeatAt(point);
            left = point - at.offset;
            insert(left);
        }
        auto right = map.nextBeat(center);
        for (int n = 0; n < surroundingBeats && right < endOfTimeline; ++n, right = map.nextBeat(right))
            insert(right);
        if (map.barBeatAt(from).offset == 0)
            insert(from);
        insert(map.nextBeat(from));
        for (const auto estimate : {baseline, slow, fast}) {
            const auto at = map.barBeatAt(estimate);
            insert(estimate - at.offset);
            insert(map.nextBeat(estimate));
        }
    }
    // If the cue's final possible beat is behind the previous hit, keep a
    // diagnostic candidate at the previous musical position.
    if (positions.empty())
        positions.insert(from);
    return {positions.begin(), positions.end()};
}

struct Span { Tick start{}, end{}; bool fixed{}; double bpm{}; };

std::vector<Span> tempoSpans(const Session& original, const SyncOptions& options, Tick from, Tick to)
{
    std::set<Tick> edges{from, to};
    for (const auto& lock : options.locks)
        if (lock.tempo) {
            if (lock.start > from && lock.start < to)
                edges.insert(lock.start);
            if (lock.end > from && lock.end < to)
                edges.insert(lock.end);
        }
    for (const auto& event : original.events)
        if (event.lane == Lane::tempo && event.tick > from && event.tick < to && locked(options, event.tick, false))
            edges.insert(event.tick);

    std::vector<Span> spans;
    for (auto it = edges.begin(); it != edges.end() && std::next(it) != edges.end(); ++it) {
        const auto fixed = locked(options, *it, false);
        spans.push_back({*it, *std::next(it), fixed, activeEvent(original, Lane::tempo, *it).bpm});
    }
    return spans;
}

Session retime(const Session& cue, const Session& original, const std::vector<Span>& spans,
               Tick from, Tick to, double bpm)
{
    auto candidate = cue;
    std::erase_if(candidate.events, [&](const Event& event) {
        return event.lane == Lane::tempo && event.tick > from && event.tick < to;
    });
    for (const auto& span : spans) {
        const auto value = span.fixed ? span.bpm : bpm;
        const auto& atStart = activeEvent(candidate, Lane::tempo, span.start);
        const auto& originalAtStart = activeEvent(original, Lane::tempo, span.start);
        if (std::abs(atStart.bpm - value) > epsilon || (span.fixed && originalAtStart.tick == span.start))
            setEvent(candidate, original, {0, Lane::tempo, span.start, value, 4, 4, {}});
    }
    // Resume the baseline after the final solved interval. At an intermediate
    // hit, the following transition may replace this boundary.
    const auto& originalAtEnd = activeEvent(original, Lane::tempo, to);
    const auto& atEnd = activeEvent(candidate, Lane::tempo, to);
    if (to < endOfTimeline && std::abs(atEnd.bpm - originalAtEnd.bpm) > epsilon)
        setEvent(candidate, original, {0, Lane::tempo, to, originalAtEnd.bpm, 4, 4, {}});
    return candidate;
}

bool baselineAllowed(const Session& cue, const SyncOptions& options, Tick from, Tick to)
{
    const auto inRange = [&](double bpm) { return bpm >= options.minimum - epsilon && bpm <= options.maximum + epsilon; };
    if (to <= from)
        return true;
    return inRange(activeEvent(cue, Lane::tempo, from).bpm)
        && std::ranges::none_of(cue.events, [&](const auto& event) {
            return event.lane == Lane::tempo && event.tick > from && event.tick < to && !inRange(event.bpm);
        });
}

struct Candidate {
    Session cue;
    std::vector<SyncResult> hits;
    double misses{}, preference{};
};

double changeCost(const Session& cue, const Session& original, const SyncOptions& options,
                  const TimeMap& timing, Tick from, Tick to, double elapsed)
{
    double cost = 0;
    double last = activeEvent(cue, Lane::tempo, std::max<Tick>(0, from - 1)).bpm;
    auto tempoCost = [&](const Event& event, Tick position, Tick end) {
        const auto length = timing.secondsAt(end) - timing.secondsAt(position);
        const auto shift = std::abs(std::log(event.bpm / options.desired));
        cost += 2.5 * shift * length / std::max(0.5, elapsed);
        if (std::abs(event.bpm - last) > epsilon)
            cost += 0.07 + 0.5 * std::abs(std::log(event.bpm / last));
        last = event.bpm;
    };
    auto position = from;
    auto tempo = activeEvent(cue, Lane::tempo, from);
    for (const auto& event : cue.events) {
        if (event.lane == Lane::tempo && event.tick > from && event.tick < to) {
            tempoCost(tempo, position, event.tick);
            position = event.tick;
            tempo = event;
        }
        if (event.lane == Lane::meter && event.tick >= from && event.tick <= to) {
            const auto& baseline = activeEvent(original, Lane::meter, event.tick);
            if (baseline.numerator != event.numerator || baseline.denominator != event.denominator)
                cost += 0.18 + 0.01 * event.numerator;
        }
    }
    if (to > position)
        tempoCost(tempo, position, to);
    return cost;
}

bool better(const Candidate& a, const Candidate& b)
{
    return std::tie(a.misses, a.preference) < std::tie(b.misses, b.preference);
}

void consider(std::vector<Candidate>& next, const Candidate& previous, Session candidate, const Session& original,
              const SyncOptions& options, const SyncHit& hit, Frame frame, Tick from, Tick tick, double elapsed)
{
    const TimeMap map(candidate);
    const auto beat = map.barBeatAt(tick);
    const auto predicted = candidate.picture->frameAt(map.secondsAt(tick));
    const auto error = predicted - static_cast<double>(frame);
    const auto targetMatched = !hit.target || (beat.bar == hit.target->bar && beat.beat == hit.target->beat
                                               && beat.offset == hit.target->offset);
    const auto outside = std::max(0.0, std::abs(error) - hit.tolerance);
    const auto within = targetMatched && outside <= epsilon;
    const auto misses = previous.misses + hit.priority * (std::max(0.0, outside - epsilon)
        + (targetMatched ? 0.0 : 1000000.0));
    const auto preference = previous.preference + changeCost(candidate, original, options, map, from, tick, elapsed)
        + hit.priority * 0.35 * std::abs(error) / std::max(1.0, hit.tolerance);
    if (next.size() == beamWidth && std::tie(misses, preference) >= std::tie(next.back().misses, next.back().preference))
        return;

    // Equivalent conductor paths can arise from clamped tempos or a repeated
    // meter choice. Keep beam space available for different musical positions.
    if (std::ranges::any_of(next, [&](const Candidate& entry) {
        return entry.hits.back().tick == tick && entry.cue.events == candidate.events;
    }))
        return;

    Candidate evaluation{std::move(candidate), previous.hits, misses, preference};
    evaluation.hits.push_back({hit.marker, tick, beat, frame, predicted, error, within, targetMatched});
    next.insert(std::ranges::upper_bound(next, evaluation, better), std::move(evaluation));
    if (next.size() > beamWidth)
        next.pop_back();
}

void extend(std::vector<Candidate>& next, const Candidate& previous, const Session& original,
            const SyncOptions& options, const SyncHit& hit)
{
    const auto frame = *original.event(hit.marker)->frame;
    const auto sourceTime = original.picture->secondsAt(frame);
    const auto from = previous.hits.empty() ? 0 : previous.hits.back().tick;
    const TimeMap before(previous.cue);
    const auto elapsed = sourceTime - before.secondsAt(from);
    const auto estimate = [&](double bpm) {
        const auto distance = std::clamp(elapsed * bpm / 60.0 * quarter, 0.0,
                                         static_cast<double>(endOfTimeline - 1 - from));
        return from + std::llround(distance);
    };
    const auto center = estimate(options.desired);

    for (const auto& [metered, change] : meterChoices(previous.cue, original, options, from, center, hit.target)) {
        const TimeMap timing(metered);
        for (const auto tick : hitPositions(timing, from, center, timing.tickAt(sourceTime),
                                            estimate(options.minimum), estimate(options.maximum), hit.target)) {
            if (tick < change)
                continue;
            if (baselineAllowed(metered, options, from, tick))
                consider(next, previous, metered, original, options, hit, frame, from, tick, elapsed);

            const auto spans = tempoSpans(original, options, from, tick);
            double fixedSeconds = 0, adjustableQuarters = 0;
            bool rangeConflict = false;
            for (const auto& span : spans) {
                const auto quarters = static_cast<double>(span.end - span.start) / quarter;
                if (span.fixed) {
                    fixedSeconds += quarters * 60.0 / span.bpm;
                    rangeConflict |= span.bpm < options.minimum - epsilon || span.bpm > options.maximum + epsilon;
                } else {
                    adjustableQuarters += quarters;
                }
            }
            if (rangeConflict)
                continue;
            if (adjustableQuarters == 0) {
                if (!spans.empty())
                    consider(next, previous, retime(metered, original, spans, from, tick, options.desired),
                             original, options, hit, frame, from, tick, elapsed);
                continue;
            }
            const auto toleranceSeconds = hit.tolerance * original.picture->rate.seconds(1);
            const auto bpmAt = [&](double time) {
                return std::clamp(time <= fixedSeconds ? options.maximum
                    : adjustableQuarters * 60.0 / (time - fixedSeconds), options.minimum, options.maximum);
            };
            const auto exact = bpmAt(elapsed);
            const auto preferred = std::clamp(options.desired, bpmAt(elapsed + toleranceSeconds),
                                               bpmAt(elapsed - toleranceSeconds));
            for (const auto bpm : {exact, preferred})
                consider(next, previous, retime(metered, original, spans, from, tick, bpm),
                         original, options, hit, frame, from, tick, elapsed);
        }
    }
}

std::string validateOptions(const Session& cue, const SyncOptions& options)
{
    if (!cue.picture || options.hits.empty())
        return "Select at least one frame-locked marker from the picture track.";
    if (!std::isfinite(options.minimum) || !std::isfinite(options.desired) || !std::isfinite(options.maximum)
        || options.minimum < 10 || options.maximum > 600
        || options.minimum > options.desired || options.desired > options.maximum)
        return "Enter ordered minimum, desired and maximum tempos between 10 and 600 BPM.";
    std::set<Id> ids;
    for (const auto& hit : options.hits) {
        const auto* marker = cue.event(hit.marker);
        if (!marker || !marker->frame || !ids.insert(hit.marker).second || !std::isfinite(hit.tolerance)
            || hit.tolerance < 0 || hit.tolerance > 1000 || hit.priority < 1 || hit.priority > 4
            || cue.picture->secondsAt(*marker->frame) < 0)
            return "Each hit needs a unique frame-locked marker at or after cue zero, a priority and a 0–1000 frame tolerance.";
        if (hit.target && (hit.target->bar < 1 || hit.target->beat < 1 || hit.target->beat > 32
                           || hit.target->offset < 0 || hit.target->offset >= 4 * quarter))
            return "Each optional target needs a positive bar and a beat from 1 to 32.";
    }
    for (const auto& meter : options.meters)
        if (meter.numerator < 1 || meter.numerator > 32 || meter.denominator < 1 || meter.denominator > 32
            || (meter.denominator & (meter.denominator - 1)) != 0)
            return "Allowed meters need 1–32 beats and power-of-two denominators up to 32.";
    for (const auto& lock : options.locks) {
        if (lock.start < 0 || lock.end > endOfTimeline || lock.end <= lock.start || (!lock.tempo && !lock.meter))
            return "Each lock needs a start, a later exclusive end and a conductor lane.";
        if (lock.tempo) {
            const auto inRange = [&](double bpm) { return bpm >= options.minimum - epsilon && bpm <= options.maximum + epsilon; };
            if (!inRange(activeEvent(cue, Lane::tempo, lock.start).bpm)
                || std::ranges::any_of(cue.events, [&](const auto& event) {
                    return event.lane == Lane::tempo && event.tick > lock.start && event.tick < lock.end
                        && !inRange(event.bpm);
                }))
                return "A locked tempo falls outside the requested tempo limits.";
        }
    }
    return {};
}
} // namespace

SyncProposal calculateSync(const Session& original, const SyncOptions& options, const std::atomic_bool* cancel)
{
    SyncProposal proposal;
    if (const auto problem = validateOptions(original, options); !problem.empty()) {
        proposal.message = problem;
        return proposal;
    }
    auto hits = options.hits;
    std::stable_sort(hits.begin(), hits.end(), [&](const auto& a, const auto& b) {
        return original.event(a.marker)->frame < original.event(b.marker)->frame;
    });
    // Keep search copies small even when the cue contains large orchestral arrangements.
    Session conductor;
    conductor.picture = original.picture;
    conductor.nextId = original.nextId;
    std::ranges::copy_if(original.events, std::back_inserter(conductor.events), [](const auto& event) {
        return event.lane == Lane::tempo || event.lane == Lane::meter;
    });
    std::vector<Candidate> beam{{std::move(conductor)}};
    for (const auto& hit : hits) {
        std::vector<Candidate> next;
        for (const auto& candidate : beam) {
            if (cancel && cancel->load())
                return {};
            extend(next, candidate, original, options, hit);
        }
        if (next.empty()) {
            proposal.message = "The tempo bounds and locks leave no search candidates near the requested hits.";
            return proposal;
        }
        beam = std::move(next);
    }
    const auto& result = beam.front();
    // Re-evaluate every hit against the final map used by playback.
    const TimeMap map(result.cue);
    proposal.hits = result.hits;
    proposal.feasible = true;
    for (std::size_t i = 0; i < hits.size(); ++i) {
        auto& row = proposal.hits[i];
        row.beat = map.barBeatAt(row.tick);
        row.predictedFrame = original.picture->frameAt(map.secondsAt(row.tick));
        row.error = row.predictedFrame - static_cast<double>(row.targetFrame);
        const auto& target = hits[i].target;
        row.targetMatched = !target || (row.beat.bar == target->bar && row.beat.beat == target->beat
                                        && row.beat.offset == target->offset);
        row.within = row.targetMatched && std::abs(row.error) <= hits[i].tolerance + epsilon;
        proposal.feasible &= row.within;
    }
    proposal.message = proposal.feasible ? "All selected hits are within tolerance."
        : "No fit within the search limits. The closest proposal found shows the missed constraints.";
    proposal.conductor = result.cue.events;
    return proposal;
}

void applySync(Session& cue, const SyncProposal& proposal)
{
    if (!proposal.feasible)
        return;
    std::erase_if(cue.events, [](const auto& event) { return event.lane == Lane::tempo || event.lane == Lane::meter; });
    for (const auto& event : proposal.conductor) {
        cue.events.push_back(event);
        cue.nextId = std::max(cue.nextId, event.id + 1);
    }
    cue.sortEvents();
}

} // namespace daw
