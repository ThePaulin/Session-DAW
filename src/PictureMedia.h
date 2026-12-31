#pragma once

#include "PictureTime.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <vector>

namespace daw {

struct PictureSource {
    Picture picture;
    int timebaseNumerator{}, timebaseDenominator{};
    std::vector<std::int64_t> timestamps;
    std::int64_t reorderLead{};
};

juce::Result probePicture(const juce::File&, PictureSource&, const std::atomic_bool* cancel = nullptr);
juce::String ffmpegExecutable();

class PicturePreview final : public juce::Component, private juce::AsyncUpdater {
public:
    using ProbeCallback = std::function<void(juce::Result, std::shared_ptr<const PictureSource>)>;
    PicturePreview();
    ~PicturePreview() override;
    void inspect(const juce::File&, ProbeCallback);
    void setSource(std::shared_ptr<const PictureSource>);
    void showFrame(std::optional<Frame>, bool playing, bool discontinuity = false);
    void paint(juce::Graphics&) override;
    void setMessage(juce::String);

    std::optional<Frame> shownFrame() const { return presentedFrame; }
    const juce::Image& shownImage() const { return image; }
    bool shownUsingNativeDecoder() const { return nativeFrame; }
    auto shownAt() const { return presentedAt; }
    const juce::String& failure() const { return error; }

private:
    void handleAsyncUpdate() override;
    struct Worker;
    std::unique_ptr<Worker> worker;
    std::optional<Frame> wantedFrame, presentedFrame;
    juce::Image image;
    std::chrono::steady_clock::time_point presentedAt;
    bool nativeFrame{};
    juce::String message{"Import a picture to start."}, error;
};

} // namespace daw
