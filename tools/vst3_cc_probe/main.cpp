/*  Does the VST3 build actually publish MIDI controller parameters, and do they
 *  reach the synth?
 *
 *  VST3 has no pitch-bend event: the wheel, channel pressure, the pedal and
 *  every CC reach a plugin only as parameters mapped through IMidiMapping.
 *  When JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS was 0, Live's log showed
 *  "parameter count is 851" and not one controller - i.e. the wheel was dead
 *  in every VST3 host, and MPE with it. This probe loads the .vst3 the way a
 *  host does (JUCE's own VST3 hosting) and then goes one step further than
 *  counting: it plays a note, writes the pitch-bend *parameter* and measures
 *  the fundamental. Counting alone would pass on a mapping that never fires.
 *
 *  Measured 2026-10-19, same session, same instrument:
 *    before  parameter count 851, controllers 0, no "MIDI CC 0|129" to drive
 *    after   parameter count 995, controllers 9 x 16 = 144
 *            f0 130.82 Hz -> 146.84 Hz (+200.0 cents) -> 130.82 after centre
 *
 *  Build + run: tools\vst3_cc_probe\build.ps1  (see that file for -Bundle)
 */

#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <vector>

namespace
{
constexpr double twoPi = 6.283185307179586;

// Magnitude of one frequency bin, by rotating phasor (no trig in the loop).
double magAt (const std::vector<double>& buf, double f, double sr)
{
    const double w = twoPi * f / sr;
    const double cw = std::cos (w), sw = std::sin (w);
    double cr = 1.0, ci = 0.0, re = 0.0, im = 0.0;

    for (size_t i = 0; i < buf.size(); ++i)
    {
        re += buf[i] * cr;
        im -= buf[i] * ci;

        const double t = cr * cw - ci * sw;
        ci = cr * sw + ci * cw;
        cr = t;

        if ((i & 255) == 255)
        {
            const double m = std::sqrt (cr * cr + ci * ci);
            cr /= m;
            ci /= m;
        }
    }

    return std::sqrt (re * re + im * im);
}

// Fundamental by DFT peak. Autocorrelation lies while a note is gliding: the
// normalised peak lands on a sub-harmonic (measured: -1702 cents where +200
// was expected). A saw's fundamental is its strongest partial.
double measureF0 (const std::vector<float>& rec, double sr, double hi = 1200.0)
{
    const int n = (int) juce::jmin ((size_t) 8192, rec.size());

    if (n < 2048)
        return 0.0;

    const int first = (int) rec.size() - n;

    double mean = 0.0;
    for (int i = 0; i < n; ++i)
        mean += rec[(size_t) (first + i)];
    mean /= n;

    std::vector<double> buf ((size_t) n);
    double energy = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const double d = rec[(size_t) (first + i)] - mean;
        energy += d * d;
        buf[(size_t) i] = d * (0.5 - 0.5 * std::cos (twoPi * i / (n - 1)));
    }

    if (energy / n < 1.0e-9)
        return 0.0;

    double best = -1.0, bestF = 0.0;

    for (double f = 40.0; f <= hi; f += 0.5)
    {
        const double m = magAt (buf, f, sr);
        if (m > best) { best = m; bestF = f; }
    }

    double fine = -1.0, fineF = bestF;

    for (double f = bestF - 0.6; f <= bestF + 0.6; f += 0.02)
    {
        const double m = magAt (buf, f, sr);
        if (m > fine) { fine = m; fineF = f; }
    }

    return fineF;
}

double cents (double f0, double f1)
{
    return (f0 > 1.0 && f1 > 1.0) ? 1200.0 * std::log (f1 / f0) / std::log (2.0) : 0.0;
}
} // namespace


