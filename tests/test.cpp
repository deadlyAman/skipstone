// Offline checks. Nothing is played through an audio device and no window is shown.
//   SkipstoneTest [snapshotDir]
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <cstdio>

static int failures = 0;

static void check (bool ok, const juce::String& what)
{
    std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
    if (! ok) ++failures;
}

static void set (SkipstoneProcessor& p, const juce::String& id, float v)
{
    auto* param = p.apvts.getParameter (id);
    param->setValueNotifyingHost (param->convertTo0to1 (v));
}

// stands in for the DAW: records which parameter a menu was asked for
struct FakeHost : public juce::AudioProcessorEditorHostContext
{
    struct Menu : public juce::HostProvidedContextMenu
    {
        explicit Menu (FakeHost& h) : host (h) {}
        juce::PopupMenu getEquivalentPopupMenu() const override { return {}; }
        void showNativeMenu (juce::Point<int> pos) const override { host.shown = true; host.at = pos; }
        FakeHost& host;
    };

    std::unique_ptr<juce::HostProvidedContextMenu> getContextMenuForParameter (const juce::AudioProcessorParameter* p) const override
    {
        auto& self = const_cast<FakeHost&> (*this);
        if (auto* withId = dynamic_cast<const juce::AudioProcessorParameterWithID*> (p))
            self.asked = withId->paramID;
        return std::make_unique<Menu> (self);
    }

    bool take (const juce::String& id)
    {
        const bool ok = shown && asked == id;
        shown = false; asked.clear();
        return ok;
    }

    juce::String asked;
    juce::Point<int> at;
    bool shown = false;
};

static constexpr double sr = 48000.0;

// stereo impulse through the plugin; returns the rendered output
static juce::AudioBuffer<float> impulse (SkipstoneProcessor& p, double seconds, int block = 480, double at = 0.0)
{
    p.setRateAndBufferSizeDetails (sr, block);
    p.prepareToPlay (sr, block);
    juce::AudioBuffer<float> all (2, (int) (seconds * sr));
    all.clear();
    all.setSample (0, (int) (at * sr), 0.5f);
    all.setSample (1, (int) (at * sr), 0.5f);
    juce::MidiBuffer midi;
    for (int i = 0; i < all.getNumSamples(); i += block)
    {
        const int n = juce::jmin (block, all.getNumSamples() - i);
        juce::AudioBuffer<float> view (all.getArrayOfWritePointers(), 2, i, n);
        p.processBlock (view, midi);
    }
    return all;
}

static float peakNear (const juce::AudioBuffer<float>& b, int ch, double seconds)
{
    const int c = (int) std::llround (seconds * sr);
    return b.getMagnitude (ch, juce::jmax (0, c - 4), 9);
}

