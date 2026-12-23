// Loads the built .vst3 the way a DAW would. No audio device, no window.
//   HostCheck <path to Skipstone.vst3>
#include <juce_audio_processors/juce_audio_processors.h>
#include <cstdio>

int main (int argc, char** argv)
{
    if (argc < 2) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, argv[1]);
    if (found.isEmpty()) { std::puts ("FAIL no VST3 found in file"); return 1; }

    juce::String error;
    auto plugin = format.createInstanceFromDescription (*found[0], 48000.0, 512, error);
    if (plugin == nullptr) { std::printf ("FAIL %s\n", error.toRawUTF8()); return 1; }

    plugin->prepareToPlay (48000.0, 512);
    juce::AudioBuffer<float> buffer (juce::jmax (2, plugin->getTotalNumOutputChannels()), 512);
    juce::MidiBuffer midi;
    float echo = 0.0f;
    for (int block = 0; block < 100; ++block)
    {
        buffer.clear();
        if (block == 0) { buffer.setSample (0, 0, 0.5f); buffer.setSample (1, 0, 0.5f); }
        plugin->processBlock (buffer, midi);
        if (block > 0) echo = juce::jmax (echo, buffer.getMagnitude (0, 512));
    }
    plugin->releaseResources();

    std::printf ("ok   loaded \"%s\" (%s), %d parameters, editor %s, echo peak %.3f\n",
                 found[0]->name.toRawUTF8(), found[0]->category.toRawUTF8(), plugin->getParameters().size(),
                 plugin->hasEditor() ? "yes" : "no", echo);
    return echo > 0.05f ? 0 : 1;
}