int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;

    const juce::File bundle (argc > 1 ? juce::String (argv[1])
                                      : juce::String ("D:/errasynth/ErraSynth.vst3"));

    std::printf ("=== VST3 MIDI CC probe ===\n");
    std::printf ("bundle: %s\n", bundle.getFullPathName().toRawUTF8());

    if (! bundle.exists())
    {
        std::printf ("FAILED: bundle does not exist\n");
        return 2;
    }

    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, bundle.getFullPathName());

    std::printf ("classes: %d\n", found.size());

    for (auto* d : found)
        std::printf ("  %-28s %s\n", d->name.toRawUTF8(), d->pluginFormatName.toRawUTF8());

    juce::PluginDescription* audioEffect = nullptr;

    for (auto* d : found)
        if (d->isInstrument || d->category.containsIgnoreCase ("Instrument"))
            audioEffect = d;

    if (audioEffect == nullptr && ! found.isEmpty())
        audioEffect = found[0];

    if (audioEffect == nullptr)
    {
        std::printf ("FAILED: no plugin class in the bundle\n");
        return 3;
    }

    juce::String error;
    std::unique_ptr<juce::AudioPluginInstance> instance (
        format.createInstanceFromDescription (*audioEffect, 48000.0, 512, error));

    if (instance == nullptr)
    {
        std::printf ("FAILED: instantiate: %s\n", error.toRawUTF8());
        return 4;
    }

    auto* params = &instance->getParameters();
    const int total = params->size();

    // "MIDI CC <channel>|<controller>" is JUCE's own naming for the emulated
    // controller parameters; nothing else in this plugin starts that way.
    std::map<int, int> perController;   // controller number -> channel count

    for (auto* p : *params)
    {
        const auto name = p->getName (128);

        if (! name.startsWith ("MIDI CC "))
            continue;

        const auto rest = name.substring (8);
        const int bar = rest.indexOfChar ('|');

        if (bar <= 0)
            continue;

        ++perController[rest.substring (bar + 1).getIntValue()];
    }

    std::printf ("parameter count: %d\n", total);
    std::printf ("distinct controllers seen: %d\n", (int) perController.size());

    int ccTotal = 0;

    for (auto& entry : perController)
        ccTotal += entry.second;

    std::printf ("MIDI CC parameter count: %d\n", ccTotal);
    std::printf ("controller  channels\n");

    struct Expect { int cc; const char* what; };

    const Expect expected[] = {
        { 129, "pitch bend" }, { 128, "channel pressure" }, { 74, "CC74 slide" },
        {  64, "sustain" },     {  65, "portamento" },      {  1, "mod wheel" },
        {   7, "volume" },      {  11, "expression" },      { 123, "all notes off" },
        {   3, "CC3 (NOT wanted)" }, { 120, "CC120 (NOT wanted)" }
    };

    for (auto& e : expected)
    {
        const auto it = perController.find (e.cc);
        std::printf ("  %3d %-20s %d\n", e.cc, e.what, it == perController.end() ? 0 : it->second);
    }

    std::printf ("total controllers seen: %d\n", (int) perController.size());

    const bool paramsOk = total > 851
                            && perController.count (129) == 1
                            && perController.count (128) == 1
                            && perController.count (74)  == 1
                            && perController.count (64)  == 1
                            && perController.count (123) == 1
                            && perController.count (3)   == 0
                            && perController.count (120) == 0
                            && perController[129] == 16;

    std::printf ("parameters verdict: %s\n", paramsOk ? "PASS" : "FAIL");

    // ---- end to end: does that parameter actually move the synth? ----------
    // Counting parameters proves nothing on its own - the point of the mapping
    // is that a host writing "MIDI CC 0|129" produces a real pitch-bend MIDI
    // message inside the plugin. So: play a note, push the parameter, measure
    // the fundamental. Default pitch_bend_range is 2 semitones = 200 cents.
    std::printf ("\n--- end to end: pitch bend parameter -> audio ---\n");

    juce::AudioProcessorParameter* bend = nullptr;

    for (auto* p : *params)
        if (p->getName (128) == "MIDI CC 0|129")
            bend = p;

    if (bend == nullptr)
    {
        std::printf ("FAILED: no 'MIDI CC 0|129' parameter to drive\n");
        return 6;
    }

    const double sr = 48000.0;
    const int blockSize = 512;

    instance->setPlayConfigDetails (0, 2, sr, blockSize);
    instance->prepareToPlay (sr, blockSize);

    juce::AudioBuffer<float> block (2, blockSize);
    std::vector<float> rec;

    auto render = [&] (int blocks, juce::MidiBuffer* firstBlockMidi)
    {
        for (int b = 0; b < blocks; ++b)
        {
            block.clear();

            juce::MidiBuffer midi;

            if (b == 0 && firstBlockMidi != nullptr)
                midi = *firstBlockMidi;

            instance->processBlock (block, midi);

            const auto* ch = block.getReadPointer (0);
            rec.insert (rec.end(), ch, ch + blockSize);
        }
    };

    juce::MidiBuffer noteOn;
    noteOn.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100), 0);

    rec.clear();
    render (30, &noteOn);
    const double f0 = measureF0 (rec, sr);

    rec.clear();
    bend->setValueNotifyingHost (1.0f);
    render (60, nullptr);
    const double f1 = measureF0 (rec, sr);

    rec.clear();
    bend->setValueNotifyingHost (0.5f);
    render (20, nullptr);
    const double f2 = measureF0 (rec, sr);

    // Same again, but the way a *host* actually drives it: a pitch-wheel MIDI
    // message in the buffer. JUCE's VST3 host turns that into a parameter write
    // through the mapping it stored by calling getMidiControllerAssignment - so
    // this is the one scenario that fails when the mapping is missing, which is
    // exactly the failure being chased.
    rec.clear();
    bend->setValueNotifyingHost (0.5f);
    render (20, nullptr);

    juce::MidiBuffer wheel;
    wheel.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
    rec.clear();
    render (60, &wheel);
    const double f3 = measureF0 (rec, sr);

    juce::MidiBuffer wheelCentre;
    wheelCentre.addEvent (juce::MidiMessage::pitchWheel (1, 8192), 0);
    rec.clear();
    render (20, &wheelCentre);
    const double f4 = measureF0 (rec, sr);

    const double wheelUp   = cents (f0, f3);
    const double wheelBack = cents (f0, f4);

    std::printf ("midi wheel in buffer: f0 %.2f Hz -> %.2f Hz (%+.1f cents) -> %.2f Hz (%+.1f)\n",
                 f0, f3, wheelUp, f4, wheelBack);

    const bool wheelOk = f0 > 1.0 && f3 > 1.0 && std::abs (wheelUp - 200.0) < 60.0
                                                       && std::abs (wheelBack) < 30.0;

    std::printf ("midi-wheel verdict: %s\n", wheelOk ? "PASS" : "FAIL");

    juce::MidiBuffer noteOff;
    noteOff.addEvent (juce::MidiMessage::noteOff (1, 48), 0);
    render (1, &noteOff);

    // ---- the range question ------------------------------------------------
    // A member-channel bend does not necessarily travel the same path as a
    // channel-1 bend. MidiManager::processPitchBend sends a member channel to
    // SoundEngine::setPitchWheel, which writes voice->local_pitch_bend, which
    // VoiceHandler scales by kLocalPitchBendRange - a hard-coded 48 semitones.
    // Everything else goes through setZonedPitchWheel and is scaled by the
    // pitch_bend_range control, default 2. So the same wheel can move pitch by
    // 200 cents or 4800 depending on a switch the user cannot see from the
    // wheel, and the previous version of this probe only ever measured the 200
    // case because it never enabled MPE. Measure both, print both.
    // ValueBridge::getName returns ValueDetails::display_name, not the engine's
    // internal name, so this is "MPE Enabled" and never "mpe_enabled".
    juce::AudioProcessorParameter* mpe = nullptr;

    std::printf ("\n--- range: ch3 full bend with MPE off vs on ---\n");

    for (auto* p : *params)
    {
        const auto n = p->getName (128);

        if (n.containsIgnoreCase ("mpe"))
            std::printf ("parameter containing 'mpe': \"%s\"\n", n.toRawUTF8());

        if (n.equalsIgnoreCase ("MPE Enabled"))
            mpe = p;
    }

    std::printf ("mpe_enabled parameter: %s\n", mpe != nullptr ? "found" : "MISSING");

    // 48 semitones is four octaves - 130.8 Hz becomes 2093 Hz - so the default
    // 1200 Hz search ceiling would miss it and report garbage.
    auto measureMemberBend = [&] (const char* label)
    {
        // A bend outlives the note that received it - the previous case leaves
        // 16383 sitting on channel 3 - so centre before every note or the second
        // measurement starts already bent and reports a fake 0.
        juce::MidiBuffer centre;
        centre.addEvent (juce::MidiMessage::pitchWheel (3, 8192), 0);
        render (4, &centre);

        juce::MidiBuffer on;
        on.addEvent (juce::MidiMessage::noteOn (3, 48, (juce::uint8) 100), 0);
        rec.clear();
        render (30, &on);
        const double base = measureF0 (rec, sr, 3000.0);

        juce::MidiBuffer upWheel;
        upWheel.addEvent (juce::MidiMessage::pitchWheel (3, 16383), 0);
        rec.clear();
        render (60, &upWheel);
        const double bent = measureF0 (rec, sr, 3000.0);

        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::noteOff (3, 48), 0);
        render (1, &off);
        render (120, nullptr);           // let the release tail clear the bus

        const double delta = (base > 1.0 && bent > 1.0) ? cents (base, bent) : 0.0;

        std::printf ("%-16s %.2f Hz -> %.2f Hz  %+.0f cents  (%.1f semitones)\n",
                     label, base, bent, delta, delta / 100.0);

        return delta;
    };

    const double memberOff = measureMemberBend ("mpe_enabled=0");

    if (mpe != nullptr)
    {
        mpe->setValueNotifyingHost (1.0f);
        render (4, nullptr);             // let parameterChanged apply the switch
    }

    const double memberOn = measureMemberBend ("mpe_enabled=1");

    if (mpe != nullptr)
    {
        mpe->setValueNotifyingHost (0.0f);
        render (4, nullptr);
    }

    const bool memberOk = memberOff > 75.0;   // the mapping itself resolved

    std::printf ("member-channel verdict: %s\n", memberOk ? "PASS" : "FAIL");
    std::printf ("range delta: %+.0f cents (%.1f semitones) between the two MPE states\n",
                 memberOn - memberOff, (memberOn - memberOff) / 100.0);

    const double up = cents (f0, f1);
    const double back = cents (f0, f2);

    std::printf ("f0 %.2f Hz -> %.2f Hz (%+.1f cents) -> %.2f Hz after centre (%+.1f)\n",
                 f0, f1, up, f2, back);

    const bool bendOk = f0 > 1.0 && f1 > 1.0 && std::abs (up - 200.0) < 60.0 && std::abs (back) < 30.0;

    std::printf ("bend verdict: %s\n", bendOk ? "PASS" : "FAIL");
    std::printf ("verdict: %s\n", (paramsOk && bendOk && wheelOk && memberOk) ? "PASS" : "FAIL");

    return (paramsOk && bendOk && wheelOk && memberOk) ? 0 : 5;
}
