#include <juce_audio_processors/juce_audio_processors.h>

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
        note = -1;
        phase = 0.0;
    }

    void releaseResources() override {}

    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        const auto gain = level->get();
        if constexpr (isInstrument)
        {
            audio.clear();
            int offset = 0;
            for (const auto event : midi)
            {
                render(audio, offset, event.samplePosition, gain);
                offset = event.samplePosition;
                const auto message = event.getMessage();
                if (message.isNoteOn())
                {
                    note = message.getNoteNumber();
                    phase = 0.0;
                }
                else if ((message.isNoteOff() && message.getNoteNumber() == note)
                         || message.isAllNotesOff())
                {
                    note = -1;
                }
            }
            render(audio, offset, audio.getNumSamples(), gain);
        }
        else
        {
            audio.applyGain(gain);
        }
    }

    void getStateInformation(juce::MemoryBlock& destination) override
    {
        juce::MemoryOutputStream(destination, false).writeFloat(level->get());
    }

    void setStateInformation(const void* data, int size) override
    {
        if (size == sizeof(float))
        {
            juce::MemoryInputStream stream(data, static_cast<size_t>(size), false);
            const auto value = stream.readFloat();
            if (std::isfinite(value) && value >= 0.0f && value <= 1.0f)
                level->setValueNotifyingHost(value);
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
        if (note < 0)
            return;

        const auto turn = juce::MathConstants<double>::twoPi;
        const auto step = turn * juce::MidiMessage::getMidiNoteInHertz(note) / sampleRate;
        for (int index = start; index < end; ++index)
        {
            const auto sample = static_cast<float>(std::sin(phase)) * gain;
            phase += step;
            if (phase >= turn)
                phase -= turn;
            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
                audio.setSample(channel, index, sample);
        }
    }

    juce::AudioParameterFloat* level = nullptr;
    double sampleRate = 48000;
    double phase = 0.0;
    int note = -1;
};
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new Fixture();
}
