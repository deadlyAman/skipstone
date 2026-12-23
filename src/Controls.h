// Knobs and buttons that show path-traced frames.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <BinaryData.h>
#include "Layout.h"

namespace ui
{
inline juce::Image asset (const juce::String& name)
{
    int size = 0;
    if (auto* data = BinaryData::getNamedResource ((name + "_jpg").toRawUTF8(), size))
        return juce::ImageCache::getFromMemory (data, size);
    jassertfalse;
    return {};
}

inline juce::Font font (float height, bool bold = false)
{
   #if JUCE_MAC
    // Bahnschrift comes with Windows; macOS has its own cut of the same DIN lettering (bold only)
    juce::ignoreUnused (bold);
    return juce::Font (juce::FontOptions ("DIN Alternate", height, juce::Font::bold));
   #else
    return juce::Font (juce::FontOptions ("Bahnschrift", height, bold ? juce::Font::bold : juce::Font::plain));
   #endif
}

inline const juce::Colour blue { 0xff2b9bff }, cyan { 0xff45e6ff }, violet { 0xff9a7bff },
                          red { 0xffff3b42 }, orange { 0xffff8c2a }, ink { 0xffb9c6da }, dim { 0xff5b667a };

/** Opens the DAW's own right-click menu for a parameter (in FL Studio: create
    automation, link to controller, and so on). False if the host offers none. */
inline bool showHostMenu (juce::Component& source, juce::RangedAudioParameter& param, juce::Point<float> at)
{
    if (auto* editor = source.findParentComponentOfClass<juce::AudioProcessorEditor>())
        if (auto* host = editor->getHostContext())
            if (auto menu = host->getContextMenuForParameter (&param))
            {
                menu->showNativeMenu (editor->getLocalPoint (&source, at).roundToInt());
                return true;
            }
    return false;
}

class FilmKnob : public juce::Component, private juce::Timer
{
public:
    std::function<void (FilmKnob&, bool)> onPopup;   // show / hide value bubble

    FilmKnob (const layout::Knob& k, juce::RangedAudioParameter& param)
        : spec (k), parameter (param),
          attachment (param, [this] (float v) { position = parameter.convertTo0to1 (v); repaint();
                                                 if (popupShown && onPopup) onPopup (*this, true); })
    {
        setBounds (k.cx - k.half, k.cy - k.half, 2 * k.half, 2 * k.half);
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        setName (param.getName (64));
        attachment.sendInitialUpdate();
    }

    juce::String valueText() const { return parameter.getCurrentValueAsText(); }
    const layout::Knob spec;
    int parameterIndex() const { return parameter.getParameterIndex(); }

    /** Lamps on or off. Animated, they stutter into life like a tired tube. */
    void setPower (bool on, bool animate)
    {
        powered = on;
        if (! animate)
        {
            stopTimer();
            glow = on ? 1.0f : 0.0f;
            repaint();
            return;
        }
        step = spec.cx % 4 == 2 ? -3 : 0;   // the two knobs do not strike together
        startTimerHz (24);
    }

    bool isPowered() const { return powered; }

    void paint (juce::Graphics& g) override
    {
        const int frame = juce::jlimit (0, spec.frames - 1, juce::roundToInt (position * (float) (spec.frames - 1)));
        const auto name = "k_" + juce::String (spec.name) + "_" + juce::String (frame).paddedLeft ('0', 3);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        const float lamp = spec.powered ? glow : 1.0f;
        if (lamp < 1.0f)
            g.drawImage (asset (name + "_off"), getLocalBounds().toFloat());
        if (lamp > 0.0f)
        {
            // cross-fade between the two renders, so the flicker is real light
            g.setOpacity (lamp);
            g.drawImage (asset (name), getLocalBounds().toFloat());
        }
    }

