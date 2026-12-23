// The editable echo display, composited with bloom over the path-traced glass.
#pragma once

#include "Controls.h"
#include "PluginProcessor.h"

namespace ui
{
class Display : public juce::Component, private juce::Timer
{
public:
    explicit Display (SkipstoneProcessor& p) : proc (p)
    {
        setBounds (layout::screenX, layout::screenY, layout::screenW, layout::screenH);
        setOpaque (true);
        const auto bg = asset ("bg_main");
        const int s = bg.getWidth() / layout::width;
        scale = juce::jmax (1, s);
        glass = bg.getClippedImage ({ layout::screenX * scale, layout::screenY * scale,
                                      layout::screenW * scale, layout::screenH * scale })
                  .convertedToFormat (juce::Image::ARGB).createCopy();
        layer = juce::Image (juce::Image::ARGB, glass.getWidth(), glass.getHeight(), true, juce::SoftwareImageType());
        frame = juce::Image (juce::Image::ARGB, glass.getWidth(), glass.getHeight(), true, juce::SoftwareImageType());
        render();
        startTimerHz (30);
    }

    /** Re-read parameters and redraw now (used by tests and after patterns). */
    void refresh() { render(); repaint(); }

    void paint (juce::Graphics& g) override
    {
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (frame, getLocalBounds().toFloat());
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto pos = e.position;
        drag = Drag::none;

        for (int i = 0; i < numChips; ++i)
            if (chipBounds (i).contains (pos)) { applyPattern (i); return; }

        const int k = columnAt (pos.x);
        if (k < 0) return;

        if (e.mods.isPopupMenu())
        {
            rightClick (k, pos);
            return;
        }

        if (pos.y >= powerY - 9 && pos.y < powerY + 9)
        {
            drag = Drag::power;
            paintOn = ! isOn (k);
            set (ids::on (k), paintOn ? 1.0f : 0.0f);
        }
        else if (pos.y >= panY - 8 && pos.y < panY + 9)
        {
            set (ids::pan (k), (float) (((int) proc.value (ids::pan (k)) + 1) % 3));
        }
        else if (pos.y > top - 14 && pos.y < powerY - 9)
        {
            if (e.getNumberOfClicks() > 1)
            {
                set (ids::lvl (k), 0.0f);
                set (ids::on (k), 1.0f);
            }
            else
            {
                drag = Drag::level;
                setLevel (k, pos.y);
            }
        }
        refresh();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int k = columnAt (e.position.x);
        if (k < 0 || drag == Drag::none) return;
        hover = k;
        if (drag == Drag::level) setLevel (k, e.position.y);
        else if (isOn (k) != paintOn) set (ids::on (k), paintOn ? 1.0f : 0.0f);
        refresh();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        for (auto& id : gestures)
            if (auto* param = proc.apvts.getParameter (id)) param->endChangeGesture();
        gestures.clear();
        drag = Drag::none;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int k = e.position.y < panY + 9 ? columnAt (e.position.x) : -1;
        int chip = -1;
        for (int i = 0; i < numChips; ++i)
            if (chipBounds (i).contains (e.position)) chip = i;
        setMouseCursor (k >= 0 || chip >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        if (k != hover || chip != hoverChip) { hover = k; hoverChip = chip; refresh(); }
    }

    void mouseExit (const juce::MouseEvent&) override { hover = hoverChip = -1; refresh(); }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        const int k = columnAt (e.position.x);
        if (k < 0) return;
        const float dir = (w.deltaY > 0 ? 1.0f : -1.0f) * (w.isReversed ? -1.0f : 1.0f);
        const float now = juce::Decibels::gainToDecibels (gainOf (k), -60.0f);
        const float want = juce::jlimit (-48.0f, 0.0f, now + dir * 1.5f);
        set (ids::lvl (k), want - curveDb (k));
        refresh();
    }

private:
    static constexpr float top = 46.0f, baseline = 206.0f, left = 40.0f, right = 530.0f;
    static constexpr float powerY = 220.0f, panY = 238.0f;
    static constexpr float mid = (top + baseline) * 0.5f, halfSpan = (baseline - top) * 0.5f - 3.0f;
    static constexpr int numChips = 7;
    enum class Drag { none, level, power };

