#include <juce_audio_processors/juce_audio_processors.h>
#if SESSION_DAW_FEASIBILITY_APP
#include <juce_audio_devices/juce_audio_devices.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>
#if !SESSION_DAW_FEASIBILITY_APP && JUCE_MAC
#include <sys/resource.h>
#elif !SESSION_DAW_FEASIBILITY_APP && JUCE_WINDOWS
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

namespace
{
constexpr int blockSize = 256;
constexpr double sampleRate = 48000;
constexpr float tolerance = 0.0001f;
using Clock = std::chrono::steady_clock;

void require(bool condition, std::string_view message)
{
    if (!condition)
        throw std::runtime_error(std::string(message));
}

class Host
{
public:
    Host()
    {
        formats.addFormat(std::make_unique<juce::VST3PluginFormat>());
    }

    juce::PluginDescription discover(const juce::File& bundle, bool instrument)
    {
        auto& format = *formats.getFormat(0);
        const auto path = bundle.getFullPathName();
        require(bundle.exists() && format.fileMightContainThisPluginType(path),
                "Expected a VST3 bundle at " + path.toStdString());

        juce::OwnedArray<juce::PluginDescription> descriptions;
        format.findAllTypesForFile(descriptions, path);
        for (const auto* description : descriptions)
        {
            if (description->isInstrument == instrument)
            {
                std::cout << "Discovered " << description->name << ' ' << description->version << '\n';
                return *description;
            }
        }
        throw std::runtime_error("Requested plug-in type was not discovered in " + path.toStdString());
    }

    std::unique_ptr<juce::AudioPluginInstance> open(const juce::PluginDescription& description)
    {
        juce::String error;
        auto instance = formats.createPluginInstance(description, sampleRate, blockSize, error);
        require(instance != nullptr, "Could not instantiate " + description.name.toStdString()
                                     + ": " + error.toStdString());
        instance->disableNonMainBuses();
        return instance;
    }

private:
    juce::AudioPluginFormatManager formats;
};

juce::File file(const char* path)
{
    return juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path));
}

void requireEditor(juce::AudioPluginInstance& plugin)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor(plugin.createEditorIfNeeded());
    require(editor && editor->getWidth() > 0 && editor->getHeight() > 0,
            "Plug-in editor did not initialize: " + plugin.getName().toStdString());
}

juce::AudioProcessorParameter& fixtureParameter(juce::AudioPluginInstance& plugin, const juce::String& name)
{
    for (auto* parameter : plugin.getParameters())
        if (parameter->getName(64) == name)
            return *parameter;
    throw std::runtime_error("Fixture is missing its " + name.toStdString() + " parameter");
}

juce::AudioProcessorParameter& level(juce::AudioPluginInstance& plugin)
{
    return fixtureParameter(plugin, "Level");
}

juce::MemoryBlock stateOf(juce::AudioPluginInstance& plugin)
{
    juce::MemoryBlock state;
    plugin.getStateInformation(state);
    require(state.getSize() > 0, "Plug-in returned an empty state: " + plugin.getName().toStdString());
    return state;
}

void restore(juce::AudioPluginInstance& plugin, const juce::MemoryBlock& state)
{
    require(state.getSize() > 0 && state.getSize() <= static_cast<size_t>(std::numeric_limits<int>::max()),
            "Invalid plug-in state size");
    plugin.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
}

void checkFixtureState(Host& host, const juce::PluginDescription& description,
                       juce::AudioPluginInstance& instance)
{
    auto independent = host.open(description);
    const auto initial = level(*independent).getValue();
    require(std::abs(initial - 0.25f) > tolerance, "Fixture default is indistinguishable from test state");
    level(instance).setValueNotifyingHost(0.25f);
    const auto saved = stateOf(instance);
    level(instance).setValueNotifyingHost(0.75f);
    require(std::abs(level(*independent).getValue() - initial) < tolerance,
            "Changing one instance modified the other instance");
    restore(*independent, saved);
    require(std::abs(level(*independent).getValue() - 0.25f) < tolerance,
            "A fresh instance did not restore the fixture level");
    require(std::abs(level(instance).getValue() - 0.75f) < tolerance,
            "Restoring one instance modified the other instance");
    restore(instance, saved);
}

struct RenderResult
{
    float dryPeak;
    float wetPeak;
    double p95Ms;
    double maxMs;
};

constexpr int renderBlocks = 375;

class PreparedProbe
{
public:
    PreparedProbe(juce::AudioPluginInstance& synth, juce::AudioPluginInstance& insert)
        : instrument(synth), effect(insert)
    {
        require(instrument.getTotalNumOutputChannels() >= 2 && effect.getTotalNumInputChannels() == 2
                    && effect.getTotalNumOutputChannels() == 2,
                "Probe needs a stereo effect and a stereo instrument output");
        instrument.setNonRealtime(true);
        effect.setNonRealtime(true);
        instrument.prepareToPlay(sampleRate, blockSize);
        effect.prepareToPlay(sampleRate, blockSize);
    }

