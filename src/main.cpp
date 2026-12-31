#include "Workspace.h"

#include <algorithm>
#include <iostream>

#if SESSION_DAW_TESTS
int runMilestoneTests(const juce::File& artifacts, bool liveAudio);
#endif

namespace {
class SessionApplication final : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Session DAW"; }
    const juce::String getApplicationVersion() override { return SESSION_DAW_VERSION; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String&) override
    {
#if SESSION_DAW_TESTS
        const auto args = getCommandLineParameterArray();
        if (args.contains("--verify-milestone-1")) {
            const auto index = args.indexOf("--artifacts");
            const auto artifacts = index >= 0 && index + 1 < args.size()
                ? juce::File::getCurrentWorkingDirectory().getChildFile(args[index + 1]) : juce::File{};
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
