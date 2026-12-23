#include "PluginProcessor.h"
#include "PluginEditor.h"

const juce::StringArray SkipstoneProcessor::divisionNames {
    "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T",
    "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1/1"
};

double SkipstoneProcessor::divisionBeats (int index)
{
    static constexpr double beats[] = { 0.125, 1.0 / 6.0, 0.25, 1.0 / 3.0, 0.375, 0.5, 2.0 / 3.0,
                                        0.75, 1.0, 4.0 / 3.0, 1.5, 2.0, 3.0, 4.0 };
    return beats[juce::jlimit (0, 13, index)];
}

juce::AudioProcessorValueTreeState::ParameterLayout SkipstoneProcessor::createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    auto percent = [] (const String& id, const String& name, float def)
    {
        return std::make_unique<AudioParameterFloat> (
            ParameterID { id, 1 }, name, NormalisableRange<float> (0.0f, 1.0f), def,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; })
                .withValueFromStringFunction ([] (const String& s) { return s.getFloatValue() / 100.0f; }));
    };
    auto ranged = [] (const String& id, const String& name, NormalisableRange<float> range, float def,
                      const String& unit, int decimals)
    {
        return std::make_unique<AudioParameterFloat> (
            ParameterID { id, 1 }, name, range, def,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([unit, decimals] (float v, int)
                { return (decimals > 0 ? String (v, decimals) : String (roundToInt (v))) + " " + unit; })
                .withValueFromStringFunction ([] (const String& s) { return s.getFloatValue(); }));
    };
    auto logRange = [] (float lo, float hi)
    {
        NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (std::sqrt (lo * hi));
        return r;
    };
    auto boolean = [] (const String& id, const String& name, bool def)
    { return std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def); };
    auto choice = [] (const String& id, const String& name, const StringArray& c, int def)
    { return std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, c, def); };

    layout.add (choice ("time", "Time", divisionNames, 8));
    layout.add (boolean ("sync", "Tempo Sync", true));
    layout.add (ranged ("freems", "Free Time", logRange (10.0f, 2000.0f), 350.0f, "ms", 0));
    layout.add (std::make_unique<AudioParameterInt> (ParameterID { "count", 1 }, "Repeats", 1, skip::numTaps, 6));
    layout.add (percent ("decay", "Decay", 0.65f));
    layout.add (percent ("mix", "Mix", 0.35f));
    layout.add (ranged ("output", "Output", { -24.0f, 12.0f }, 0.0f, "dB", 1));
    layout.add (boolean ("ping", "Ping Pong", false));
    layout.add (percent ("width", "Ping Pong Width", 1.0f));
    layout.add (percent ("damp", "Damping", 0.25f));
    layout.add (ranged ("lowcut", "Low Cut", logRange (20.0f, 1500.0f), 20.0f, "Hz", 0));
    layout.add (ranged ("highcut", "High Cut", logRange (800.0f, 20000.0f), 20000.0f, "Hz", 0));
    layout.add (percent ("drive", "Drive", 0.0f));
    layout.add (percent ("wobble", "Wobble", 0.0f));
    layout.add (percent ("duck", "Duck", 0.0f));
    layout.add (boolean ("dbl", "Doubler", false));
    layout.add (percent ("dblamt", "Doubler Amount", 0.6f));
    layout.add (percent ("dbldetune", "Doubler Detune", 0.4f));
    layout.add (ranged ("dbltime", "Doubler Spread", { 6.0f, 40.0f }, 18.0f, "ms", 1));
    layout.add (choice ("target", "Doubler Applies To", { "Echoes", "Dry", "Both" }, 0));

    layout.add (boolean ("swell", "Swell", false));
    layout.add (percent ("washlen", "Swell Length", 0.65f));
    layout.add (percent ("washamt", "Swell Wash", 0.7f));
    layout.add (boolean ("bounce", "Bounce", false));
    layout.add (boolean ("reverse", "Reverse", false));
    layout.add (boolean ("climb", "Climb", false));
    layout.add (boolean ("invert", "Climb Invert", false));

    for (int k = 0; k < skip::numTaps; ++k)
    {
        const auto n = "Echo " + String (k + 1);
        layout.add (boolean (ids::on (k), n + " On", true));
        layout.add (ranged (ids::lvl (k), n + " Level", { -60.0f, 60.0f }, 0.0f, "dB", 1));
        layout.add (choice (ids::pan (k), n + " Pan", { "Auto", "Left", "Right" }, 0));
    }
    return layout;
}