    bool hitTest (int x, int y) override
    {
        const auto d = juce::Point<int> (x - spec.half, y - spec.half);
        return d.x * d.x + d.y * d.y <= spec.hitRadius * spec.hitRadius;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            popup (false);
            showHostMenu (*this, parameter, e.position);
            return;
        }
        dragValue = position;
        lastY = e.position.y;
        dragging = true;
        attachment.beginGesture();
        popup (true);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        const float range = e.mods.isShiftDown() ? 1400.0f : 220.0f;
        dragValue = juce::jlimit (0.0f, 1.0f, dragValue + (lastY - e.position.y) / range);
        lastY = e.position.y;
        attachment.setValueAsPartOfGesture (parameter.convertFrom0to1 (dragValue));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging) attachment.endGesture();
        dragging = false;
        popup (isMouseOver());
    }

    void mouseEnter (const juce::MouseEvent&) override { popup (true); }
    void mouseExit (const juce::MouseEvent&) override { if (! dragging) popup (false); }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;
        attachment.setValueAsCompleteGesture (parameter.convertFrom0to1 (parameter.getDefaultValue()));
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        const float dir = (w.deltaY > 0 ? 1.0f : -1.0f) * (w.isReversed ? -1.0f : 1.0f);
        const int steps = parameter.getNumSteps();
        const float step = (steps > 1 && steps <= 32) ? 1.0f / (float) (steps - 1) : 0.025f;
        const float next = juce::jlimit (0.0f, 1.0f, position + dir * step);
        attachment.setValueAsCompleteGesture (parameter.convertFrom0to1 (next));
    }

private:
    void timerCallback() override
    {
        static constexpr float strike[] = { 0.0f, 0.85f, 0.1f, 0.0f, 0.6f, 0.15f, 0.0f, 1.0f, 0.3f, 0.45f, 0.95f, 0.6f, 1.0f };
        static constexpr float die[]    = { 1.0f, 0.25f, 0.8f, 0.1f, 0.0f, 0.45f, 0.05f, 0.0f };
        const float* curve = powered ? strike : die;
        const int length = powered ? (int) std::size (strike) : (int) std::size (die);
        if (step >= 0)
            glow = curve[juce::jmin (step, length - 1)];
        repaint();
        if (++step >= length) stopTimer();
    }

    bool powered = false;
    float glow = 0.0f;
    int step = 0;

    void popup (bool show)
    {
        popupShown = show;
        if (onPopup) onPopup (*this, show);
    }

    juce::RangedAudioParameter& parameter;
    float position = 0.0f, dragValue = 0.0f, lastY = 0.0f;
    bool dragging = false, popupShown = false;
    juce::ParameterAttachment attachment;
};

class FilmButton : public juce::Component
{
public:
    std::function<void()> onClick;

    explicit FilmButton (const layout::Button& b) : spec (b)
    {
        setBounds (b.x, b.y, b.w, b.h);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setName (b.name);
    }

    /** Cycle a bool or choice parameter on click. */
    void attach (juce::RangedAudioParameter& param)
    {
        parameter = &param;
        attachment = std::make_unique<juce::ParameterAttachment> (param, [this] (float v) { setState (juce::roundToInt (v)); });
        attachment->sendInitialUpdate();
    }

    void setState (int s)
    {
        state = s;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto img = asset ("b_" + juce::String (spec.name) + "_" + juce::String (juce::jlimit (0, spec.states - 1, state)));
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (img, getLocalBounds().toFloat());
        if (isMouseOver())
        {
            g.setColour (juce::Colours::white.withAlpha (isMouseButtonDown() ? 0.09f : 0.045f));
            g.fillRoundedRectangle (getLocalBounds().reduced (layout::buttonPad + 2).toFloat(), 6.0f);
        }
    }

    bool hitTest (int x, int y) override
    {
        return getLocalBounds().reduced (layout::buttonPad - 3).contains (x, y);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override { repaint(); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        repaint();
        if (! hitTest (e.x, e.y)) return;
        if (e.mods.isPopupMenu())
        {
            if (parameter != nullptr) showHostMenu (*this, *parameter, e.position);
            return;
        }
        if (attachment != nullptr)
            attachment->setValueAsCompleteGesture ((float) ((state + 1) % spec.states));
        if (onClick) onClick();
    }

    const layout::Button spec;
    int parameterIndex() const { return parameter != nullptr ? parameter->getParameterIndex() : -1; }

private:
    juce::RangedAudioParameter* parameter = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    int state = 0;
};
}