    int count() const { return (int) proc.value ("count"); }
    bool split() const { return proc.value ("ping") > 0.5f; }
    bool isOn (int k) const { return proc.value (ids::on (k)) > 0.5f; }
    float gainOf (int k) const { return skip::tapGain (proc.value ("decay"), k, proc.value (ids::lvl (k)), swell()); }
    bool swell() const { return proc.value ("swell") > 0.5f; }
    float curveDb (int k) const { return swell() ? 0.0f : 20.0f * (float) k * std::log10 (skip::decayFactor (proc.value ("decay"))); }
    float slot() const { return (right - left) / (float) count(); }
    bool mode (const char* id) const { return proc.value (id) > 0.5f; }

    float centreX (int k) const
    {
        const float even = left + slot() * ((float) k + 0.5f);
        const int n = count();
        if (! mode ("bounce") || n < 2) return even;
        // mostly true to time, part evenly spread so the last skips stay clickable
        const double first = skip::tapMultiple (0, true), last = skip::tapMultiple (n - 1, true);
        const float timed = left + slot() * 0.5f
                          + (right - left - slot()) * (float) ((skip::tapMultiple (k, true) - first) / (last - first));
        return 0.6f * timed + 0.4f * even;
    }

    /** Room around column k. */
    float gapAt (int k) const
    {
        float gap = slot();
        if (k > 0) gap = juce::jmin (gap, centreX (k) - centreX (k - 1));
        if (k < count() - 1) gap = juce::jmin (gap, centreX (k + 1) - centreX (k));
        return gap;
    }

    int columnAt (float x) const
    {
        if (x < left || x >= right) return -1;
        int best = 0;
        for (int k = 1; k < count(); ++k)
            if (std::abs (x - centreX (k)) < std::abs (x - centreX (best)))
                best = k;
        return best;
    }

    static juce::Rectangle<float> chipBounds (int i)
    {
        static constexpr float x[] = { 14, 58, 106, 160, 236, 298, 468 };
        static constexpr float w[] = { 38, 42, 48, 70, 56, 80, 58 };
        return { x[i], 254.0f, w[i], 19.0f };
    }

    void set (const juce::String& id, float denormalised)
    {
        auto* param = proc.apvts.getParameter (id);
        const float v = param->convertTo0to1 (denormalised);
        if (drag != Drag::none)
        {
            if (! gestures.contains (id)) { gestures.add (id); param->beginChangeGesture(); }
            param->setValueNotifyingHost (v);
        }
        else
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (v);
            param->endChangeGesture();
        }
    }

    /** Host menu for whatever was right-clicked: the echo's level, switch or pan.
        Hosts without one keep the quick on/off toggle. */
    void rightClick (int k, juce::Point<float> pos)
    {
        const bool onPower = pos.y >= powerY - 9 && pos.y < powerY + 9;
        const bool onPan = pos.y >= panY - 8 && pos.y < panY + 9;
        const bool onLine = pos.y > top - 14 && pos.y < powerY - 9;
        if (! (onPower || onPan || onLine)) return;

        const auto id = onPower ? ids::on (k) : onPan ? ids::pan (k) : ids::lvl (k);
        if (! showHostMenu (*this, *proc.apvts.getParameter (id), pos) && ! onPan)
        {
            set (ids::on (k), isOn (k) ? 0.0f : 1.0f);
            refresh();
        }
    }

    void setLevel (int k, float y)
    {
        // ping pong: the screen is split, so volume is the distance from the centre line
        const float raw = split() ? std::abs (y - mid) / halfSpan : (baseline - y) / (baseline - top);
        const float h = juce::jlimit (0.01f, 1.0f, raw);
        set (ids::lvl (k), juce::Decibels::gainToDecibels (h) - curveDb (k));
        if (! isOn (k)) set (ids::on (k), 1.0f);
    }

    void applyPattern (int which)
    {
        const int n = count();
        bool alternated = true;
        for (int k = 0; k < n; ++k)
            alternated = alternated && (int) proc.value (ids::pan (k)) == (k % 2 == 0 ? 1 : 2);

        for (int k = 0; k < skip::numTaps; ++k)
        {
            switch (which)
            {
                case 0: set (ids::on (k), 1.0f); break;
                case 1: set (ids::on (k), k % 2 == 0 ? 1.0f : 0.0f); break;
                case 2: set (ids::on (k), k % 2 == 1 ? 1.0f : 0.0f); break;
                case 3: set (ids::on (k), k % 4 == 3 ? 0.0f : 1.0f); break;
                case 4:
                    set (ids::on (k), 1.0f);
                    set (ids::lvl (k), k < n ? juce::Decibels::gainToDecibels ((float) (k + 1) / (float) n) - curveDb (k) : 0.0f);
                    break;
                case 5: set (ids::pan (k), alternated ? 0.0f : (k % 2 == 0 ? 1.0f : 2.0f)); break;
                default:
                    set (ids::on (k), 1.0f); set (ids::lvl (k), 0.0f); set (ids::pan (k), 0.0f); break;
            }
        }
        refresh();
    }