SkipstoneProcessor::SkipstoneProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "SKIPSTONE", createLayout())
{
    auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
    p = { raw ("time"), raw ("sync"), raw ("freems"), raw ("count"), raw ("decay"), raw ("mix"),
          raw ("output"), raw ("ping"), raw ("width"), raw ("damp"), raw ("lowcut"), raw ("highcut"),
          raw ("drive"), raw ("wobble"), raw ("duck"), raw ("dbl"), raw ("dblamt"), raw ("dbldetune"),
          raw ("dbltime"), raw ("target"), raw ("swell"), raw ("washlen"), raw ("washamt"), raw ("bounce"), raw ("reverse"), raw ("climb"), raw ("invert"), {}, {}, {} };
    for (int k = 0; k < skip::numTaps; ++k)
    {
        p.on[(size_t) k] = raw (ids::on (k));
        p.lvl[(size_t) k] = raw (ids::lvl (k));
        p.pan[(size_t) k] = raw (ids::pan (k));
    }
}

float SkipstoneProcessor::value (const juce::String& id) const
{
    return apvts.getRawParameterValue (id)->load();
}

double SkipstoneProcessor::currentDelaySeconds() const
{
    if (p.sync->load() > 0.5f)
        return divisionBeats ((int) p.time->load()) * 60.0 / juce::jmax (20.0, bpm.load());
    return p.freeMs->load() * 0.001;
}

double SkipstoneProcessor::getTailLengthSeconds() const
{
    const double wash = p.swell->load() > 0.5f ? (double) skip::washSeconds (p.washlen->load()) : 0.0;
    const double last = skip::tapMultiple ((int) p.count->load() - 1, p.bounce->load() > 0.5f);
    const double backwards = p.reverse->load() > 0.5f ? juce::jmin (1.5, currentDelaySeconds()) : 0.0;
    return juce::jmin (skip::maxDelaySeconds, currentDelaySeconds() * last) + backwards + wash + 0.1;
}

skip::Settings SkipstoneProcessor::readSettings() const
{
    skip::Settings s;
    s.delaySeconds = currentDelaySeconds();
    s.count = (int) p.count->load();
    s.decay = p.decay->load();
    for (size_t k = 0; k < skip::numTaps; ++k)
    {
        s.on[k] = p.on[k]->load() > 0.5f;
        s.offsetDb[k] = p.lvl[k]->load();
        s.pan[k] = (int) p.pan[k]->load();
    }
    s.pingPong = p.ping->load() > 0.5f;
    s.width = p.width->load();
    s.mix = p.mix->load();
    s.outputDb = p.output->load();
    s.damp = p.damp->load();
    s.lowCutHz = p.lowcut->load();
    s.highCutHz = p.highcut->load();
    s.drive = p.drive->load();
    s.wobble = p.wobble->load();
    s.duck = p.duck->load();
    s.doubler = p.dbl->load() > 0.5f;
    s.dblAmount = p.dblamt->load();
    s.dblDetune = p.dbldetune->load();
    s.dblMs = p.dbltime->load();
    s.dblTarget = (int) p.target->load();
    s.swell = p.swell->load() > 0.5f;
    s.washLength = p.washlen->load();
    s.washAmount = p.washamt->load();
    s.bounce = p.bounce->load() > 0.5f;
    s.reverse = p.reverse->load() > 0.5f;
    s.climb = p.climb->load() > 0.5f;
    s.invert = p.invert->load() > 0.5f;
    return s;
}

void SkipstoneProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate);
    monoScratch.setSize (1, juce::jmax (samplesPerBlock, 8192));
}

bool SkipstoneProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo()
        && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void SkipstoneProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    if (auto* head = getPlayHead())
        if (auto pos = head->getPosition())
            if (auto hostBpm = pos->getBpm())
                bpm.store (*hostBpm);

    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2 || n == 0) return;
    if (getTotalNumInputChannels() == 1)
        buffer.copyFrom (1, 0, buffer, 0, 0, n);

    engine.process (buffer.getWritePointer (0), buffer.getWritePointer (1), n, readSettings());
}

void SkipstoneProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void SkipstoneProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* SkipstoneProcessor::createEditor() { return new SkipstoneEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SkipstoneProcessor(); }
