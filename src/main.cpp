#include "Workspace.h"

#include <algorithm>
#include <iostream>

#if SESSION_DAW_TESTS
int runMilestoneTests(const juce::File& artifacts, bool liveAudio);
int runMilestone2Tests(const juce::File& fixture, const juce::File& artifacts, bool benchmark);
int runMilestone3Tests(const juce::File& clips, const juce::File& instrument, const juce::File& artifacts,
                       bool requireSeekBudget);
int runMilestone4Tests(const juce::File& fixture, const juce::File& artifacts, bool nativeMidi);
int runMilestone5Tests(const juce::File& artifacts, bool nativePrint);
int runMilestone6Tests(const juce::File& fixture, const juce::File& gain, const juce::File& artifacts,
                       const juce::File& picture, const juce::File& reverb, const juce::File& additionalEffect);
int runScoringCueProof(const juce::File& artifacts, bool nativePrint);
#endif

namespace {
class SessionApplication final : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Session DAW"; }
    const juce::String getApplicationVersion() override { return SESSION_DAW_VERSION; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override
    {
        const auto args = getCommandLineParameterArray();
        if (args.size() == 3 && (args[0] == "--scan-vst3" || args[0] == "--scan-vst3-effects")) {
            setApplicationReturnValue(daw::InstrumentHost::scanWorker(juce::File(args[1]), juce::File(args[2]),
                                                                       args[0] == "--scan-vst3"));
            quit();
            return;
        }
        if (!args.isEmpty() && args[0] == "--check-picture") {
            if (args.size() != 2) {
                std::cerr << "Usage: Session DAW --check-picture <picture.mov or picture.mp4>\n";
                setApplicationReturnValue(2);
            } else {
                const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(args[1]);
                daw::PictureSource source;
                const auto result = daw::probePicture(file, source);
                if (result.failed()) {
                    std::cerr << result.getErrorMessage() << '\n';
                    setApplicationReturnValue(1);
                } else {
                    const auto& picture = source.picture;
                    std::cout << "FFmpeg: " << daw::ffmpegExecutable().toStdString() << '\n'
                              << picture.frames << " frames at " << picture.rate.numerator << '/'
                              << picture.rate.denominator << " fps, start timecode " << picture.startTimecode << '\n';
                }
            }
            quit();
            return;
        }
#if SESSION_DAW_TESTS
        const auto artifactsIndex = args.indexOf("--artifacts");
        const auto artifacts = artifactsIndex >= 0 && artifactsIndex + 1 < args.size()
            ? juce::File::getCurrentWorkingDirectory().getChildFile(args[artifactsIndex + 1]) : juce::File{};
        if (args.contains("--verify-scoring-cue")) {
            setApplicationReturnValue(runScoringCueProof(artifacts, args.contains("--native-print")));
            quit();
            return;
        }
        if (args.contains("--verify-milestone-5")) {
            setApplicationReturnValue(runMilestone5Tests(artifacts, args.contains("--native-print")));
            quit();
            return;
        }
        if (const auto test = args.indexOf("--verify-milestone-6"); test >= 0 && test + 2 < args.size()) {
            const auto path = [&](int i) {
                return i >= 0 && i < args.size() ? juce::File::getCurrentWorkingDirectory().getChildFile(args[i]) : juce::File{};
            };
            const auto option = [&](const char* name) {
                const auto i = args.indexOf(name);
                return i >= 0 ? path(i + 1) : juce::File{};
            };
            setApplicationReturnValue(runMilestone6Tests(path(test + 1), path(test + 2), artifacts,
                option("--picture"), option("--reverb"), option("--additional-effect")));
            quit();
            return;
        }
        if (const auto test = args.indexOf("--verify-milestone-4"); test >= 0 && test + 1 < args.size()) {
            const auto fixture = juce::File::getCurrentWorkingDirectory().getChildFile(args[test + 1]);
            const auto capture = juce::SystemStats::getEnvironmentVariable("SESSION_DAW_MIDI_ARTIFACTS", {});
            const auto review = artifacts == juce::File{} && capture.isNotEmpty() ? juce::File(capture) : artifacts;
            setApplicationReturnValue(runMilestone4Tests(fixture, review, args.contains("--live-midi")));
            quit();
            return;
        }
        if (args.contains("--verify-milestone-3")) {
            const auto readPath = [&](const char* option) {
                const auto i = args.indexOf(option);
                return i >= 0 && i + 1 < args.size()
                    ? juce::File::getCurrentWorkingDirectory().getChildFile(args[i + 1]) : juce::File{};
            };
            setApplicationReturnValue(runMilestone3Tests(readPath("--clips"), readPath("--instrument"), artifacts,
                                                         args.contains("--require-seek-budget")));
            quit();
            return;
        }
        if (const auto test = args.indexOf("--verify-milestone-2"); test >= 0 && test + 1 < args.size()) {
            const auto fixture = juce::File::getCurrentWorkingDirectory().getChildFile(args[test + 1]);
            setApplicationReturnValue(runMilestone2Tests(fixture, artifacts, args.contains("--benchmark")));
            quit();
            return;
        }
        if (args.contains("--verify-milestone-1")) {
            setApplicationReturnValue(runMilestoneTests(artifacts, args.contains("--verify-live-audio")));
            quit();
            return;
        }
#endif
        if (getCommandLineParameterArray().contains("--version")) {
            std::cout << "Session DAW " << getApplicationVersion() << '\n';
            quit();
            return;
        }
        window = std::make_unique<MainWindow>();
    }

    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override
    {
        if (window)
            window->closeButtonPressed();
        else
            quit();
    }

private:
    class MainWindow final : public juce::DocumentWindow {
    public:
        MainWindow() : DocumentWindow("Session DAW", daw::ui::background, allButtons)
        {
            setUsingNativeTitleBar(true);
            setResizable(true, false);
            setResizeLimits(960, 650, 2400, 1600);
            auto* workspace = new daw::Workspace();
            setContentOwned(workspace, true);
            if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) {
                const auto usable = display->userArea;
                centreWithSize(std::clamp(usable.getWidth() - 48, 960, 1280),
                               std::clamp(usable.getHeight() - 48, 650, 820));
            }
            setVisible(true);
            workspace->grabKeyboardFocus();
        }

        void closeButtonPressed() override
        {
            static_cast<daw::Workspace*>(getContentComponent())->requestClose([] { JUCEApplication::quit(); });
        }
    };
    std::unique_ptr<MainWindow> window;
};
} // namespace

START_JUCE_APPLICATION(SessionApplication)
