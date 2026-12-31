#pragma once

#include "Session.h"
#include <atomic>

namespace daw {

struct SyncMeter {
    int numerator{}, denominator{};
    bool operator==(const SyncMeter&) const = default;
};

struct SyncHit {
    Id marker{};
    double tolerance{1.0};
    int priority{2}; // 1 low, 2 normal, 4 high.
    std::optional<BarBeat> target;
};

struct SyncLock {
    Tick start{}, end{}; // Half-open interval in the original score.
    bool tempo{}, meter{};
};

struct SyncOptions {
    double minimum{75}, desired{120}, maximum{165};
    std::vector<SyncMeter> meters;
    std::vector<SyncHit> hits;
    std::vector<SyncLock> locks;
};

struct SyncResult {
    Id marker{};
    Tick tick{};
    BarBeat beat;
    Frame targetFrame{};
    double predictedFrame{}, error{};
    bool within{};
    bool targetMatched{};
};

struct SyncProposal {
    std::vector<Event> conductor;
    std::vector<SyncResult> hits;
    bool feasible{};
    std::string message;
};

SyncProposal calculateSync(const Session&, const SyncOptions&, const std::atomic_bool* cancel = nullptr);
void applySync(Session&, const SyncProposal&);

} // namespace daw