    ~PreparedProbe()
    {
        effect.releaseResources();
        instrument.releaseResources();
    }

    RenderResult renderNote(bool fixtures, juce::AudioBuffer<float>* recording = nullptr);

private:
    juce::AudioPluginInstance& instrument;
    juce::AudioPluginInstance& effect;
};

RenderResult PreparedProbe::renderNote(bool fixtures, juce::AudioBuffer<float>* recording)
{
    const auto channels = instrument.getTotalNumOutputChannels();
    juce::AudioBuffer<float> instrumentAudio(std::max(channels, instrument.getTotalNumInputChannels()),
                                             blockSize);
    juce::AudioBuffer<float> effectAudio(2, blockSize);
    juce::MidiBuffer midi;
    juce::MidiBuffer noMidi;
    midi.ensureSize(64);
    std::vector<double> durationMs;
    durationMs.reserve(renderBlocks);
    float signalPeak = 0;
    float effectPeak = 0;
    float largestError = 0;
    float silentPeak = 0;

    for (int block = 0; block < renderBlocks; ++block)
    {
        instrumentAudio.clear();
        midi.clear();
        if (block == 1)
            midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(96)), 48);
        if (block == 188)
            midi.addEvent(juce::MidiMessage::noteOff(1, 60), 60);

        const auto started = Clock::now();
        instrument.processBlock(instrumentAudio, midi);
        for (int channel = 0; channel < 2; ++channel)
            effectAudio.copyFrom(channel, 0, instrumentAudio, channel, 0, blockSize);
        noMidi.clear();
        effect.processBlock(effectAudio, noMidi);
        durationMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - started).count());

        for (int channel = 0; channel < 2; ++channel)
        {
            if (recording != nullptr)
                recording->copyFrom(channel, block * blockSize, effectAudio, channel, 0, blockSize);
            for (int sample = 0; sample < blockSize; ++sample)
            {
                const auto dry = instrumentAudio.getSample(channel, sample);
                const auto wet = effectAudio.getSample(channel, sample);
                require(std::isfinite(dry) && std::isfinite(wet), "Plug-in produced a nonfinite sample");
                signalPeak = std::max(signalPeak, std::abs(dry));
                effectPeak = std::max(effectPeak, std::abs(wet));
                largestError = std::max(largestError, std::abs(wet - dry * 0.25f));
                if (block == 0 || block > 188 || (block == 1 && sample < 48)
                               || (block == 188 && sample >= 60))
                    silentPeak = std::max(silentPeak, std::abs(dry));
            }
        }
    }

    require(largestError < tolerance, "Effect output does not match 25% of the instrument signal");
    if (fixtures)
        require(silentPeak < tolerance, "Fixture audio leaked past its sample-accurate note boundaries");

    std::sort(durationMs.begin(), durationMs.end());
    const auto p95 = static_cast<size_t>(std::ceil(0.95 * durationMs.size())) - 1;
    return { signalPeak, effectPeak, durationMs[p95], durationMs.back() };
}

bool hasProcessedAudio(const RenderResult& result)
{
    return result.dryPeak > tolerance && result.wetPeak > tolerance;
}

RenderResult render(juce::AudioPluginInstance& instrument, juce::AudioPluginInstance& effect,
                    bool fixtures)
{
    PreparedProbe probe(instrument, effect);
    const auto result = probe.renderNote(fixtures);
    require(hasProcessedAudio(result), "MIDI did not produce processed audio");
    return result;
}

class EditorWindow final : public juce::DocumentWindow
{
public:
    EditorWindow(juce::String title, juce::AudioProcessorEditor* editor, std::function<void()> closed)
        : DocumentWindow(std::move(title), juce::Colours::black, DocumentWindow::closeButton),
          onClose(std::move(closed))
    {
        setUsingNativeTitleBar(true);
        setContentNonOwned(editor, true);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }

    void closeButtonPressed() override { onClose(); }

private:
    std::function<void()> onClose;
};

#if !SESSION_DAW_FEASIBILITY_APP
void capturePatch(Host& host, const juce::File& bundle, const juce::File& output)
{
    auto instance = host.open(host.discover(bundle, true));
    std::unique_ptr<juce::AudioProcessorEditor> editor(instance->createEditorIfNeeded());
    require(editor != nullptr, "Kontakt's editor did not initialize");
    {
        EditorWindow window("Load the Kontakt patch, then close this window to save", editor.get(),
                            [] { juce::MessageManager::getInstance()->stopDispatchLoop(); });
        juce::MessageManager::getInstance()->runDispatchLoop();
    }
    const auto state = stateOf(*instance);
    require(!output.exists() && output.create().wasOk(), "Choose a new, writable patch state file");
    require(output.replaceWithData(state.getData(), state.getSize()), "Could not write the patch state file");
    std::cout << "Saved " << state.getSize() << " bytes of state to " << output.getFullPathName() << '\n';
}

