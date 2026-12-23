#include "PluginEditor.h"

namespace
{
void drawReadout (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& big, const juce::String& unit)
{
    const auto r = area.toFloat();
    const auto value = ui::font (19.0f, true);
    // soft halo behind the digits
    g.setFont (value);
    g.setColour (ui::blue.withAlpha (0.16f));
    for (auto d : { juce::Point<int> (-2, 0), { 2, 0 }, { 0, -2 }, { 0, 2 } })
        g.drawText (big, area.withTrimmedRight (unit.isEmpty() ? 0 : 36) + d, juce::Justification::centred);
    g.setColour (juce::Colour (0xffcfe8ff));
    g.drawText (big, area.withTrimmedRight (unit.isEmpty() ? 0 : 36), juce::Justification::centred);
    g.setFont (ui::font (10.5f));
    g.setColour (ui::blue.withAlpha (0.8f));
    g.drawText (unit, r.withTrimmedLeft (r.getWidth() - 46.0f).withTrimmedRight (6.0f), juce::Justification::centredRight);
}
}

void SkipstoneEditor::Canvas::paint (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (ui::asset ("bg_main"), juce::Rectangle<float> (0, 0, (float) layout::width, (float) layout::height));
    if (getHeight() > layout::height)
        g.drawImage (ui::asset ("bg_rack"), juce::Rectangle<float> (0, (float) layout::height, (float) layout::width, (float) layout::rackHeight));

    const bool sync = proc.value ("sync") > 0.5f;
    const auto ms = juce::String (juce::roundToInt (proc.currentDelaySeconds() * 1000.0));
    drawReadout (g, { layout::timeReadoutX, layout::timeReadoutY, layout::timeReadoutW, layout::timeReadoutH },
                 sync ? SkipstoneProcessor::divisionNames[(int) proc.value ("time")] : ms, sync ? "" : "ms");
    drawReadout (g, { layout::countReadoutX, layout::countReadoutY, layout::countReadoutW, layout::countReadoutH },
                 juce::String ((int) proc.value ("count")), "");
}

void SkipstoneEditor::Canvas::paintOverChildren (juce::Graphics& g)
{
    if (bubbleText.isEmpty()) return;
    const auto f = ui::font (13.0f, true);
    const float w = juce::GlyphArrangement::getStringWidth (f, bubbleText) + 20.0f;
    const juce::Rectangle<float> r ((float) bubbleAt.x - w * 0.5f, (float) bubbleAt.y - 10.0f, w, 20.0f);
    g.setColour (juce::Colour (0xf0080b12));
    g.fillRoundedRectangle (r, 5.0f);
    g.setColour (ui::blue.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 5.0f, 1.0f);
    g.setColour (juce::Colours::white);
    g.setFont (f);
    g.drawText (bubbleText, r, juce::Justification::centred);
}

SkipstoneEditor::SkipstoneEditor (SkipstoneProcessor& p)
    : AudioProcessorEditor (p), proc (p), canvas (p), display (p)
{
    addAndMakeVisible (canvas);
    canvas.addAndMakeVisible (display);

    for (const auto& k : layout::knobs)
    {
        const juce::String name (k.name);
        auto* knob = knobs.add (new ui::FilmKnob (k, *proc.apvts.getParameter (name)));
        knob->setTopLeftPosition (knob->getX(), knob->getY() + (k.rack ? layout::height : 0));
        if (name == "time")
        {
            timeKnob = knob;
            // same art, driving free milliseconds when tempo sync is off
            freeKnob = knobs.add (new ui::FilmKnob (k, *proc.apvts.getParameter ("freems")));
            canvas.addChildComponent (freeKnob);
        }
        else
        {
            knob->onPopup = [this] (ui::FilmKnob& source, bool show) { showBubble (source, show); };
        }
        canvas.addAndMakeVisible (knob);
    }

    for (const auto& b : layout::buttons)
    {
        const juce::String name (b.name);
        auto* button = buttons.add (new ui::FilmButton (b));
        button->setTopLeftPosition (b.x, b.y + (b.rack ? layout::height : 0));
        if (name == "rack")
            button->onClick = [this] { setRackOpen (! rackOpen); };
        else
            button->attach (*proc.apvts.getParameter (name));
        canvas.addAndMakeVisible (button);
    }

    rackOpen = (bool) proc.apvts.state.getProperty ("rackOpen", false);
    for (auto* b : buttons)
        if (juce::String (b->spec.name) == "rack") b->setState (rackOpen ? 1 : 0);

    const double saved = juce::jlimit (0.6, 2.0, (double) proc.apvts.state.getProperty ("uiScale", 1.0));
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) layout::width / designHeight());
    setResizeLimits (600, juce::roundToInt (0.6 * layout::height), 2000,
                     2 * (layout::height + layout::rackHeight));
    setSize (juce::roundToInt (layout::width * saved), juce::roundToInt (designHeight() * saved));

    updateLamps (false);
    timerCallback();
    startTimerHz (20);
}