    juce::Colour colourFor (float pan) const
    {
        if (swell())
            return pan < -0.05f ? juce::Colour (0xffffb445) : pan > 0.05f ? juce::Colour (0xffff6a2a) : orange;
        return pan < -0.05f ? cyan : pan > 0.05f ? violet : blue;
    }

    /** Everything that changes the picture, hashed, so idle frames cost nothing. */
    juce::int64 stateHash() const
    {
        juce::int64 h = count();
        auto mixIn = [&h] (float v) { h = h * 1000003 + (juce::int64) juce::roundToInt (v * 512.0f); };
        for (int k = 0; k < count(); ++k)
        {
            mixIn (proc.value (ids::on (k)));
            mixIn (proc.value (ids::lvl (k)));
            mixIn (proc.value (ids::pan (k)));
            mixIn (flash[(size_t) k]);
        }
        for (auto* id : { "decay", "time", "sync", "freems", "ping", "dbl", "width", "swell", "bounce", "reverse", "climb", "invert" })
            mixIn (proc.value (id));
        mixIn ((float) proc.bpm.load());
        return h;
    }

    void timerCallback() override
    {
        for (int k = 0; k < skip::numTaps; ++k)
        {
            const float in = proc.engine.meters[(size_t) k].exchange (0.0f);
            const float level = juce::jlimit (0.0f, 1.0f, std::sqrt (in) * 1.6f);
            auto& f = flash[(size_t) k];
            f = juce::jmax (level, f * 0.78f);
            if (f < 0.01f) f = 0.0f;
        }
        const auto h = stateHash();
        if (h != lastHash) { render(); repaint(); }
    }

    void render()
    {
        lastHash = stateHash();
        layer.clear (layer.getBounds());
        {
            juce::Graphics g (layer);
            g.addTransform (juce::AffineTransform::scale ((float) scale));
            drawContent (g);
        }
        composite();
    }