double peakMemoryMiB()
{
    constexpr double bytesPerMiB = 1024.0 * 1024.0;
#if JUCE_MAC
    struct rusage usage {};
    require(getrusage(RUSAGE_SELF, &usage) == 0, "Could not measure peak RSS");
    return static_cast<double>(usage.ru_maxrss) / bytesPerMiB;
#elif JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS usage {};
    require(GetProcessMemoryInfo(GetCurrentProcess(), &usage, sizeof(usage)) != 0,
            "Could not measure peak working set");
    return static_cast<double>(usage.PeakWorkingSetSize) / bytesPerMiB;
#else
    return 0.0;
#endif
}

void benchmark(Host& host, const juce::PluginDescription& instrumentType,
               const juce::PluginDescription& effectType, int activeChains)
{
    struct Chain
    {
        std::unique_ptr<juce::AudioPluginInstance> instrument;
        std::unique_ptr<juce::AudioPluginInstance> effect;
    };

    const auto startup = Clock::now();
    std::vector<Chain> chains;
    chains.reserve(static_cast<size_t>(activeChains));
    for (int index = 0; index < activeChains; ++index)
    {
        auto instrument = host.open(instrumentType);
        auto effect = host.open(effectType);
        instrument->prepareToPlay(sampleRate, blockSize);
        effect->prepareToPlay(sampleRate, blockSize);
        chains.push_back({ std::move(instrument), std::move(effect) });
    }
    const auto openMs = std::chrono::duration<double, std::milli>(Clock::now() - startup).count();

    juce::AudioBuffer<float> working(2, blockSize);
    juce::AudioBuffer<float> mix(2, blockSize);
    juce::MidiBuffer midi;
    juce::MidiBuffer noMidi;
    midi.ensureSize(64);
    std::vector<double> durationMs;
    durationMs.reserve(renderBlocks);
    double outputPeak = 0;
    for (int block = 0; block < renderBlocks; ++block)
    {
        const auto started = Clock::now();
        mix.clear();
        for (auto& chain : chains)
        {
            working.clear();
            midi.clear();
            if (block == 0)
                midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(96)), 0);
            chain.instrument->processBlock(working, midi);
            chain.effect->processBlock(working, noMidi);
            for (int channel = 0; channel < 2; ++channel)
                mix.addFrom(channel, 0, working, channel, 0, blockSize, 1.0f / activeChains);
        }
        durationMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - started).count());
        outputPeak = std::max(outputPeak, static_cast<double>(mix.getMagnitude(0, blockSize)));
    }

    const auto deadlineMs = 1000.0 * blockSize / sampleRate;
    std::sort(durationMs.begin(), durationMs.end());
    const auto p95 = static_cast<size_t>(std::ceil(0.95 * durationMs.size())) - 1;
    const auto overruns = std::count_if(durationMs.begin(), durationMs.end(),
                                        [deadlineMs](double value) { return value > deadlineMs; });
    require(outputPeak > tolerance, "Benchmark did not render the fixture note");
    std::cout << "active_chains=" << activeChains << " open_ms=" << openMs
              << " peak_memory_mib=" << peakMemoryMiB() << " block_p95_ms=" << durationMs[p95]
              << " block_max_ms=" << durationMs.back() << " overruns=" << overruns << '\n';
    for (auto& chain : chains)
    {
        chain.instrument->releaseResources();
        chain.effect->releaseResources();
    }
}
#endif
}

#if SESSION_DAW_FEASIBILITY_APP
namespace
{
juce::File packagedPlugin(const juce::String& name)
{
    const auto executable = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
#if JUCE_MAC
    const auto plugins = executable.getParentDirectory().getSiblingFile("PlugIns");
#else
    const auto plugins = executable.getSiblingFile("PlugIns");
#endif
    return plugins.getChildFile(name + ".vst3");
}

enum class PatchAction { load, loadFixture, recall, closeEditor, test };
enum class PatchEvent { connected, editor, saving, saved, recalled, waiting, passed, testFailed, failed, stopped };

constexpr auto workerArgument = "--kontakt-worker";
constexpr auto noteReadyTimeout = std::chrono::seconds(45);

// VST3 state and editor calls run on the plug-in host's UI thread. Keep that
// thread in a separate process so Session can repaint during those calls.
class PatchConnection final : public juce::InterprocessConnection
{
public:
    using Receive = std::function<void(juce::MemoryInputStream&)>;

    PatchConnection(Receive receive, std::function<void()> lost)
        : onReceive(std::move(receive)), onLost(std::move(lost)) {}

    ~PatchConnection() override { disconnect(-1, Notify::no); }