void SkipstoneEditor::resized()
{
    const float s = (float) getWidth() / (float) layout::width;
    canvas.setBounds (0, 0, layout::width, designHeight());
    canvas.setTransform (juce::AffineTransform::scale (s));
    proc.apvts.state.setProperty ("uiScale", (double) s, nullptr);
}

void SkipstoneEditor::setRackOpen (bool shouldBeOpen)
{
    const double s = (double) getWidth() / layout::width;
    rackOpen = shouldBeOpen;
    proc.apvts.state.setProperty ("rackOpen", rackOpen, nullptr);
    for (auto* b : buttons)
        if (juce::String (b->spec.name) == "rack") b->setState (rackOpen ? 1 : 0);

    getConstrainer()->setFixedAspectRatio ((double) layout::width / designHeight());
    setSize (getWidth(), juce::roundToInt (designHeight() * s));
    resized();
    canvas.repaint();
}

int SkipstoneEditor::getControlParameterIndex (juce::Component& c)
{
    if (auto* k = dynamic_cast<ui::FilmKnob*> (&c)) return k->parameterIndex();
    if (auto* b = dynamic_cast<ui::FilmButton*> (&c)) return b->parameterIndex();
    return -1;
}

void SkipstoneEditor::showBubble (ui::FilmKnob& knob, bool show)
{
    if (show)
    {
        canvas.bubbleText = knob.getName().toUpperCase() + "  " + knob.valueText();
        // big knob has its own readout window; small ones get the bubble above them
        canvas.bubbleAt = { juce::jlimit (90, layout::width - 90, knob.getBounds().getCentreX()),
                            knob.getBounds().getCentreY() - knob.spec.hitRadius - 8 };
        if (knob.spec.half > 60)
            canvas.bubbleText.clear();
    }
    else
    {
        canvas.bubbleText.clear();
    }
    canvas.repaint();
}

void SkipstoneEditor::updateLamps (bool animate)
{
    const bool swell = proc.value ("swell") > 0.5f;
    for (auto* k : knobs)
        if (k->spec.powered && (! animate || k->isPowered() != swell))
            k->setPower (swell, animate);
}

void SkipstoneEditor::timerCallback()
{
    updateLamps (true);

    const bool sync = proc.value ("sync") > 0.5f;
    if (timeKnob->isVisible() != sync || freeKnob->isVisible() == sync)
    {
        timeKnob->setVisible (sync);
        freeKnob->setVisible (! sync);
    }

    // repaint the readout windows only when their text changes (host automation, tempo)
    const auto now = juce::String (sync ? 1 : 0) + "/" + juce::String (proc.value ("time")) + "/"
                   + juce::String (proc.currentDelaySeconds(), 4) + "/" + juce::String (proc.value ("count"));
    if (now != readouts)
    {
        readouts = now;
        canvas.repaint (layout::timeReadoutX, layout::timeReadoutY, layout::timeReadoutW, layout::timeReadoutH);
        canvas.repaint (layout::countReadoutX, layout::countReadoutY, layout::countReadoutW, layout::countReadoutH);
    }
}

void SkipstoneEditor::refresh()
{
    updateLamps (false);
    timerCallback();
    display.refresh();
    canvas.repaint();
}