    void drawContent (juce::Graphics& g)
    {
        const int n = count();
        const bool sync = proc.value ("sync") > 0.5f;
        const bool ping = proc.value ("ping") > 0.5f;
        const float width = proc.value ("width");
        const double seconds = proc.currentDelaySeconds();

        // header
        g.setFont (font (15.0f, true));
        g.setColour (juce::Colour (0xffd8ecff));
        const auto timeText = sync ? SkipstoneProcessor::divisionNames[(int) proc.value ("time")]
                                   : juce::String ("FREE");
        g.drawText (timeText, 14, 8, 60, 20, juce::Justification::centredLeft);
        g.setFont (font (12.5f));
        g.setColour (dim.brighter (0.3f));
        auto info = juce::String (juce::roundToInt (seconds * 1000.0)) + " ms";
        if (sync) info << "   " << juce::String (proc.bpm.load(), 1) << " BPM";
        g.drawText (info, 66, 8, 200, 20, juce::Justification::centredLeft);

        auto tag = [&g] (const char* t, float x, float w, bool lit, juce::Colour on = blue)
        {
            g.setColour (lit ? on : juce::Colour (0xff1b2230));
            g.drawRoundedRectangle (x, 10.0f, w, 16.0f, 3.0f, 1.0f);
            g.setColour (lit ? on.interpolatedWith (juce::Colours::white, 0.7f) : juce::Colour (0xff323b4c));
            g.setFont (font (10.5f));
            g.drawText (t, juce::Rectangle<float> (x, 10.0f, w, 16.0f), juce::Justification::centred);
        };
        struct Mode { const char* id; const char* name; float width; juce::uint32 colour; };
        static constexpr Mode modes[] = { { "dbl", "DOUBLER", 54, 0xff2b9bff }, { "ping", "PING PONG", 62, 0xff2b9bff },
                                          { "swell", "SWELL", 42, 0xffff8c2a }, { "climb", "CLIMB", 40, 0xffff4f93 },
                                          { "reverse", "REVERSE", 52, 0xff9a6bff }, { "bounce", "BOUNCE", 48, 0xff3ddc84 } };
        float edge = 526.0f;
        for (const auto& m : modes)
            if (mode (m.id))
            {
                edge -= m.width;
                tag (m.name, edge, m.width, true, juce::Colour (m.colour));
                edge -= 4.0f;
            }

        const bool halves = split();

        // grid
        g.setColour (juce::Colour (0xff111826));
        for (float level : { 0.25f, 0.5f, 0.75f, 1.0f })
        {
            if (halves)
            {
                g.fillRect (14.0f, mid - level * halfSpan, 512.0f, 1.0f);
                g.fillRect (14.0f, mid + level * halfSpan, 512.0f, 1.0f);
            }
            else
                g.fillRect (14.0f, baseline - level * (baseline - top), 512.0f, 1.0f);
        }

        if (halves)
        {
            // white divider: left echoes grow up out of it, right echoes grow down
            g.setColour (juce::Colours::white);
            g.fillRect (8.0f, mid - 1.0f, 524.0f, 2.0f);
            g.setFont (font (30.0f, true));
            g.setColour (cyan);
            g.drawText ("L", juce::Rectangle<float> (8.0f, top, 30.0f, 32.0f), juce::Justification::centred);
            g.setColour (violet);
            g.drawText ("R", juce::Rectangle<float> (8.0f, baseline - 32.0f, 30.0f, 32.0f), juce::Justification::centred);
        }
        else
        {
            g.setColour (juce::Colour (0xff25406a));
            g.fillRect (14.0f, baseline, 512.0f, 1.0f);

            // the dry hit
            g.setColour (juce::Colour (0xff8a98b0));
            g.fillRoundedRectangle (20.0f, top, 5.0f, baseline - top, 2.5f);
            g.setFont (font (10.0f));
            g.drawText ("IN", 8, (int) powerY - 7, 30, 14, juce::Justification::centred);
        }

        if (swell())
        {
            // the wash: a haze that thickens toward the far echoes
            const float line = halves ? mid : baseline;
            g.setGradientFill ({ orange.withAlpha (0.0f), left, line, orange.withAlpha (0.24f), right, line, false });
            g.fillRect (left, line - (halves ? halfSpan : baseline - top), right - left,
                        halves ? 2.0f * halfSpan : baseline - top);
        }

        const float barW = juce::jlimit (6.0f, 20.0f, slot() * 0.36f);
        for (int k = 0; k < n; ++k)
        {
            const float x = centreX (k);
            const bool on = isOn (k);
            const int panSetting = (int) proc.value (ids::pan (k));
            const float pan = skip::tapPan (k, panSetting, ping, width);
            const float gain = gainOf (k);
            const float f = flash[(size_t) k];
            const auto col = colourFor (pan);

            if (k == hover)
            {
                g.setColour (juce::Colour (0x14406ab0));
                g.fillRect (x - gapAt (k) * 0.5f + 1.0f, top - 8.0f, gapAt (k) - 2.0f, panY + 8.0f - (top - 8.0f));
            }

            auto drawBar = [&] (float base, float direction, float span)
            {
                const float wide = juce::jmin (barW, juce::jmax (4.0f, gapAt (k) * 0.6f));
                const float barW = wide;   // narrower where bounce crowds the columns
                const float h = juce::jmax (3.0f, gain * span);
                const float tip = base - direction * h;
                const juce::Rectangle<float> bar (x - barW * 0.5f, juce::jmin (base, tip), barW, h);
                if (on)
                {
                    g.setGradientFill ({ col.withMultipliedBrightness (0.95f + 0.05f * f), x, tip,
                                         col.withAlpha (0.22f + 0.5f * f), x, base, false });
                    g.fillRoundedRectangle (bar, 3.0f);
                    // hot core: what makes the bloom read as light
                    g.setColour (col.interpolatedWith (juce::Colours::white, 0.55f + 0.45f * f).withAlpha (0.85f));
                    g.fillRoundedRectangle (bar.withSizeKeepingCentre (juce::jmax (2.0f, barW * (0.22f + 0.3f * f)), juce::jmax (1.0f, h - 2.0f)), 1.5f);
                    g.setColour (k == hover ? red : juce::Colours::white);
                    if (mode ("reverse"))
                    {
                        // the cap turns into a rewind arrow
                        juce::Path arrow;
                        const float a = juce::jmax (4.0f, barW * 0.55f);
                        arrow.addTriangle (x - a, tip, x + a * 0.7f, tip - a * 0.8f, x + a * 0.7f, tip + a * 0.8f);
                        g.fillPath (arrow);
                    }
                    else
                        g.fillRoundedRectangle (x - barW * 0.5f - 1.0f, tip - 2.0f, barW + 2.0f, 4.0f, 2.0f);

                    const int semis = skip::climbSemitones (k) * (mode ("invert") ? -1 : 1);
                    if (mode ("climb") && semis != 0 && gapAt (k) > 17.0f)
                    {
                        g.setColour (juce::Colour (0xffff5c9c));
                        g.setFont (font (9.0f, true));
                        g.drawText ((semis > 0 ? "+" : "") + juce::String (semis),
                                    juce::Rectangle<float> (x - 14.0f, direction > 0 ? tip - 16.0f : tip + 5.0f, 28.0f, 11.0f),
                                    juce::Justification::centred);
                    }
                }
                else
                {
                    juce::Path outline;
                    outline.addRoundedRectangle (bar, 3.0f);
                    const float dashes[] = { 3.0f, 3.0f };
                    juce::Path dashed;
                    juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
                    g.setColour (juce::Colour (0xff37435a));
                    g.fillPath (dashed);
                    if (k == hover)
                    {
                        g.setColour (red.withAlpha (0.8f));
                        g.fillRect (x - barW * 0.5f, tip - 1.0f, barW, 2.0f);
                    }
                }
            };

            if (! halves)
                drawBar (baseline, 1.0f, baseline - top);
            else
            {
                // a centred echo (width at zero) shows on both sides
                if (pan <= 0.05f)  drawBar (mid - 1.0f, 1.0f, halfSpan);
                if (pan >= -0.05f) drawBar (mid + 1.0f, -1.0f, halfSpan);
            }

            // on/off dot with the echo number
            const float r = juce::jmin (8.0f, gapAt (k) * 0.46f);
            const juce::Rectangle<float> dot (x - r, powerY - r, 2 * r, 2 * r);
            g.setColour (on ? col.withAlpha (0.28f) : juce::Colour (0xff0b0f17));
            g.fillEllipse (dot);
            g.setColour (on ? col : juce::Colour (0xff37435a));
            g.drawEllipse (dot, 1.2f);
            g.setColour (on ? juce::Colours::white : juce::Colour (0xff55617a));
            g.setFont (font (r < 7.0f ? 8.5f : n > 12 ? 9.0f : 10.5f));
            g.drawText (juce::String (k + 1), dot.expanded (3.0f, 0.0f), juce::Justification::centred);

            // pan cell: forced L/R is solid, ping-pong's automatic side is faint
            g.setFont (font (10.5f, panSetting != 0));
            g.setColour (panSetting != 0 ? col : (ping ? col.withAlpha (0.5f) : juce::Colour (0xff46526a)));
            const char* letter = pan < -0.05f ? "L" : pan > 0.05f ? "R" : "C";
            g.drawText (letter, juce::Rectangle<float> (x - 9.0f, panY - 7.0f, 18.0f, 14.0f), juce::Justification::centred);

            if (k == hover)
            {
                const auto db = on ? juce::String (juce::Decibels::gainToDecibels (gain, -60.0f), 1) + " dB" : juce::String ("OFF");
                const float tx = juce::jlimit (32.0f, 508.0f, x);
                g.setFont (font (11.0f));
                g.setColour (juce::Colours::white);
                g.drawText (db + "  " + juce::String (juce::roundToInt (seconds * 1000.0 * skip::tapMultiple (k, mode ("bounce")))) + " ms",
                            juce::Rectangle<float> (tx - 60.0f, 29.0f, 120.0f, 13.0f), juce::Justification::centred);
            }
        }

        static const char* names[] = { "ALL", "ODD", "EVEN", "SKIP 4TH", "RISE", "ALT L / R", "RESET" };
        g.setFont (font (10.5f));
        for (int i = 0; i < numChips; ++i)
        {
            const auto b = chipBounds (i);
            g.setColour (i == hoverChip ? juce::Colour (0x302b9bff) : juce::Colour (0x10406ab0));
            g.fillRoundedRectangle (b, 4.0f);
            g.setColour (i == hoverChip ? blue : juce::Colour (0xff22304a));
            g.drawRoundedRectangle (b, 4.0f, 1.0f);
            g.setColour (i == hoverChip ? juce::Colours::white : ink.withAlpha (0.75f));
            g.drawText (names[i], b, juce::Justification::centred);
        }
    }