    void connectionMade() override {}
    void connectionLost() override { onLost(); }
    void messageReceived(const juce::MemoryBlock& data) override
    {
        if (data.getSize() > 0)
        {
            juce::MemoryInputStream message(data, false);
            onReceive(message);
        }
    }

private:
    Receive onReceive;
    std::function<void()> onLost;
};

class PatchClient final : private juce::Timer
{
public:
    using Receive = std::function<void(PatchEvent, juce::MemoryInputStream&)>;

    explicit PatchClient(Receive receive) : onReceive(std::move(receive)) {}
    ~PatchClient() override { stop(); }

    void request(PatchAction action, const juce::File& bundle = {}, const juce::File& state = {})
    {
        juce::MemoryOutputStream message;
        message.writeByte(static_cast<char>(action));
        message.writeString(bundle.getFullPathName());
        message.writeString(state.getFullPathName());

        if (!worker.isRunning() || connection == nullptr || !connected)
        {
            require(action == PatchAction::load || action == PatchAction::loadFixture || action == PatchAction::recall,
                    "Open or recall a patch before running the test.");
            start(message.getMemoryBlock());
        }
        else
        {
            require(connection->sendMessage(message.getMemoryBlock()),
                    "Kontakt host disconnected. Recall the patch to try again.");
        }
        deadline = Clock::now() + std::chrono::minutes(3);
    }

    void stop()
    {
        stopTimer();
        deadline.reset();
        connection.reset();
        if (worker.isRunning())
            worker.kill();
        connected = false;
    }

private:
    void start(const juce::MemoryBlock& request)
    {
        stop();
        pending = request;
        const auto pipe = "sessionKontakt" + juce::Uuid().toString();
        auto candidate = std::make_unique<PatchConnection>(
            [this](juce::MemoryInputStream& message) { receive(message); }, [] {});
        require(candidate->createPipe(pipe, -1, true), "Could not open the Kontakt host connection.");
        const auto executable = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        require(worker.start({ executable.getFullPathName(), workerArgument, pipe }, 0),
                "Could not start the Kontakt host.");
        connection = std::move(candidate);
        startTimer(250);
    }

    void receive(juce::MemoryInputStream& message)
    {
        if (!isTimerRunning())
            return;
        const auto event = static_cast<PatchEvent>(message.readByte());
        switch (event)
        {
            case PatchEvent::connected:
                connected = connection->sendMessage(pending);
                if (!connected)
                    reportStop("Could not send the patch request to the Kontakt host.");
                return;
            case PatchEvent::saving:
            case PatchEvent::waiting:
                deadline = Clock::now() + std::chrono::minutes(3);
                break;
            default:
                deadline.reset();
                break;
        }
        onReceive(event, message);
    }

    void timerCallback() override
    {
        if (!worker.isRunning())
            reportStop("Kontakt host closed. Load or recall the patch to try again.");
        else if (deadline && Clock::now() >= *deadline)
            reportStop("Kontakt did not finish the operation. Load or recall the patch to try again.");
    }

    void reportStop(const juce::String& description)
    {
        // Defer pipe destruction when this is called from a pipe callback.
        stopTimer();
        connected = false;
        if (worker.isRunning())
            worker.kill();
        juce::MemoryOutputStream data;
        data.writeString(description);
        const auto bytes = data.getMemoryBlock();
        juce::MemoryInputStream message(bytes, false);
        onReceive(PatchEvent::stopped, message);
    }

    Receive onReceive;
    juce::ChildProcess worker;
    std::unique_ptr<PatchConnection> connection;
    juce::MemoryBlock pending;
    std::optional<Clock::time_point> deadline;
    bool connected = false;
};

class KontaktWorker final : private juce::Timer
{
public:
    KontaktWorker()
        : connection([this](juce::MemoryInputStream& message) { receive(message); },
                     [] { juce::JUCEApplicationBase::quit(); }) {}

    bool connect(const juce::String& pipe)
    {
        if (!connection.connectToPipe(pipe, -1))
            return false;
        send(PatchEvent::connected);
        return true;
    }

private:
    void receive(juce::MemoryInputStream& message)
    {
        const auto action = static_cast<PatchAction>(message.readByte());
        try
        {
            switch (action)
            {
                case PatchAction::load:
                case PatchAction::loadFixture:
                case PatchAction::recall:
                {
                    const juce::File bundle(message.readString());
                    destination = juce::File(message.readString());
                    openPatch(bundle, action);
                    break;
                }
                case PatchAction::closeEditor:
                    finishEditor();
                    break;
                case PatchAction::test:
                    startTest();
                    break;
            }
        }
        catch (const std::exception& error)
        {
            send(action == PatchAction::test ? PatchEvent::testFailed : PatchEvent::failed,
                 juce::String::fromUTF8(error.what()));
        }
    }

