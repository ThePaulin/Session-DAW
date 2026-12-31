#pragma once

#include "Project.h"
#include "Timeline.h"
#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>

namespace daw {

class DeviceClock final : public juce::AudioIODeviceCallback {
public:
    ClockReading read() const;
    void audioDeviceAboutToStart(juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const*, int, int,
                                          const juce::AudioIODeviceCallbackContext&) override;
private:
    void reset(double sampleRate);
#if SESSION_DAW_TESTS
    friend void verifyDeviceClock();
#endif
    std::atomic<std::int64_t> elapsedNanos{};
    std::atomic<bool> active{};
    std::int64_t baseNanos{}, samples{};
    double rate{};
};

class Workspace final : public juce::Component, private juce::Timer {
public:
    explicit Workspace(juce::File appData = TemplateLibrary::defaultAppData(), bool useAudio = true);
    ~Workspace() override;
    void requestClose(std::function<void()> close);
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

#if SESSION_DAW_TESTS
    void verifyInterface(const juce::File& artifacts);
#endif

private:
    using Action = std::function<void()>;
    using FileAction = std::function<void(const juce::File&)>;
    struct Inspector;
    class Theme;

    void timerCallback() override;
    void buildInspector();
    void refresh();
    void status(const juce::String&, bool error = false);
    void report(const juce::Result&, const juce::String& message);
    const Session& session() const { return history.session(); }
    bool edit(const std::string&, const std::function<void(Session&)>&);
    void undo(bool redo);
    void chooseSelection(Selection);
    void changeView(Timeline::View);
    void navigateEvent(int direction, std::optional<Lane> lane = Lane::marker);
    void locate();
    void seek(Tick, bool follow = false);
    void playPause();
    Tick currentTick();
    Session snapshot();
    void replace(Session, juce::File = {}, juce::String name = "Untitled Cue");
    bool saveProject(const juce::File&);
    bool openProject(const juce::File&);
    void startFrom(const TemplateChoice&);
    void protectEdits(Action);
    void save(bool saveAs = false, Action then = {});
    void open();
    void chooseFile(const juce::String& title, const juce::File& initial, const juce::String& filter,
                    int flags, FileAction);
    void chooseSaveFile(const juce::String& title, const juce::File& initial,
                        const juce::String& extension, FileAction);
    void showTemplates();
    void saveTemplate();
    void showResources();
    void addResource(ResourceKind);
    void relinkResource(Id);
    void addTrack();
    void duplicateTrack(Id);
    void moveTrack(Id, int direction);
    void addRegion(Id track, Tick tick);
    void updateRegion(Region);
    void duplicateRegion(Id);
    void addEvent(Lane, Tick);
    void removeSelected();
    void showItems();
    void showAddEvent();
    void menu(juce::PopupMenu, juce::Component&);

    std::unique_ptr<Theme> theme;
    TemplateLibrary templates;
    History history{factoryOrchestra()};
    Session saved = session();
    TimeMap timing{session()};
    Timeline timeline{session(), timing};
    DeviceClock clock;
    juce::AudioDeviceManager devices;
    Transport transport;
    Timeline::View view{Timeline::View::arrange};
    Tick displayedTick{};
    juce::File projectFile;
    juce::String cueName{"Untitled Cue"};
    juce::String clockError;
    bool audioEnabled{};
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Inspector> inspector;
    juce::Viewport inspectorViewport;
    juce::TooltipWindow tooltips{this, 600};

    juce::TextButton newButton{"New"}, openButton{"Open"}, saveButton{"Save"},
        templatesButton{"Templates"}, resourcesButton{"Resources"}, playButton{"Play"},
        startButton{"|<"}, previousButton{"< Marker"}, nextButton{"Marker >"},
        locateButton{"1.1"}, undoButton{"Undo"}, redoButton{"Redo"},
        addTrackButton{"+ Instrument"}, addRegionButton{"+ Region"}, addEventButton{"+ Event"},
        itemsButton{"Navigate"}, zoomOutButton{"-"}, zoomInButton{"+"};
    std::array<juce::TextButton, 4> tabs{juce::TextButton{"Arrange"}, juce::TextButton{"Edit"},
                                         juce::TextButton{"Score"}, juce::TextButton{"Space"}};
    juce::Label nameLabel, timeLabel, clockLabel, statusLabel;
};

} // namespace daw