    struct Glow
    {
        int w = 0, h = 0;
        std::vector<float> px, tmp;

        void blur (int radius)
        {
            tmp.resize (px.size());
            for (int pass = 0; pass < 2; ++pass)
            {
                sweep (px, tmp, w, h, 3, w * 3, radius);
                sweep (tmp, px, h, w, w * 3, 3, radius);
            }
        }

        static void sweep (const std::vector<float>& src, std::vector<float>& dst,
                           int length, int lines, int step, int lineStep, int r)
        {
            const float norm = 1.0f / (float) (2 * r + 1);
            for (int l = 0; l < lines; ++l)
                for (int c = 0; c < 3; ++c)
                {
                    const float* s = src.data() + l * lineStep + c;
                    float* d = dst.data() + l * lineStep + c;
                    float sum = 0.0f;
                    for (int i = -r; i <= r; ++i) sum += s[juce::jlimit (0, length - 1, i) * step];
                    for (int i = 0; i < length; ++i)
                    {
                        d[i * step] = sum * norm;
                        sum += s[juce::jmin (length - 1, i + r + 1) * step] - s[juce::jmax (0, i - r) * step];
                    }
                }
        }
    };

    void composite()
    {
        const int w = layer.getWidth(), h = layer.getHeight();
        constexpr int down = 4;
        tight.w = w / down; tight.h = h / down;
        tight.px.assign ((size_t) (tight.w * tight.h * 3), 0.0f);

        const juce::Image::BitmapData src (layer, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData bg (glass, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dst (frame, juce::Image::BitmapData::writeOnly);

        for (int y = 0; y < tight.h * down; ++y)
        {
            const auto* row = src.getLinePointer (y);
            for (int x = 0; x < tight.w * down; ++x)
            {
                const auto* p = row + x * src.pixelStride;
                float* acc = &tight.px[(size_t) (((y / down) * tight.w + x / down) * 3)];
                for (int c = 0; c < 3; ++c) acc[c] += (float) p[c] * (1.0f / (down * down));
            }
        }
        wide = tight;
        tight.blur (2);
        wide.blur (7);

        for (int y = 0; y < h; ++y)
        {
            const float gy = juce::jlimit (0.0f, (float) tight.h - 1.001f, ((float) y + 0.5f) / down - 0.5f);
            const int y0 = (int) gy;
            const float fy = gy - (float) y0;
            const auto* s = src.getLinePointer (y);
            const auto* b = bg.getLinePointer (y);
            auto* d = dst.getLinePointer (y);
            for (int x = 0; x < w; ++x)
            {
                const float gx = juce::jlimit (0.0f, (float) tight.w - 1.001f, ((float) x + 0.5f) / down - 0.5f);
                const int x0 = (int) gx;
                const float fx = gx - (float) x0;
                const size_t i = (size_t) ((y0 * tight.w + x0) * 3), j = i + (size_t) (tight.w * 3);
                const float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
                const auto* sp = s + x * src.pixelStride;
                const auto* bp = b + x * bg.pixelStride;
                auto* dp = d + x * dst.pixelStride;
                for (int c = 0; c < 3; ++c)
                {
                    const size_t ic = i + (size_t) c, jc = j + (size_t) c;
                    const float g1 = tight.px[ic] * w00 + tight.px[ic + 3] * w10 + tight.px[jc] * w01 + tight.px[jc + 3] * w11;
                    const float g2 = wide.px[ic] * w00 + wide.px[ic + 3] * w10 + wide.px[jc] * w01 + wide.px[jc + 3] * w11;
                    const float light = juce::jmin (255.0f, (float) sp[c] + g1 * 0.75f + g2 * 0.7f);
                    // screen blend keeps the rendered glass reflections on top
                    dp[c] = (juce::uint8) (255.0f - (255.0f - (float) bp[c]) * (255.0f - light) / 255.0f);
                }
                dp[3] = 255;
            }
        }
    }

    SkipstoneProcessor& proc;
    juce::Image glass, layer, frame;
    Glow tight, wide;
    std::array<float, skip::numTaps> flash {};
    juce::StringArray gestures;
    juce::int64 lastHash = 0;
    int scale = 2, hover = -1, hoverChip = -1;
    Drag drag = Drag::none;
    bool paintOn = false;
};
}