    void openPatch(const juce::File& bundle, PatchAction action)
    {
        require(window == nullptr && probe == nullptr, "Kontakt is already handling a request.");
        recalled = action == PatchAction::recall;
        // Release the previous instance before opening a fresh one for recall.
        plugin.reset();
        auto candidate = host.open(host.discover(bundle, true));
        if (recalled)
        {
            juce::MemoryBlock state;
            require(destination.loadFileAsData(state), "Could not read the saved Kontakt state.");
            restore(*candidate, state);
        }
        if (action == PatchAction::loadFixture)
            fixtureParameter(*candidate, "Delay First Note").setValueNotifyingHost(1.0f);
        editor.reset(candidate->createEditorIfNeeded());
        require(editor != nullptr, "Kontakt could not create its editor.");
        plugin = std::move(candidate);
        const auto title = recalled ? "Verify the recalled patch, then close this window"
                                    : "Load the patch, then close this window to save it";
        window = std::make_unique<EditorWindow>(title, editor.get(), [this]
        {
            // Close from the event loop after the window's own callback returns.
            window->setVisible(false);
            juce::MessageManager::callAsync([this] { finishEditor(); });
        });
        window->toFront(true);
        send(PatchEvent::editor);
    }

    void finishEditor()
    {
        if (window == nullptr)
            return;

        if (!recalled)
            send(PatchEvent::saving);
        window.reset();
        editor.reset();
        if (recalled)
        {
            send(PatchEvent::recalled);
            return;
        }
        try
        {
            const auto state = stateOf(*plugin);
            require(destination.getParentDirectory().createDirectory().wasOk()
                        && destination.replaceWithData(state.getData(), state.getSize()),
                    "Could not save the Kontakt state.");
            plugin.reset();
            send(PatchEvent::saved);
        }
        catch (const std::exception& error)
        {
            send(PatchEvent::failed, juce::String::fromUTF8(error.what()));
        }
    }

    void startTest()
    {
        require(recalled && plugin != nullptr && window == nullptr && probe == nullptr,
                "Recall the patch before running the MIDI test.");
        effect = host.open(host.discover(packagedPlugin("Session Test Gain"), false));
        level(*effect).setValueNotifyingHost(0.25f);
        probe = std::make_unique<PreparedProbe>(*plugin, *effect);
        audio.setSize(2, renderBlocks * blockSize);
        testDeadline = Clock::now() + noteReadyTimeout;
        waitingForAudio = false;
        startTimer(500);
    }

    void timerCallback() override
    {
        try
        {
            const auto result = probe->renderNote(false, &audio);
            if (hasProcessedAudio(result))
            {
                finishTest();
                juce::MemoryOutputStream reply;
                reply.writeByte(static_cast<char>(PatchEvent::passed));
                reply.writeString("PASS  Kontakt responded to MIDI note 60 and the VST3 gain processed the signal.\n"
                                  "Input peak " + juce::String(result.dryPeak, 5)
                                  + "   Output peak " + juce::String(result.wetPeak, 5)
                                  + "   Offline block p95 " + juce::String(result.p95Ms, 3) + " ms");
                for (int channel = 0; channel < 2; ++channel)
                    reply.write(audio.getReadPointer(channel), sizeof(float) * audio.getNumSamples());
                connection.sendMessage(reply.getMemoryBlock());
            }
            else if (Clock::now() >= testDeadline)
            {
                finishTest();
                send(PatchEvent::testFailed, "Kontakt produced no audible test output within 45 seconds. "
                                            "Check that the patch is loaded and responds to MIDI note 60, then retry.");
            }
            else if (!waitingForAudio)
            {
                waitingForAudio = true;
                send(PatchEvent::waiting);
            }
        }
        catch (const std::exception& error)
        {
            finishTest();
            send(PatchEvent::testFailed, juce::String::fromUTF8(error.what()));
        }
    }

    void finishTest()
    {
        stopTimer();
        probe.reset();
        effect.reset();
    }

    void send(PatchEvent event, const juce::String& description = {})
    {
        juce::MemoryOutputStream reply;
        reply.writeByte(static_cast<char>(event));
        reply.writeString(description);
        connection.sendMessage(reply.getMemoryBlock());
    }