static void clean (SkipstoneProcessor& p)
{
    for (auto* param : p.getParameters())
        param->setValueNotifyingHost (param->getDefaultValue());
    set (p, "damp", 0.0f);
    set (p, "mix", 0.5f);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    SkipstoneProcessor p;

    {
        clean (p);
        set (p, "count", 6);
        const auto out = impulse (p, 4.0);
        const float f = skip::decayFactor (0.65f);
        bool timed = true;
        for (int k = 0; k < 6; ++k)
            timed = timed && std::abs (peakNear (out, 0, 0.5 * (k + 1)) - 0.5f * std::pow (f, (float) k)) < 0.01f;
        check (timed, "six 1/4 echoes at 120 BPM land on time with the decay curve");
        check (peakNear (out, 0, 3.5) < 1.0e-4f, "no seventh echo");
    }
    {
        clean (p);
        set (p, "count", 6);
        set (p, ids::on (3), 0.0f);
        const auto out = impulse (p, 4.0);
        check (peakNear (out, 0, 1.5) > 0.1f && peakNear (out, 0, 2.0) < 1.0e-4f && peakNear (out, 0, 2.5) > 0.05f,
               "switching off echo 4 leaves a gap and keeps 3 and 5");
    }
    {
        clean (p);
        set (p, ids::lvl (1), -12.0f);
        const auto out = impulse (p, 2.0);
        const float want = 0.5f * skip::tapGain (0.65f, 1, -12.0f);
        check (std::abs (peakNear (out, 0, 1.0) - want) < 0.005f, "per-echo level trim applies");
    }
    {
        clean (p);
        set (p, "ping", 1.0f);
        const auto out = impulse (p, 2.5);
        check (peakNear (out, 0, 0.5) > 0.2f && peakNear (out, 1, 0.5) < 1.0e-4f, "ping pong: echo 1 left only");
        check (peakNear (out, 1, 1.0) > 0.1f && peakNear (out, 0, 1.0) < 1.0e-4f, "ping pong: echo 2 right only");
    }
    {
        clean (p);
        set (p, ids::pan (2), 2.0f);
        const auto out = impulse (p, 2.5);
        check (std::abs (peakNear (out, 0, 0.5) - peakNear (out, 1, 0.5)) < 1.0e-4f
                   && peakNear (out, 0, 1.5) < 1.0e-4f && peakNear (out, 1, 1.5) > 0.1f,
               "single echo can be sent right while others stay centred");
    }
    {
        clean (p);
        set (p, "sync", 0.0f);
        set (p, "freems", 230.0f);
        const auto out = impulse (p, 1.0);
        check (peakNear (out, 0, 0.230) > 0.2f, "free time in ms");
    }
    {
        clean (p);
        set (p, "dbl", 1.0f);
        set (p, "target", 1.0f);
        const auto out = impulse (p, 1.0);
        check (out.getMagnitude (0, 240, 2400) > 0.05f, "doubler adds a copy to the dry signal");
    }
    {
        // swell: echoes hold their volume and melt into a wash that rings on
        auto energy = [] (const juce::AudioBuffer<float>& b, double from, double length)
        { return b.getRMSLevel (0, (int) (from * sr), (int) (length * sr)); };
        clean (p);
        set (p, "count", 6);
        const auto dryTail = impulse (p, 30.0);
        set (p, "swell", 1.0f);
        const auto out = impulse (p, 30.0);
        const float first = energy (out, 0.48, 0.3), last = energy (out, 2.98, 0.3);
        check (last > first * 0.7f, "swell: sixth echo is as loud as the first (" + juce::String (last / first, 2) + "x)");
        const float lateGap = energy (out, 2.65, 0.3), earlyGap = energy (out, 0.65, 0.3);
        check (lateGap > 0.15f * first && lateGap > 1.5f * earlyGap, "swell: gaps between far echoes fill in ("
               + juce::String (earlyGap / first, 2) + " -> " + juce::String (lateGap / first, 2) + ")");
        check (energy (dryTail, 4.0, 1.0) < 1.0e-5f && energy (out, 4.0, 1.0) > 0.08f * first,
               "swell: tail keeps ringing after the last echo (" + juce::String (energy (out, 4.0, 1.0) / first, 2) + ")");
        check (energy (out, 28.0, 2.0) < energy (out, 4.0, 1.0) * 0.05f, "swell: tail dies away");
        check (out.getMagnitude (0, out.getNumSamples()) < 1.5f, "swell: no build-up");
        set (p, "ping", 1.0f);
        const auto both = impulse (p, 2.0);
        check (both.getMagnitude (0, (int) (0.49 * sr), 960) > 2.0f * both.getMagnitude (1, (int) (0.49 * sr), 960),
               "swell + ping pong together");
    }
    {
        // held sound must not balloon: compare wet level with and without swell
        auto held = [&p] (bool swell, float length)
        {
            clean (p);
            set (p, "mix", 1.0f);
            set (p, "count", 16);
            set (p, "swell", swell ? 1.0f : 0.0f);
            set (p, "washlen", length);
            p.prepareToPlay (sr, 512);
            juce::AudioBuffer<float> buf (2, 512);
            juce::MidiBuffer midi;
            juce::Random rng (3);
            double in = 0.0, out = 0.0;
            float peak = 0.0f;
            for (int block = 0; block < 2400; ++block)
            {
                for (int i = 0; i < 512; ++i)
                {
                    const float v = 0.3f * (rng.nextFloat() - 0.5f);
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                    if (block >= 1600) in += v * v;
                }
                p.processBlock (buf, midi);
                if (block >= 1600)
                    for (int i = 0; i < 512; ++i) out += buf.getSample (0, i) * buf.getSample (0, i);
                peak = juce::jmax (peak, buf.getMagnitude (0, 512));
            }
            return std::pair<double, float> (10.0 * std::log10 (out / in), peak);
        };
        const auto plain = held (false, 0.65f), lush = held (true, 0.65f), longest = held (true, 1.0f);
        std::printf ("      held noise, wet vs input: plain %.1f dB, swell %.1f dB (peak %.2f), longest %.1f dB (peak %.2f)\n",
                     plain.first, lush.first, lush.second, longest.first, longest.second);
        check (lush.first < plain.first + 9.0 && longest.first < plain.first + 11.0 && longest.second < 2.5f,
               "swell: held sound stays under control");
    }
    {
        clean (p);
        set (p, "count", 6);
        set (p, "bounce", 1.0f);
        const auto out = impulse (p, 4.0);
        bool timed = true;
        for (int k = 0; k < 6; ++k)
            timed = timed && peakNear (out, 0, 0.5 * skip::tapMultiple (k, true)) > 0.02f;
        check (timed && peakNear (out, 0, 1.0) < 1.0e-4f, "bounce: echoes crowd together like a skipping stone");
    }
    {
        clean (p);
        set (p, "count", 1);
        set (p, "mix", 1.0f);
        set (p, "reverse", 1.0f);
        // a click 0.1 s into a 0.5 s block comes back mirrored (0.4 and 0.9 s), not at 0.6 s
        const auto back = impulse (p, 1.5, 480, 0.1);
        check (peakNear (back, 0, 0.4) > 0.1f && peakNear (back, 0, 0.9) > 0.05f && peakNear (back, 0, 0.6) < 1.0e-3f,
               "reverse: echoes are read backwards");
    }
    {
        // 440 Hz in, only the second echo on: what pitch comes out?
        auto strength = [&p] (double hz, bool climb, bool invert)
        {
            clean (p);
            set (p, "count", 2);
            set (p, "mix", 1.0f);
            set (p, ids::on (0), 0.0f);
            set (p, "climb", climb ? 1.0f : 0.0f);
            set (p, "invert", invert ? 1.0f : 0.0f);
            p.prepareToPlay (sr, 480);
            juce::AudioBuffer<float> buf (2, 480);
            juce::MidiBuffer midi;
            double re = 0.0, im = 0.0, phase = 0.0;
            for (int block = 0; block < 300; ++block)
            {
                for (int i = 0; i < 480; ++i)
                {
                    const float v = 0.4f * (float) std::sin (phase);
                    phase += juce::MathConstants<double>::twoPi * 440.0 / sr;
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                p.processBlock (buf, midi);
                if (block >= 200)
                    for (int i = 0; i < 480; ++i)
                    {
                        const double a = juce::MathConstants<double>::twoPi * hz * (block * 480 + i) / sr;
                        re += buf.getSample (0, i) * std::cos (a);
                        im += buf.getSample (0, i) * std::sin (a);
                    }
            }
            return std::hypot (re, im);
        };
        const double fifthUp = 440.0 * std::pow (2.0, 7.0 / 12.0), fifthDown = 440.0 * std::pow (2.0, -7.0 / 12.0);
        // grains put sidebands every 1/60 ms, so look at the nearest of those
        auto near = [&strength] (double hz, bool c, bool i)
        {
            double best = 0.0;
            for (double d = -12.0; d <= 12.0; d += 2.0) best = std::max (best, strength (hz + d, c, i));
            return best;
        };
        check (near (fifthUp, true, false) > 4.0 * near (440.0, true, false), "climb: second echo comes back a fifth higher");
        check (near (fifthDown, true, true) > 4.0 * near (440.0, true, true), "climb + INV: a fifth lower");
    }
    {
        // everything up, noise in, changing settings mid-stream
        clean (p);
        for (const char* id : { "drive", "wobble", "duck", "damp", "dbl", "ping", "swell", "decay", "washlen", "washamt", "bounce", "reverse", "climb" }) set (p, id, 1.0f);
        set (p, "target", 2.0f);
        set (p, "count", 16);
        p.prepareToPlay (sr, 512);
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        juce::Random rng (1);
        float peak = 0.0f;
        bool finite = true;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int block = 0; block < 2000; ++block)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i) buf.setSample (ch, i, rng.nextFloat() - 0.5f);
            if (block % 50 == 0) set (p, "time", (float) rng.nextInt (14));
            p.processBlock (buf, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 512; ++i)
                {
                    const float v = buf.getSample (ch, i);
                    finite = finite && std::isfinite (v);
                    peak = juce::jmax (peak, std::abs (v));
                }
        }
        const double ms = juce::Time::getMillisecondCounterHiRes() - start;
        check (finite && peak < 6.0f, "stress run stays finite and bounded (peak " + juce::String (peak, 2) + ")");
        check (true, "CPU: " + juce::String (100.0 * ms / (2000.0 * 512.0 / sr * 1000.0), 2) + " % of real time, all 16 echoes");
    }
    {
        clean (p);
        set (p, "count", 11);
        set (p, ids::on (4), 0.0f);
        juce::MemoryBlock state;
        p.getStateInformation (state);
        SkipstoneProcessor q;
        q.setStateInformation (state.getData(), (int) state.getSize());
        check (q.value ("count") == 11.0f && q.value (ids::on (4)) < 0.5f, "state round trip");
    }

    {
        // the screen is the main feature: drive it with synthetic mouse events
        clean (p);
        set (p, "count", 8);
        p.apvts.state.setProperty ("rackOpen", false, nullptr);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* canvas = ed->getChildComponent (0);
        auto* screen = canvas->getChildComponent (0);
        auto column = [] (int k) { return 40.0f + 490.0f / 8.0f * ((float) k + 0.5f); };
        auto event = [] (juce::Component* c, juce::Point<float> at, juce::Point<float> from, bool right, int clicks)
        {
            const auto now = juce::Time::getCurrentTime();
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at,
                                     juce::ModifierKeys (right ? juce::ModifierKeys::rightButtonModifier
                                                               : juce::ModifierKeys::leftButtonModifier),
                                     1.0f, 0.0f, 0.0f, 0.0f, 0.0f, c, c, now, from, now, clicks, at != from);
        };
        auto click = [&] (juce::Component* c, float x, float y, bool right = false, int clicks = 1)
        {
            const juce::Point<float> at (x, y);
            c->mouseDown (event (c, at, at, right, clicks));
            c->mouseUp (event (c, at, at, right, clicks));
        };
        auto drag = [&] (juce::Component* c, juce::Point<float> a, juce::Point<float> b)
        {
            c->mouseDown (event (c, a, a, false, 1));
            c->mouseDrag (event (c, b, a, false, 1));
            c->mouseUp (event (c, b, a, false, 1));
        };
        auto height = [&] (int k) { return skip::tapGain (p.value ("decay"), k, p.value (ids::lvl (k))); };

        for (auto* child : canvas->getChildren())
            if (child->getName() == "swell")
                click (child, (float) child->getWidth() * 0.5f, (float) child->getHeight() * 0.5f);
        check (p.value ("swell") > 0.5f && p.value ("ping") < 0.5f, "SWELL button turns swell on");
        set (p, "swell", 0.0f);
        click (screen, column (3), 220.0f);
        check (p.value (ids::on (3)) < 0.5f, "click dot 4: echo off");
        click (screen, column (3), 220.0f);
        check (p.value (ids::on (3)) > 0.5f, "click again: echo on");
        click (screen, column (1), 190.0f);
        check (std::abs (height (1) - 0.1f) < 0.02f, "click low on a line: quieter (" + juce::String (height (1), 2) + ")");
        drag (screen, { column (1), 190.0f }, { column (1), 66.0f });
        check (std::abs (height (1) - 0.875f) < 0.02f, "drag up: louder (" + juce::String (height (1), 2) + ")");
        click (screen, column (1), 120.0f, false, 2);
        check (p.value (ids::lvl (1)) == 0.0f, "double-click resets the line");
        click (screen, column (2), 120.0f, true);
        check (p.value (ids::on (2)) < 0.5f, "right-click: echo off");
        click (screen, column (4), 238.0f);
        check (p.value (ids::pan (4)) == 1.0f, "click letter: pan left");
        click (screen, 195.0f, 263.0f);   // SKIP 4TH chip
        check (p.value (ids::on (3)) < 0.5f && p.value (ids::on (7)) < 0.5f && p.value (ids::on (2)) > 0.5f, "SKIP 4TH chip");

        set (p, "ping", 1.0f);
        const float mid = 126.0f, half = 77.0f;
        click (screen, column (0), mid - 0.5f * half);
        check (std::abs (height (0) - 0.5f) < 0.02f, "ping pong: half way up the L side = half volume");
        click (screen, column (1), mid + 0.5f * half);
        check (std::abs (height (1) - 0.5f) < 0.02f, "ping pong: half way down the R side = half volume");

        juce::Component* decay = nullptr;
        juce::Component* settings = nullptr;
        for (auto* child : canvas->getChildren())
        {
            if (child->getName() == "Decay") decay = child;
            if (child->getName() == "rack") settings = child;
        }
        const float before = p.value ("decay");
        drag (decay, { 38.0f, 38.0f }, { 38.0f, 0.0f });
        check (p.value ("decay") > before + 0.1f, "dragging a knob turns it");
        const int closed = ed->getHeight();
        click (settings, (float) settings->getWidth() * 0.5f, (float) settings->getHeight() * 0.5f);
        check (ed->getHeight() > closed, "SETTINGS opens the rack");
        click (settings, (float) settings->getWidth() * 0.5f, (float) settings->getHeight() * 0.5f);
        check (ed->getHeight() == closed, "SETTINGS closes it again");
        // right-click opens the DAW's menu for that exact control
        FakeHost host;
        ed->setHostContext (&host);
        const float wasOn = p.value (ids::on (5)), wasDecay = p.value ("decay");
        click (decay, 38.0f, 38.0f, true);
        check (host.take ("decay") && p.value ("decay") == wasDecay, "right-click knob: DAW menu for it");
        check (host.at.getDistanceFrom ({ decay->getX() + 38, decay->getY() + 38 }) <= 1, "menu opens at the mouse");
        click (screen, column (5), 120.0f, true);
        check (host.take ("lvl6") && p.value (ids::on (5)) == wasOn, "right-click line: menu for that echo's level");
        click (screen, column (5), 220.0f, true);
        check (host.take ("on6"), "right-click dot: menu for its on/off");
        click (screen, column (5), 238.0f, true);
        check (host.take ("pan6"), "right-click letter: menu for its pan");
        for (auto* child : canvas->getChildren())
            if (child->getName() == "ping")
                click (child, (float) child->getWidth() * 0.5f, (float) child->getHeight() * 0.5f, true);
        check (host.take ("ping") && p.value ("ping") > 0.5f, "right-click button: menu, no toggle");
        check (ed->getControlParameterIndex (*decay) == p.apvts.getParameter ("decay")->getParameterIndex(),
               "DAW can tell which knob is under the mouse");
        ed->setHostContext (nullptr);
        p.apvts.state.setProperty ("uiScale", 1.0, nullptr);
    }

    if (argc > 1)
    {
        const juce::File dir (juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]));
        dir.createDirectory();
        clean (p);
        set (p, "count", 8);
        set (p, "mix", 0.35f);
        set (p, "damp", 0.25f);
        set (p, ids::on (3), 0.0f);
        set (p, ids::pan (5), 1.0f);
        set (p, ids::pan (6), 2.0f);

        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* editor = static_cast<SkipstoneEditor*> (ed.get());
        auto shoot = [&] (const juce::String& name)
        {
            editor->refresh();
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            const auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            std::printf ("      snapshot %s %dx%d in %.0f ms\n", name.toRawUTF8(), img.getWidth(), img.getHeight(),
                         juce::Time::getMillisecondCounterHiRes() - t0);
            auto file = dir.getChildFile (name);
            file.deleteFile();
            juce::FileOutputStream stream (file);
            juce::PNGImageFormat().writeImageToStream (img, stream);
        };
        editor->setRackOpen (false);
        editor->setSize (1000, 540);
        shoot ("main.png");
        set (p, "ping", 1.0f);
        set (p, ids::pan (5), 0.0f);
        set (p, ids::pan (6), 0.0f);
        shoot ("pingpong.png");
        set (p, "swell", 1.0f);
        shoot ("swell_ping.png");
        set (p, "ping", 0.0f);
        shoot ("swell.png");
        set (p, "swell", 0.0f);
        for (const char* id : { "bounce", "reverse", "climb", "invert" }) set (p, id, 1.0f);
        shoot ("modes.png");
        for (const char* id : { "bounce", "reverse", "climb", "invert" }) set (p, id, 0.0f);
        set (p, "ping", 1.0f);
        editor->setRackOpen (true);
        set (p, "dbl", 1.0f);
        set (p, "count", 16);
        shoot ("rack.png");
        editor->setRackOpen (false);
    }

    std::printf ("%s\n", failures == 0 ? "ALL PASSED" : "FAILURES");
    return failures == 0 ? 0 : 1;
}
