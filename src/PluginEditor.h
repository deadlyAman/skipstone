#pragma once

#include "Controls.h"
#include "Display.h"
#include "PluginProcessor.h"

class SkipstoneEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SkipstoneEditor (SkipstoneProcessor&);
    void resized() override;
    int getControlParameterIndex (juce::Component&) override;   // tells the DAW what is under the mouse
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

    void setRackOpen (bool shouldBeOpen);
    void refresh();   // pull everything from the processor now
    void updateLamps (bool animate);

private:
    /** Fixed-size design surface; the editor scales it. */
    struct Canvas : public juce::Component
    {
        explicit Canvas (SkipstoneProcessor& p) : proc (p) { setOpaque (true); }
        void paint (juce::Graphics&) override;
        void paintOverChildren (juce::Graphics&) override;
        SkipstoneProcessor& proc;
        juce::String bubbleText;
        juce::Point<int> bubbleAt;
    };

    void timerCallback() override;
    void showBubble (ui::FilmKnob&, bool);
    int designHeight() const { return layout::height + (rackOpen ? layout::rackHeight : 0); }

    SkipstoneProcessor& proc;
    Canvas canvas;
    ui::Display display;
    juce::OwnedArray<ui::FilmKnob> knobs;
    juce::OwnedArray<ui::FilmButton> buttons;
    ui::FilmKnob* timeKnob = nullptr;
    ui::FilmKnob* freeKnob = nullptr;
    bool rackOpen = false;
    juce::String readouts;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkipstoneEditor)
};