    // Disconnect before destroying the plug-in and window members.
    Host host;
    juce::File destination;
    std::unique_ptr<juce::AudioPluginInstance> plugin;
    std::unique_ptr<juce::AudioPluginInstance> effect;
    std::unique_ptr<PreparedProbe> probe;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    std::unique_ptr<EditorWindow> window;
    juce::AudioBuffer<float> audio;
    Clock::time_point testDeadline;
    bool recalled = false;
    bool waitingForAudio = false;
    PatchConnection connection;
};

void readProbeAudio(juce::MemoryInputStream& message, juce::AudioBuffer<float>& audio)
{
    constexpr auto samples = renderBlocks * blockSize;
    constexpr auto channelBytes = static_cast<int>(sizeof(float) * samples);
    require(message.getNumBytesRemaining() == 2 * channelBytes, "Kontakt test audio was incomplete.");
    audio.setSize(2, samples);
    for (int channel = 0; channel < 2; ++channel)
        require(message.read(audio.getWritePointer(channel), channelBytes) == channelBytes,
                "Could not read the Kontakt test audio.");
}

class FeasibilityPanel final : public juce::Component
{
public:
    FeasibilityPanel() : client([this](PatchEvent event, juce::MemoryInputStream& message)
    {
        handleEvent(event, message);
    })
    {
        path.setReadOnly(true);
        path.setTextToShowWhenEmpty("Select the installed Kontakt VST3 bundle", juce::Colours::grey);
        status.setJustificationType(juce::Justification::topLeft);
        status.setText("Select Kontakt, then load a patch that plays MIDI note 60.", juce::dontSendNotification);
        browse.onClick = [this] { chooseBundle(); };
        load.onClick = [this] { attempt([this] { openPatch(false); }); };
        recall.onClick = [this] { attempt([this] { openPatch(true); }); };
        test.onClick = [this] { attempt([this] { runTest(); }); };
        play.onClick = [this] { attempt([this] { playResult(); }); };
        juce::Component* controls[] { &browse, &load, &recall, &test, &play, &path, &status };
        for (auto* control : controls)
            addAndMakeVisible(control);
        addChildComponent(progress);
        progress.setPercentageDisplay(false);
        setSize(590, 235);
        updateControls();
    }

    ~FeasibilityPanel() override
    {
        devices.removeAudioCallback(&player);
        player.setSource(nullptr);
        transport.setSource(nullptr);
    }

    void resized() override
    {
        auto bounds = getLocalBounds().reduced(20);
        auto fileRow = bounds.removeFromTop(32);
        browse.setBounds(fileRow.removeFromRight(124));
        fileRow.removeFromRight(8);
        path.setBounds(fileRow);
        bounds.removeFromTop(12);
        auto actions = bounds.removeFromTop(32);
        const auto width = (actions.getWidth() + 8) / 4;
        for (auto* button : { &load, &recall, &test })
            button->setBounds(actions.removeFromLeft(width).withTrimmedRight(8));
        play.setBounds(actions);
        bounds.removeFromTop(16);
        progress.setBounds(bounds.removeFromTop(8));
        bounds.removeFromTop(8);
        status.setBounds(bounds);
    }

private:
    enum class Stage { idle, opening, editor, saving, ready, testing };

    template <typename Action>
    void attempt(Action action)
    {
        try
        {
            action();
        }
        catch (const std::exception& error)
        {
            status.setText(juce::String::fromUTF8(error.what()), juce::dontSendNotification);
        }
        updateControls();
    }

    void updateControls()
    {
        const auto idle = stage == Stage::idle || stage == Stage::ready;
        browse.setEnabled(idle && chooser == nullptr);
        load.setEnabled(idle && bundle.exists());
        recall.setEnabled(idle && bundle.exists() && stateFile().existsAsFile());
        test.setEnabled(stage == Stage::ready);
        play.setEnabled(idle && hasRecording);
        progress.setVisible(stage == Stage::opening || stage == Stage::saving || stage == Stage::testing);
    }

    juce::File stateFile() const
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("Session DAW Feasibility")
            .getChildFile(juce::String(bundle.getFullPathName().hashCode64()) + ".kontakt-state");
    }

    void chooseBundle()
    {
        auto search = juce::VST3PluginFormat().getDefaultLocationsToSearch();
        const auto initial = bundle.exists() ? bundle.getParentDirectory()
                           : search.getNumPaths() > 0 ? search[0] : juce::File();
        chooser = std::make_unique<juce::FileChooser>("Choose the Kontakt VST3 bundle", initial);
        chooser->launchAsync(juce::FileBrowserComponent::openMode
                             | juce::FileBrowserComponent::canSelectFiles
                             | juce::FileBrowserComponent::canSelectDirectories,
                             [this](const juce::FileChooser& finished)
        {
            const auto picked = finished.getResult();
            chooser.reset();
            if (picked.exists())
            {
                bundle = picked;
                client.stop();
                stage = Stage::idle;
                clearPlayback();
                path.setText(bundle.getFullPathName());
                status.setText("Load a middle-C patch, or recall the saved patch for this bundle.",
                               juce::dontSendNotification);
            }
            updateControls();
        });
        updateControls();
    }

    void openPatch(bool restorePatch)
    {
        clearPlayback();
        client.request(restorePatch ? PatchAction::recall : PatchAction::load, bundle, stateFile());
        stage = Stage::opening;
        status.setText(restorePatch ? "Recalling the Kontakt patch..." : "Opening Kontakt...",
                       juce::dontSendNotification);
    }

