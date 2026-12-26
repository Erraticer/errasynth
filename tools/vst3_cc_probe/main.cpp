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
        {   3, "CC3 (NOT wanted)" }, { 120, "all sound off" }
    };

    for (auto& e : expected)
    {
        const auto it = perController.find (e.cc);
        std::printf ("  %3d %-20s %d\n", e.cc, e.what, it == perController.end() ? 0 : it->second);
    }

    std::printf ("total controllers seen: %d\n", (int) perController.size());

    // The original 16 x 9 CC IDs and the shared sink are project data.
    // Check actual VST3 ParamIDs, not AudioPluginInstance's index strings.
    constexpr int legacy[] = { 1, 7, 11, 64, 65, 74, 123, 128, 129 };
    constexpr int base = 0x6d636d00;
    int position = 0;
    bool layoutOk = true;
    for (auto* p : *params)
    {
        const auto name = p->getName (128);
        if (! name.startsWith ("MIDI CC "))
            continue;

        const auto expectedName = position < 144 ? "MIDI CC " + juce::String (position / 9) + "|" + juce::String (legacy[position % 9])
                                : position == 144 ? juce::String ("MIDI CC (unused)")
                                                  : "MIDI CC " + juce::String (position - 145) + "|120";
        auto* hosted = instance->getHostedParameter (p->getParameterIndex());
        layoutOk = layoutOk && hosted != nullptr && hosted->getParameterID() == juce::String (base + position)
                  && name == expectedName && ! p->isAutomatable();
        ++position;
    }
    const bool paramsOk = layoutOk && position == 161 && total > 852
                            && perController.count (129) == 1
                            && perController.count (128) == 1
                            && perController.count (74)  == 1
                            && perController.count (64)  == 1
                            && perController.count (123) == 1
                            && perController.count (3)   == 0
                            && perController[120] == 16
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

    // ---- default state: the switch has to be ON out of the box -------------
    // Read it before anything writes it. A host that never touches the switch
    // used to fall back to the 2-semitone zoned path, which at the keyboard is
    // indistinguishable from "MPE is broken".
    float mpeAtLoad = -1.0f;

    for (auto* p : *params)
        if (p->getName (128).trim() == "MPE Enabled")
            mpeAtLoad = p->getValue();

    std::printf ("\nMPE Enabled at load: %.2f (want 1.00)\n", mpeAtLoad);
    const bool mpeDefaultOk = mpeAtLoad > 0.9f;
    std::printf ("mpe-default verdict: %s\n", mpeDefaultOk ? "PASS" : "FAIL");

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

    // ---- a fresh instance, with nothing touched ----------------------------
    // prepareToPlay() is the only point a host restoring a project and a brand
    // new instance both pass through, and it is where the engine's MIDI layer
    // learns the MPE flags. Without that call the parameter reads 1 while the
    // engine still believes MPE is off, so channel 16 would bend by 2 semitones -
    // exactly what a fresh plugin in a DAW used to do. Channel 16 is used here
    // only because nothing else in this probe touches it.
    juce::MidiBuffer freshNote;
    freshNote.addEvent (juce::MidiMessage::noteOn (16, 48, (juce::uint8) 100), 0);
    rec.clear();
    render (30, &freshNote);
    const double fresh0 = measureF0 (rec, sr, 3000.0);

    juce::MidiBuffer freshBend;
    freshBend.addEvent (juce::MidiMessage::pitchWheel (16, 16383), 0);
    rec.clear();
    render (60, &freshBend);
    const double fresh1 = measureF0 (rec, sr, 3000.0);

    juce::MidiBuffer freshSilence;
    freshSilence.addEvent (juce::MidiMessage::noteOff (16, 48), 0);
    freshSilence.addEvent (juce::MidiMessage::allNotesOff (16), 0);
    freshSilence.addEvent (juce::MidiMessage::pitchWheel (16, 8192), 0);
    render (60, &freshSilence);

    const double freshCents = cents (fresh0, fresh1);
    const bool freshOk = fresh0 > 1.0 && fresh1 > 1.0 && std::abs (freshCents - 4800.0) < 480.0;
    std::printf ("fresh instance, ch16 bend untouched: %+.1f cents (want +4800)\n", freshCents);
    std::printf ("fresh-instance verdict: %s\n", freshOk ? "PASS" : "FAIL");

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

    // MPE member channel. Live's piano-roll MPE edits never use channel 1: each
    // note gets its own member channel, so the bend arrives as channel 3..16.
    // A mapping that only answers for channel 1 looks perfect until this test.
    //
    // MPE is on by default now, so switch it off first: this case is about the
    // plain zoned path (2 semitones), and the member range gets its own section
    // below.
    for (auto* p : *params)
        if (p->getName (128).trim() == "MPE Enabled")
            p->setValueNotifyingHost (0.0f);

    juce::MidiBuffer noteOn3;
    noteOn3.addEvent (juce::MidiMessage::noteOn (3, 48, (juce::uint8) 100), 0);
    rec.clear();
    render (30, &noteOn3);
    const double g0 = measureF0 (rec, sr);

    juce::MidiBuffer wheel3;
    wheel3.addEvent (juce::MidiMessage::pitchWheel (3, 16383), 0);
    rec.clear();
    render (60, &wheel3);
    const double g1 = measureF0 (rec, sr);

    const double memberUp = cents (g0, g1);

    std::printf ("channel 3 (MPE member) bend: f0 %.2f Hz -> %.2f Hz (%+.1f cents)\n",
                 g0, g1, memberUp);

    const bool memberOk = g0 > 1.0 && g1 > 1.0 && memberUp > 75.0;

    std::printf ("member-channel verdict: %s\n", memberOk ? "PASS" : "FAIL");

    juce::MidiBuffer noteOff3;
    noteOff3.addEvent (juce::MidiMessage::noteOff (3, 48), 0);
    render (1, &noteOff3);

    // ---- MPE: the member bend SIZE is its own parameter --------------------
    // The case above runs with MPE off, so channel 3 takes the zoned path and
    // bends by `pitch_bend_range` (2 semitones). With MPE on the same message
    // takes the per-note path, which used to be a hardwired 48 semitones - a
    // 24x jump the panel's BEND knob could not touch. `mpe_bend_range` is that
    // number; this measures two different settings of it.
    std::printf ("\n--- MPE: member bend range parameter -> audio ---\n");

    auto findParam = [&] (const juce::String& wanted) -> juce::AudioProcessorParameter*
    {
        for (auto* p : *params)
            if (p->getName (128).trim() == wanted)
                return p;
        return nullptr;
    };

    auto* mpeOn    = findParam ("MPE Enabled");
    auto* mpeRange = findParam ("MPE Bend Range");

    if (mpeOn == nullptr || mpeRange == nullptr)
    {
        std::printf ("FAILED: 'MPE Enabled' / 'MPE Bend Range' parameter missing (enabled=%d range=%d)\n",
                     mpeOn != nullptr, mpeRange != nullptr);
        return 7;
    }

    // The range is 1..96 semitones (synth_parameters.cpp) and a host only speaks
    // normalised values, so map by hand.
    auto measureMemberBend = [&] (float semitones) -> double
    {
        mpeRange->setValueNotifyingHost ((semitones - 1.0f) / (96.0f - 1.0f));
        mpeOn->setValueNotifyingHost (1.0f);

        // Centre first: the case above left a full-scale bend on channel 3, and
        // a stale bend is exactly what the mode-switch reset now prevents.
        juce::MidiBuffer centre;
        centre.addEvent (juce::MidiMessage::pitchWheel (3, 8192), 0);
        render (2, &centre);

        juce::MidiBuffer on;
        on.addEvent (juce::MidiMessage::noteOn (3, 48, (juce::uint8) 100), 0);
        rec.clear();
        render (30, &on);
        const double c0 = measureF0 (rec, sr, 3000.0);

        juce::MidiBuffer up;
        up.addEvent (juce::MidiMessage::pitchWheel (3, 16383), 0);
        rec.clear();
        render (60, &up);
        const double c1 = measureF0 (rec, sr, 3000.0);

        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::noteOff (3, 48), 0);
        render (1, &off);

        return cents (c0, c1);
    };

    const double cents12 = measureMemberBend (12.0f);
    const double cents48 = measureMemberBend (48.0f);

    std::printf ("member bend @ mpe_bend_range=12: %+.1f cents (want +1200)\n", cents12);
    std::printf ("member bend @ mpe_bend_range=48: %+.1f cents (want +4800)\n", cents48);

    const bool mpeOk = std::abs (cents12 - 1200.0) < 120.0
                    && std::abs (cents48 - 4800.0) < 480.0;

    std::printf ("mpe bend-range verdict: %s\n", mpeOk ? "PASS" : "FAIL");

    // ---- regression: a bend sharing its block with the note-on --------------
    // A piano roll emits both inside one processing block. The voice is still
    // kTriggering at that point - not `held()` yet - so gating the member bend
    // on held() dropped it silently, and a drawn MPE curve could look dead even
    // with the range correct. One block of delay was all it took to change the
    // answer, which is exactly why this only ever reproduced in a real DAW.
    std::printf ("\n--- MPE: bend in the same block as its note-on ---\n");

    mpeOn->setValueNotifyingHost (1.0f);
    mpeRange->setValueNotifyingHost ((48.0f - 1.0f) / (96.0f - 1.0f));

    juce::MidiBuffer centre3;
    centre3.addEvent (juce::MidiMessage::pitchWheel (3, 8192), 0);
    render (2, &centre3);

    juce::MidiBuffer onlyNote;
    onlyNote.addEvent (juce::MidiMessage::noteOn (3, 48, (juce::uint8) 100), 0);
    rec.clear();
    render (30, &onlyNote);
    const double j0 = measureF0 (rec, sr, 3000.0);

    // Centre again, then fire note-on and bend in the same block, bend second -
    // the order a host uses when the curve starts on the note's own frame.
    juce::MidiBuffer centreAgain;
    centreAgain.addEvent (juce::MidiMessage::pitchWheel (3, 8192), 0);
    render (2, &centreAgain);

    juce::MidiBuffer noteAndBend;
    noteAndBend.addEvent (juce::MidiMessage::noteOn (3, 48, (juce::uint8) 100), 0);
    noteAndBend.addEvent (juce::MidiMessage::pitchWheel (3, 16383), 0);
    rec.clear();
    render (60, &noteAndBend);
    const double j1 = measureF0 (rec, sr, 3000.0);

    const double sameBlock = cents (j0, j1);
    std::printf ("same-block note-on + bend: f0 %.2f Hz -> %.2f Hz (%+.1f cents, want +4800)\n",
                 j0, j1, sameBlock);

    const bool sameBlockOk = j0 > 1.0 && j1 > 1.0 && std::abs (sameBlock - 4800.0) < 480.0;
    std::printf ("same-block verdict: %s\n", sameBlockOk ? "PASS" : "FAIL");

    juce::MidiBuffer quiet;
    quiet.addEvent (juce::MidiMessage::allNotesOff (3), 0);
    quiet.addEvent (juce::MidiMessage::pitchWheel (3, 8192), 0);
    render (40, &quiet);

    const double up = cents (f0, f1);
    const double back = cents (f0, f2);

    std::printf ("f0 %.2f Hz -> %.2f Hz (%+.1f cents) -> %.2f Hz after centre (%+.1f)\n",
                 f0, f1, up, f2, back);

    const bool bendOk = f0 > 1.0 && f1 > 1.0 && std::abs (up - 200.0) < 60.0 && std::abs (back) < 30.0;

    std::printf ("bend verdict: %s\n", bendOk ? "PASS" : "FAIL");
    // A repeated CC120 value of zero must cut each new note. A saved sink
    // value and the new defaults must remain harmless after component recall.
    auto peak = [&] (juce::MidiMessage event)
    {
        juce::MidiBuffer midi;
        midi.addEvent (event, 0);
        rec.clear();
        render (12, &midi);
        float level = 0;
        for (auto x : rec)
        {
            if (! std::isfinite (x))
                return -1.0f;
            level = juce::jmax (level, std::abs (x));
        }
        return level;
    };

    bool panicOk = true;
    for (const int channel : { 1, 1, 16 })
    {
        const auto before = peak (juce::MidiMessage::noteOn (channel, 48, (juce::uint8) 100));
        const auto after = peak (juce::MidiMessage::allSoundOff (channel));
        panicOk = panicOk && before > 1.0e-4f && after >= 0 && after < 1.0e-6f;
    }

    juce::MemoryBlock saved;
    instance->getStateInformation (saved);
    instance->setStateInformation (saved.getData(), (int) saved.getSize());
    const auto restarted = peak (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100));
    for (auto* p : *params)
        if (p->getName (128).endsWith ("|120"))
            p->setValueNotifyingHost (p->getDefaultValue());

    const auto held = peak (juce::MidiMessage::controllerEvent (1, 3, 0));
    const auto stopped = peak (juce::MidiMessage::allSoundOff (1));
    panicOk = panicOk && saved.getSize() > 0 && restarted > 1.0e-4f && held > 1.0e-4f
              && stopped >= 0 && stopped < 1.0e-6f;
    std::printf ("CC120 repeated zero, recall and sink verdict: %s\n", panicOk ? "PASS" : "FAIL");

    const bool allOk = paramsOk && panicOk && bendOk && wheelOk && memberOk && mpeOk
                       && mpeDefaultOk && sameBlockOk && freshOk;
    std::printf ("verdict: %s\n", allOk ? "PASS" : "FAIL");

    return allOk ? 0 : 5;
}
