#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cmath>

namespace
{
constexpr bool isInstrument = JucePlugin_IsSynth != 0;

class Fixture final : public juce::AudioProcessor
{
public:
    Fixture() : AudioProcessor(buses())
    {
        level = new juce::AudioParameterFloat({ "level", 1 }, "Level", 0.0f, 1.0f, 0.5f);
        addParameter(level);
        if constexpr (isInstrument)
        {
            delayFirstNote = new juce::AudioParameterBool({ "delayFirstNote", 1 }, "Delay First Note", false);
            addParameter(delayFirstNote);
        }
        else
        {
            latency = new juce::AudioParameterBool({"latency", 1}, "Latency Test", false);
            curve = new juce::AudioParameterBool({"curve", 1}, "Square Curve", false);
            addParameter(latency);
            addParameter(curve);
        }
    }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return isInstrument; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override
    {
        return new juce::GenericAudioProcessorEditor(*this);
    }

    void prepareToPlay(double newSampleRate, int) override
    {
        sampleRate = newSampleRate;
        voices.fill({});
        expression = 127;
        pedal = false;
        firstNotePending = delayFirstNote != nullptr && delayFirstNote->get();
        if constexpr (!isInstrument)
        {
            delaySamples = latency->get() ? delayLength : 0;
            setLatencySamples(delaySamples);
            delayed = {};
            writeIndex = 0;
        }
    }

    void releaseResources() override {}

    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        const auto gain = level->get();
        if constexpr (isInstrument)
        {
            audio.clear();
            if (firstNotePending)
            {
                for (const auto message : midi)
                    if (message.getMessage().isNoteOff())
                        firstNotePending = false;
                return;
            }
            int offset = 0;
            for (const auto event : midi)
            {
                render(audio, offset, event.samplePosition, gain);
                offset = event.samplePosition;
                const auto message = event.getMessage();
                if (message.isNoteOn())
                    voices[message.getNoteNumber()] = {0.0, true, true};
                else if (message.isNoteOff()) {
                    auto& voice = voices[message.getNoteNumber()];
                    voice.down = false;
                    voice.on &= pedal;
                } else if (message.isAllSoundOff() || message.isAllNotesOff()) {
                    voices.fill({});
                } else if (message.isControllerOfType(11)) {
                    expression = message.getControllerValue();
                } else if (message.isControllerOfType(64) || message.isControllerOfType(121)) {
                    pedal = message.isControllerOfType(64) && message.getControllerValue() >= 64;
                    if (!pedal)
                        for (auto& voice : voices)
                            voice.on &= voice.down;
                    if (message.isControllerOfType(121))
                        expression = 127;
                }
            }
            render(audio, offset, audio.getNumSamples(), gain);
        }
        else
        {
            for (int index = 0; index < audio.getNumSamples(); ++index)
            {
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                {
                    auto value = audio.getSample(channel, index) * gain;
                    if (curve->get())
                        value *= std::abs(value);
                    if (delaySamples)
                        std::swap(value, delayed[static_cast<std::size_t>(channel)][writeIndex]);
                    audio.setSample(channel, index, value);
                }
                if (++writeIndex == delayLength)
                    writeIndex = 0;
            }
        }
    }

    void getStateInformation(juce::MemoryBlock& destination) override
    {
        juce::MemoryOutputStream stream(destination, false);
        stream.writeFloat(level->get());
        if constexpr (isInstrument)
            stream.writeBool(delayFirstNote->get());
        else
        {
            stream.writeBool(latency->get());
            stream.writeBool(curve->get());
        }
    }

    void setStateInformation(const void* data, int size) override
    {
        if (size == sizeof(float) || size == sizeof(float) + (isInstrument ? 1 : 2))
        {
            juce::MemoryInputStream stream(data, static_cast<size_t>(size), false);
            const auto value = stream.readFloat();
            if (std::isfinite(value) && value >= 0.0f && value <= 1.0f)
                level->setValueNotifyingHost(value);
            if constexpr (isInstrument)
                delayFirstNote->setValueNotifyingHost(stream.readBool() ? 1.0f : 0.0f);
            else
            {
                latency->setValueNotifyingHost(stream.readBool() ? 1.0f : 0.0f);
                curve->setValueNotifyingHost(stream.readBool() ? 1.0f : 0.0f);
            }
        }
    }

private:
    static BusesProperties buses()
    {
        auto properties = BusesProperties().withOutput("Stereo", juce::AudioChannelSet::stereo(), true);
        if constexpr (!isInstrument)
            properties = properties.withInput("Stereo", juce::AudioChannelSet::stereo(), true);
        return properties;
    }

    void render(juce::AudioBuffer<float>& audio, int start, int end, float gain)
    {
        const auto turn = juce::MathConstants<double>::twoPi;
        for (int note = 0; note < static_cast<int>(voices.size()); ++note) {
            auto& voice = voices[note];
            if (!voice.on)
                continue;
            const auto step = turn * juce::MidiMessage::getMidiNoteInHertz(note) / sampleRate;
            for (int index = start; index < end; ++index) {
                const auto sample = static_cast<float>(std::sin(voice.phase)) * gain * (expression / 127.0f);
                voice.phase += step;
                if (voice.phase >= turn)
                    voice.phase -= turn;
                for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                    audio.addSample(channel, index, sample);
            }
        }
    }

    juce::AudioParameterFloat* level = nullptr;
    juce::AudioParameterBool* delayFirstNote = nullptr;
    juce::AudioParameterBool* latency = nullptr;
    juce::AudioParameterBool* curve = nullptr;
    static constexpr int delayLength = 3073;
    std::array<std::array<float, delayLength>, 2> delayed{};
    int delaySamples{}, writeIndex{};
    bool firstNotePending = false;
    double sampleRate = 48000;
    struct Voice { double phase{}; bool on{}, down{}; };
    std::array<Voice, 128> voices;
    int expression{127};
    bool pedal{};
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Fixture();
}