    void handleEvent(PatchEvent event, juce::MemoryInputStream& message)
    {
        const auto description = message.readString();
        attempt([this, event, &message, &description]
        {
            switch (event)
            {
                case PatchEvent::editor:
                    stage = Stage::editor;
                    status.setText("Close the Kontakt editor when you're ready to continue.", juce::dontSendNotification);
                    break;
                case PatchEvent::saving:
                    stage = Stage::saving;
                    status.setText("Saving the Kontakt patch...", juce::dontSendNotification);
                    break;
                case PatchEvent::saved:
                    stage = Stage::idle;
                    status.setText("Patch saved. Recall it to verify the patch in a fresh instance.",
                                   juce::dontSendNotification);
                    break;
                case PatchEvent::recalled:
                    stage = Stage::ready;
                    status.setText("Patch recalled. Run the MIDI test when you're ready.", juce::dontSendNotification);
                    break;
                case PatchEvent::waiting:
                    status.setText("Waiting for Kontakt to produce audio. The MIDI test will retry automatically...",
                                   juce::dontSendNotification);
                    break;
                case PatchEvent::passed:
                    stage = Stage::ready;
                    readProbeAudio(message, audio);
                    hasRecording = true;
                    status.setText(description, juce::dontSendNotification);
                    break;
                case PatchEvent::testFailed:
                    stage = Stage::ready;
                    status.setText(description, juce::dontSendNotification);
                    break;
                case PatchEvent::failed:
                case PatchEvent::stopped:
                    stage = Stage::idle;
                    status.setText(description, juce::dontSendNotification);
                    break;
                case PatchEvent::connected:
                    break;
            }
        });
    }

    void runTest()
    {
        clearPlayback();
        client.request(PatchAction::test);
        stage = Stage::testing;
        status.setText("Testing MIDI note 60...", juce::dontSendNotification);
    }

    void clearPlayback()
    {
        transport.setSource(nullptr);
        playback.reset();
        hasRecording = false;
    }

    void playResult()
    {
        if (devices.getCurrentAudioDevice() == nullptr)
        {
            const auto error = devices.initialiseWithDefaultDevices(0, 2);
            require(error.isEmpty(), error.toStdString());
            player.setSource(&transport);
            devices.addAudioCallback(&player);
        }
        transport.setSource(nullptr);
        playback = std::make_unique<juce::MemoryAudioSource>(audio, false);
        transport.setSource(playback.get(), 0, nullptr, sampleRate);
        transport.start();
    }

    juce::File bundle;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::AudioBuffer<float> audio;
    std::unique_ptr<juce::MemoryAudioSource> playback;
    juce::AudioTransportSource transport;
    juce::AudioSourcePlayer player;
    juce::AudioDeviceManager devices;
    bool hasRecording = false;
    Stage stage = Stage::idle;
    juce::TextEditor path;
    juce::Label status;
    juce::TextButton browse { "Browse Kontakt" };
    juce::TextButton load { "Load Patch" };
    juce::TextButton recall { "Recall Patch" };
    juce::TextButton test { "Run MIDI Test" };
    juce::TextButton play { "Play Result" };
    double unmeasuredProgress = -1.0;
    juce::ProgressBar progress { unmeasuredProgress };
    PatchClient client;
};

class WorkerRoundTrip final
{
public:
    explicit WorkerRoundTrip(std::function<void(int)> finished)
        : finish(std::move(finished)), client([this](PatchEvent event, juce::MemoryInputStream& message)
          { receive(event, message); }) {}

    void start()
    {
        client.request(PatchAction::loadFixture, packagedPlugin("Session Test Instrument"), state.getFile());
    }

private:
    void receive(PatchEvent event, juce::MemoryInputStream& message)
    {
        const auto description = message.readString();
        try
        {
            switch (event)
            {
                case PatchEvent::editor:
                    client.request(PatchAction::closeEditor);
                    break;
                case PatchEvent::saving:
                    sawSaving = true;
                    break;
                case PatchEvent::saved:
                    require(sawSaving && state.getFile().getSize() > 0, "Worker did not report saving a valid state");
                    client.request(PatchAction::recall, packagedPlugin("Session Test Instrument"), state.getFile());
                    break;
                case PatchEvent::recalled:
                    client.request(PatchAction::test);
                    break;
                case PatchEvent::passed:
                {
                    juce::AudioBuffer<float> result;
                    readProbeAudio(message, result);
                    require(sawWaiting && result.getMagnitude(0, result.getNumSamples()) > tolerance,
                            "Worker did not retry the fixture MIDI note after a silent attempt");
                    std::cout << "Kontakt worker save, recall and delayed MIDI fixture round trip passed\n";
                    finish(0);
                    break;
                }
                case PatchEvent::failed:
                case PatchEvent::testFailed:
                case PatchEvent::stopped:
                    throw std::runtime_error(description.toStdString());
                case PatchEvent::connected:
                    break;
                case PatchEvent::waiting:
                    sawWaiting = true;
                    break;
            }
        }
        catch (const std::exception& error)
        {
            std::cerr << error.what() << '\n';
            finish(1);
        }
    }

