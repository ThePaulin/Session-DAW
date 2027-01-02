#pragma once

#include "ScorePrint.h"

namespace daw {

void verifyProofPlayback(const Session&);
void verifyScorePlayback(const Session&, Tick cueEnd, const std::function<std::int64_t(Tick)>& sampleAt);
void verifyScoreSource(const Session&, const ScoreDocument&, const ScoreDocument&, std::size_t eventCount);
void verifyDenseProof(const juce::File&);

} // namespace daw
