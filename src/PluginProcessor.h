#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine.h"

namespace ids
{
inline juce::String on (int k)  { return "on"  + juce::String (k + 1); }
inline juce::String lvl (int k) { return "lvl" + juce::String (k + 1); }
inline juce::String pan (int k) { return "pan" + juce::String (k + 1); }
}

class SkipstoneProcessor : public juce::AudioProcessor
{
public:
    static const juce::StringArray divisionNames;
    static double divisionBeats (int index);

    SkipstoneProcessor();

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Skipstone"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    double currentDelaySeconds() const;
    float value (const juce::String& id) const;

    juce::AudioProcessorValueTreeState apvts;
    skip::Engine engine;
    std::atomic<double> bpm { 120.0 };

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    skip::Settings readSettings() const;

    struct Cache
    {
        std::atomic<float>* time; std::atomic<float>* sync; std::atomic<float>* freeMs;
        std::atomic<float>* count; std::atomic<float>* decay; std::atomic<float>* mix;
        std::atomic<float>* output; std::atomic<float>* ping; std::atomic<float>* width;
        std::atomic<float>* damp; std::atomic<float>* lowcut; std::atomic<float>* highcut;
        std::atomic<float>* drive; std::atomic<float>* wobble; std::atomic<float>* duck;
        std::atomic<float>* dbl; std::atomic<float>* dblamt; std::atomic<float>* dbldetune;
        std::atomic<float>* dbltime; std::atomic<float>* target; std::atomic<float>* swell; std::atomic<float>* washlen; std::atomic<float>* washamt; std::atomic<float>* bounce; std::atomic<float>* reverse; std::atomic<float>* climb; std::atomic<float>* invert;
        std::array<std::atomic<float>*, skip::numTaps> on, lvl, pan;
    } p;

    juce::AudioBuffer<float> monoScratch;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkipstoneProcessor)
};