    std::function<void(int)> finish;
    juce::TemporaryFile state { ".kontakt-state" };
    PatchClient client;
    bool sawSaving = false;
    bool sawWaiting = false;
};

class FeasibilityApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Session DAW Feasibility"; }
    const juce::String getApplicationVersion() override { return SESSION_DAW_FEASIBILITY_VERSION; }

    void initialise(const juce::String& commandLine) override
    {
        const auto arguments = getCommandLineParameterArray();
        if (arguments.size() == 2 && arguments[0] == workerArgument)
        {
            worker = std::make_unique<KontaktWorker>();
            if (!worker->connect(arguments[1]))
            {
                setApplicationReturnValue(1);
                quit();
            }
            return;
        }

        if (commandLine == "--self-test")
        {
            try
            {
                Host host;
                const auto instrumentType = host.discover(packagedPlugin("Session Test Instrument"), true);
                const auto effectType = host.discover(packagedPlugin("Session Test Gain"), false);
                auto instrument = host.open(instrumentType);
                auto effect = host.open(effectType);
                requireEditor(*instrument);
                requireEditor(*effect);
                checkFixtureState(host, instrumentType, *instrument);
                checkFixtureState(host, effectType, *effect);
                render(*instrument, *effect, true);
                roundTrip = std::make_unique<WorkerRoundTrip>([this](int result)
                {
                    setApplicationReturnValue(result);
                    quit();
                });
                roundTrip->start();
            }
            catch (const std::exception& error)
            {
                std::cerr << error.what() << '\n';
                setApplicationReturnValue(1);
                quit();
            }
            return;
        }
        window = std::make_unique<MainWindow>(getApplicationName());
    }

    void shutdown() override
    {
        window.reset();
        roundTrip.reset();
        worker.reset();
    }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow(const juce::String& title)
            : DocumentWindow(title, juce::Colours::darkgrey, DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar(true);
            setContentOwned(new FeasibilityPanel(), true);
            centreWithSize(getWidth(), getHeight());
            setVisible(true);
        }
        void closeButtonPressed() override { juce::JUCEApplicationBase::quit(); }
    };

    std::unique_ptr<MainWindow> window;
    std::unique_ptr<WorkerRoundTrip> roundTrip;
    std::unique_ptr<KontaktWorker> worker;
};
}

START_JUCE_APPLICATION(FeasibilityApp)
#endif

#if !SESSION_DAW_FEASIBILITY_APP
int main(int argc, char** argv)
{
    try
    {
        juce::ScopedJuceInitialiser_GUI gui;
        Host host;
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if (mode == "--save-patch" && argc == 4)
        {
            capturePatch(host, file(argv[2]), file(argv[3]));
            return 0;
        }

        const bool fixtures = mode == "--fixtures";
        require(((fixtures || mode == "--benchmark") && argc == 4) || (mode == "--kontakt" && argc == 5),
                "Usage: session_daw_vst3_probe --fixtures INSTRUMENT EFFECT\n"
                "       session_daw_vst3_probe --benchmark INSTRUMENT EFFECT\n"
                "       session_daw_vst3_probe --save-patch KONTAKT STATE\n"
                "       session_daw_vst3_probe --kontakt KONTAKT EFFECT STATE");
        const auto instrumentDescription = host.discover(file(argv[2]), true);
        const auto effectDescription = host.discover(file(argv[3]), false);
        if (mode == "--benchmark")
        {
            std::cout << juce::SystemStats::getOperatingSystemName() << ", " << juce::SystemStats::getCpuModel()
                      << ", " << juce::SystemStats::getMemorySizeInMegabytes() << " MiB physical memory\n";
            for (const auto chains : { 1, 16, 48 })
                benchmark(host, instrumentDescription, effectDescription, chains);
            return 0;
        }
        auto instrument = host.open(instrumentDescription);
        auto effect = host.open(effectDescription);
        requireEditor(*instrument);
        requireEditor(*effect);
        checkFixtureState(host, effectDescription, *effect);
        if (fixtures)
        {
            checkFixtureState(host, instrumentDescription, *instrument);
        }
        else
        {
            juce::MemoryBlock patchState;
            require(file(argv[4]).loadFileAsData(patchState), "Could not read the Kontakt patch state");
            restore(*instrument, patchState);
        }
        const auto result = render(*instrument, *effect, fixtures);
        std::cout << "48000 Hz, 256 frames: peak " << result.dryPeak << ", processed peak " << result.wetPeak
                  << ", offline block p95 " << result.p95Ms << " ms, max " << result.maxMs << " ms\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
#endif
