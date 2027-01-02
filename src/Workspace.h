#pragma once

#include "Project.h"
#include "MidiInput.h"
#include "MixAudio.h"
#include "PictureMedia.h"
#include "SlotEditor.h"
#include "ScorePrint.h"
#include "Timeline.h"
#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>

namespace daw {

class DeviceClock final : public juce::AudioIODeviceCallback {
public:
    ClockReading read() const;
    AudioSetup setup() const;
    Playback* engine{};
    void audioDeviceAboutToStart(juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceIOCallbackWithContext(const float* const*, int, float* const*, int, int,
                                          const juce::AudioIODeviceCallbackContext&) override;
private:
    void reset(double sampleRate);
#if SESSION_DAW_TESTS
    friend void verifyDeviceClock();
    friend class Workspace;
    std::atomic<double> testOnset{};
    bool captureTestOnset{};
#endif
    std::atomic<std::int64_t> elapsedNanos{};
    std::atomic<bool> active{};
    std::atomic<double> deviceRate{48000};
    std::atomic<int> deviceBlock{256};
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
    void verifyMilestone2(const juce::File& instrument, const juce::File& artifacts, bool benchmark);
    void verifyMilestone3(const juce::File& clips, const juce::File& instrument, const juce::File& artifacts,
                          bool requireSeekBudget);
    void verifyMilestone4(const juce::File& fixture, const juce::File& artifacts, bool nativeMidi);
    void verifyMilestone5(const juce::File& artifacts, bool nativePrint);
    void verifyMilestone6(const juce::File& fixture, const juce::File& gain, const juce::File& artifacts,
                          const juce::File& picture, const juce::File& reverb, const juce::File& additionalEffect);
    void verifyScoringCue(const juce::File& artifacts, bool nativePrint);
#endif

private:
    using Action = std::function<void()>;
    using FileAction = std::function<void(const juce::File&)>;
    struct Inspector;
    class Theme;
    class PatchWindow;
    class EffectEditorWindow;
    class InspectorViewport final : public juce::Viewport {
        void paint(juce::Graphics&) override;
    };

    void timerCallback() override;
    void buildInspector();
    void updateInspectorVisibility();
    void buildNoteInspector(Inspector&, const Region&);
    void refresh();
    void status(const juce::String&, bool error = false);
    void report(const juce::Result&, const juce::String& message);
    const Session& session() const { return history.session(); }
    bool edit(const std::string&, const std::function<void(Session&)>&);
    void undo(bool redo);
    void chooseSelection(Selection);
    void chooseNotes(std::vector<Id>);
    void assignArticulation(Articulation);
    void showArticulations(juce::Component* anchor = nullptr);
    void buildScoreInspector(Inspector&);
    void scoreAction(int, juce::Component&);
    void scoreEditSelected(const std::string&, const std::function<void(Note&)>&);
    void selectScoreItem(const ScoreHit&, bool additive);
    void enterScoreNote(Id, Tick, int pitch, Tick length, int voice);
    void enterScoreRest(Id, Tick, Tick length, int voice);
    void removeScoreItem();
    void chooseScorePart(Id, bool selectTrack);
    void editScoreText(ScoreTextKind, std::optional<ScoreText> = {}, juce::String initial = {});
    void showScorePrint(juce::Component&);
    void showScorePreview(ScoreOutput, Id part);
    void printScore(const ScoreDocument&, juce::Component&);
    std::shared_ptr<const ScoreDocument> scoreDocument(ScoreOutput, Id) const;
    void showSlots(Id track);
    void chooseInstrument(Route, juce::Component&);
    void scanInstrument(Route, const juce::File&);
    void applyInstrument(Route, const juce::PluginDescription&);
    void setPatch(Route, std::optional<Patch>, const std::string& label);
    void openPatchEditor(Route);
    void closePatchEditor(bool saveState);
    void wireMix();
    void preparePlayback();
    void refreshRoomTone();
    void chooseRoomTone();
    void chooseEffect(const MixTarget&, juce::Component&, Id replacement = 0);
    void scanEffect(MixTarget, const juce::File&, Id replacement);
    void assignEffect(const MixTarget&, const juce::PluginDescription&, Id replacement);
    void effectMenu(MixTarget, Id, juce::Component&);
    void openEffectEditor(MixTarget, Id);
    void closeEffectEditor(bool saveState);
    void changeChannel(const MixTarget&, const std::string&, const std::function<void(MixChannel&)>&);
    void synchroniseAudio();
    bool primePlayback(Tick, bool active, bool rearm = false);
    void startPlayback(const ClockReading&);
    void changeView(Timeline::View);
    void navigateEvent(int direction, std::optional<Lane> lane = Lane::marker);
    void locate();
    void seek(Tick, bool follow = false);
    void seekSeconds(double, bool follow = false);
    void seekEvent(const Event&, bool follow = true);
    void displayPosition(double, bool follow, bool discontinuity = false);
    void updateReadouts(double, Tick);
    void setPlaybackPosition(double, bool playing);
    void importPicture(bool relink = false);
    void inspectPicture(const juce::File&, bool relink);
    void refreshPictureSource();
    void configurePicture(Inspector&);
    void removePicture();
    void scrubPicture(Tick);
    void stepPicture(int direction);
    void seekFrame(Frame);
    void locatePicture();
    void addPictureMarker();
    void showSync();
    void playPause();
    void toggleRecord();
    void finishRecord();
    void toggleArm(Id);
    void startMidiPorts();
    void scanMidi();
    void serviceMidi();
    void deliverMidi(const MidiDelivery&);
    void reportAllocation(const MidiAllocation&);
    void updateMonitorPlan();
    void replayMonitor();
    juce::String midiInputLabel(const Track&) const;
    void showMidi();
    void editMidiGroup(Id);
    void editPercussionMap(Id);
    void editChordWindow();
    void changeTrackInput(Id, const std::function<void(TrackInput&)>&);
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
    InstrumentHost instruments;
    EffectHost effects;
    std::shared_ptr<const RoomTone> roomTone;
    std::string roomTonePath;
    juce::String roomToneError;
    Playback playback;
    DeviceClock clock;
    AudioSetup audioSetup;
    juce::AudioDeviceManager devices;
    Transport transport;
    std::unique_ptr<ScorePreview> scorePreview;
    std::optional<ScoreHit> selectedScoreItem;
    bool editScoreLayout{};
    std::unique_ptr<MidiPorts> midiPorts;
    MidiRouter midiRouter;
    std::optional<MidiTake> take;
    MidiAllocation allocation;
    std::map<std::pair<Route, Id>, MidiDelivery> liveNotes;
    std::map<std::pair<Route, int>, MidiDelivery> liveControllers;
    Voices monitoredVoices;
    double nextMidiScan{};
    PicturePreview picturePreview;
    std::shared_ptr<const PictureSource> pictureSource;
    std::string requestedPicture;
    std::uint64_t pictureRequest{};
    std::uint64_t importRequest{};
    std::optional<Frame> requestedFrame;
    bool previewPlaying{};
    Timeline::View view{Timeline::View::arrange};
    Tick displayedTick{};
    juce::File projectFile;
    juce::String cueName{"Untitled Cue"};
    juce::String clockError;
    bool audioEnabled{};
    bool hadAudio{};
    bool inspectorOpen{true};
    bool spacePictureOpen{};
    double nextLookahead{}, startDeadline{};
    std::uint64_t cueGeneration{};
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<Inspector> inspector;
    std::unique_ptr<SlotEditor> slots;
    std::unique_ptr<PatchWindow> patchEditor;
    std::shared_ptr<EffectEditorWindow> effectEditor;
    juce::Component::SafePointer<juce::DialogWindow> syncWindow;
    InspectorViewport inspectorViewport;
    juce::TooltipWindow tooltips{this, 600};

    juce::TextButton newButton{"New"}, openButton{"Open"}, saveButton{"Save"},
        templatesButton{"Templates"}, resourcesButton{"Resources"}, playButton{"Play"},
        startButton{"|<"}, stopButton{"Stop"}, loopButton{"Loop"}, previousButton{"< Marker"}, nextButton{"Marker >"},
        locateButton{"1.1"}, undoButton{"Undo"}, redoButton{"Redo"},
        addTrackButton{"+ Instrument"}, addRegionButton{"+ Region"}, addEventButton{"+ Event"},
        itemsButton{"Navigate"}, noteButton{"Notes"}, articulationButton{"Articulation"},
        slotButton{"Slots"}, zoomOutButton{"-"}, zoomInButton{"+"},
        midiButton{"MIDI Inputs"}, recordButton{juce::String::fromUTF8("●")},
        scorePartButton{"Full Score"}, scorePrintButton{"Print..."};
    juce::TextButton syncButton{"Sync Points"}, inspectorButton{"Inspector"},
        frameBack{"<"}, frameForward{">"}, sourceCode{"--:--:--:--"};
    juce::Slider pictureScrubber{juce::Slider::LinearHorizontal, juce::Slider::NoTextBox};
    std::array<juce::TextButton, 4> tabs{juce::TextButton{"Arrange"}, juce::TextButton{"Edit"},
                                         juce::TextButton{"Score"}, juce::TextButton{"Space"}};
    juce::Label nameLabel, readouts, clockLabel, statusLabel;
};

} // namespace daw
