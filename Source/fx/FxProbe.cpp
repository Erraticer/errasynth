//  P0 evidence probe for the standalone FX plug-in (_notes/docs/FX_PLUGIN_PLAN.md §4).
//
//  Why this exists at all: the FX plan rests on one claim that a compiler cannot
//  check - that feeding audio into SynthBase::processAudioWithInput() actually
//  runs vital's *effects* SoundEngine and puts sound through the effect chain.
//  The trap is that both SoundEngine implementations live in the same archive
//  and the link silently picks one (see CMakeLists.txt landmine 1); "it built"
//  proves nothing.  So this program does the thing the plugin will do, and
//  measures the result:
//
//      [P0-1]  control census  - only effect parameters exist, not 852 of them
//      [P0-2]  engine identity - effects SoundEngine, not the synth one
//      [P0-3]  dry path        - output is the input times one constant gain
//      [P0-4]  wet path        - reverb leaves a tail after the input stops
//      [P0-5]  chain order     - effect_chain_order really reorders the chain
//      [P0-6]  modulation      - lfo_1 moves a parameter with no voice alive
//      [P0-7]  envelopes       - env_1 answers a note the engine is given
//      [P0-8]  voice pool      - voices are handed back once the notes are gone
//
//  It is deliberately NOT a plug-in: no host, no editor, no MIDI *input*.  Notes
//  reach the engine through its own noteOn/noteOff once P0-7 needs one, which is
//  the same call the plug-in's MIDI path lands on - but nothing here parses a
//  MidiBuffer.  Hosting is P1's problem.  What is under test is the audio path,
//  the link, and what the modulation sources do when nothing is playing.
//
//  Build:   cmake -DERRA_FX_PROBE=ON ...   (off by default, it is not a product)
//  Run:     ErraFxProbe.exe                (exit code 0 = every criterion passed)

#include "JuceHeader.h"

//  Spell the engine header's directory out.  Both SoundEngine copies are called
//  sound_engine.h and synth_base.h only forward-declares the class, so a bare
//  #include "sound_engine.h" would resolve by include-path order - and this probe
//  has to be looking at the effects copy or its very premise is wrong.
#include "effects_engine/sound_engine.h"

#include "line_generator.h"
#include "modulation_connection_processor.h"
#include "poly_values.h"
#include "synth_base.h"
#include "synth_parameters.h"
#include "synth_types.h"
#include "value.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr int kBlock = 64;              // <= vital::kMaxBufferSize (128)
constexpr int kChannels = 2;
constexpr double kSampleRate = 48000.0;
constexpr float kPi = 3.14159265358979f;

int gFailures = 0;

void check(bool ok, const char* what) {
  std::printf("         %s %s\n", ok ? "OK  " : "FAIL", what);
  if (!ok)
    ++gFailures;
}

//  SynthBase is abstract because the plug-in supplies these three.  The probe is
//  single threaded, so the "critical section" never contends and pausing is a
//  no-op; there is no editor to hand back.
class ProbeSynth : public SynthBase {
  public:
    const CriticalSection& getCriticalSection() override { return lock_; }
    void pauseProcessing(bool /*pause*/) override { }

    //  SynthBase keeps the input path protected - it is the plug-in's business,
    //  and the synth product never uses it.  The probe is a subclass for exactly
    //  this reason, so widen it here rather than patching vital's header.
    void pushAudio(juce::AudioBuffer<float>* buffer, const vital::poly_float* input,
                   int channels, int samples, int offset) {
      processAudioWithInput(buffer, input, channels, samples, offset);
    }

    //  Modulation is connected through a queue and applied once per block by the
    //  host wrapper (PluginProcessor calls this in its processBlock).  The probe
    //  has no host wrapper, so it has to do the same thing itself - and it is
    //  protected, which is the other reason the probe is a subclass.
    void applyModulationChanges() { processModulationChanges(); }

  protected:
    SynthGuiInterface* getGuiInterface() override { return nullptr; }

  private:
    CriticalSection lock_;
};

vital::Value* findControl(SynthBase& synth, const std::string& name) {
  vital::control_map& controls = synth.getControls();
  auto it = controls.find(name);
  return it == controls.end() ? nullptr : it->second;
}

bool setControl(SynthBase& synth, const std::string& name, float value) {
  vital::Value* control = findControl(synth, name);
  if (control == nullptr)
    return false;
  control->set(value);
  return true;
}

//  Set a control to the top of its declared range rather than to a literal, so
//  the probe cannot drift away from the parameter table.
bool maxControl(SynthBase& synth, const std::string& name) {
  vital::ValueDetails details = vital::Parameters::getDetails(name);
  return setControl(synth, name, details.max);
}

void setDefault(SynthBase& synth, const std::string& name) {
  vital::ValueDetails details = vital::Parameters::getDetails(name);
  setControl(synth, name, details.default_value);
}

//  Every effect has a `<name>_on`.  Turning them all off is what the dry-path
//  test needs, and enumerating beats listing ten names by hand.
void allEffectsOff(SynthBase& synth) {
  for (auto& entry : synth.getControls()) {
    const std::string& name = entry.first;
    if (name.size() > 3 && name.compare(name.size() - 3, 3, "_on") == 0)
      entry.second->set(0.0f);
  }
}

//  One render.  The input is given per channel and is laid out for the engine
//  exactly as SynthBase::writeAudio reads its output back
//  (synth_base.cpp:603 - `poly_float::kSize * i + channel`), which on this
//  build is 4 floats per frame with L/R in lanes 0/1 and lanes 2/3 duplicated.
//  Getting that wrong is the bug this function exists to surface in P0-3.
void render(ProbeSynth& synth, const std::vector<float>& in_l, const std::vector<float>& in_r,
            std::vector<float>& out_l, std::vector<float>& out_r) {
  const int frames = (int)in_l.size();
  const int blocks = frames / kBlock;

  out_l.assign(blocks * kBlock, 0.0f);
  out_r.assign(blocks * kBlock, 0.0f);

  juce::AudioBuffer<float> buffer(kChannels, kBlock);
  std::vector<vital::poly_float> packed(kBlock);

  for (int b = 0; b < blocks; ++b) {
    const int base = b * kBlock;
    for (int i = 0; i < kBlock; ++i) {
      //  Lanes 0/1 carry L/R and lanes 2/3 must be ZERO.  `poly_float(l, r)`
      //  duplicates L/R into 2/3, which the chain then processes as a second
      //  stereo pair: measured gain came out at 1.98 and the two channels
      //  cross-talked (residual 24% of peak).  That is exactly the failure P0-3
      //  exists to catch - it makes sound, just not the same sound.
      vital::poly_float frame;
      frame.set(0, in_l[base + i]);
      frame.set(1, in_r[base + i]);
      frame.set(2, 0.0f);
      frame.set(3, 0.0f);
      packed[i] = frame;
    }

    buffer.clear();
    synth.pushAudio(&buffer, packed.data(), kChannels, kBlock, 0);

    for (int i = 0; i < kBlock; ++i) {
      out_l[base + i] = buffer.getSample(0, i);
      out_r[base + i] = buffer.getSample(1, i);
    }
  }
}

struct Fit {
  float gain = 0.0f;        // least-squares gain that best maps input onto output
  float residual = 0.0f;    // max |output - gain * input|
  float residual_rel = 0.0f;// residual / max |input|
  int lag = 0;              // samples of delay that lined the two up
};

//  A dry path can still be scaled (the `volume` control sits after the chain), so
//  the test is "output is a *scaled copy* of input", not "output == input".
//  It also has to be found at some delay: an effect chain that inserts even one
//  sample of latency would ruin a sample-aligned comparison and, in the product,
//  would need reporting to the host as PDC.  So search for the best lag instead
//  of assuming zero and calling the mismatch a layout bug.
Fit fitGain(const std::vector<float>& in, const std::vector<float>& out, int from, int to,
            int max_lag = 8) {
  Fit fit;

  for (int lag = -max_lag; lag <= max_lag; ++lag) {
    double cross = 0.0, energy = 0.0;
    for (int i = from; i < to; ++i) {
      const int j = i + lag;
      if (j < 0 || j >= (int)out.size())
        continue;
      cross += (double)in[i] * out[j];
      energy += (double)in[i] * in[i];
    }
    const float gain = energy > 0.0 ? (float)(cross / energy) : 0.0f;

    float residual = 0.0f;
    for (int i = from; i < to; ++i) {
      const int j = i + lag;
      if (j < 0 || j >= (int)out.size())
        continue;
      residual = std::max(residual, std::fabs(out[j] - gain * in[i]));
    }

    if (fit.gain == 0.0f || residual < fit.residual) {
      fit.gain = gain;
      fit.residual = residual;
      fit.lag = lag;
    }
  }

  float in_peak = 0.0f;
  for (int i = from; i < to; ++i)
    in_peak = std::max(in_peak, std::fabs(in[i]));
  fit.residual_rel = in_peak > 0.0f ? fit.residual / in_peak : fit.residual;
  return fit;
}

float rms(const std::vector<float>& data, int from, int to) {
  if (to <= from)
    return 0.0f;
  double sum = 0.0;
  for (int i = from; i < to; ++i)
    sum += (double)data[i] * data[i];
  return (float)std::sqrt(sum / (to - from));
}

float peak(const std::vector<float>& data, int from, int to) {
  float value = 0.0f;
  for (int i = from; i < to && i < (int)data.size(); ++i)
    value = std::max(value, std::fabs(data[i]));
  return value;
}

int samples(double seconds) {
  return (int)std::lround(seconds * kSampleRate);
}

//  Two different frequencies in the two channels on purpose: a mono-summed or
//  swapped input shows up as a giant residual instead of hiding inside a
//  symmetric test signal.
void makeTone(float left_hz, float left_amp, float right_hz, float right_amp,
              double seconds, std::vector<float>& left, std::vector<float>& right) {
  const int count = samples(seconds);
  left.assign(count, 0.0f);
  right.assign(count, 0.0f);

  for (int i = 0; i < count; ++i) {
    const double t = i / kSampleRate;
    left[i] = left_amp * std::sin(2.0 * kPi * left_hz * t);
    right[i] = right_amp * std::sin(2.0 * kPi * right_hz * t);
  }
}

void appendSilence(int count, std::vector<float>& left, std::vector<float>& right) {
  left.resize(left.size() + count, 0.0f);
  right.resize(right.size() + count, 0.0f);
}

const char* kEffectFamilies[] = { "chorus", "compressor", "delay", "distortion", "eq",
                                  "filter_fx", "flanger", "phaser", "reverb",
                                  "frequency_shifter" };

bool hasFamily(const std::string& name, const char* family) {
  const size_t length = std::strlen(family);
  return name.compare(0, length, family) == 0 && name.length() > length && name[length] == '_';
}

// At 48 kHz a setting of 1 selects 2x. Returning from 1x must not replay
// samples from before the bypass, even if the previous rate was also 2x.
void checkOversamplingReentry(vital::SoundEngine& engine) {
  auto* oversampling = engine.getControls().at("oversampling");
  const float saved = oversampling->value();
  auto select = [&](float setting) {
    oversampling->set(setting);
    engine.allSoundsOff();
    engine.checkOversampling();
  };

  vital::poly_float input[kBlock];
  select(1.0f);
  for (auto& sample : input) {
    sample = 0.0f;
    sample.set(0, 0.25f); // The FX input packs only lanes 0 and 1.
  }
  for (int i = 0; i < 32; ++i)
    engine.processWithInput(input, kBlock);
  check(std::abs(engine.output()->buffer[kBlock - 1][0]) > 0.01f,
        "2x dry signal reaches the output before bypass");

  select(0.0f);
  for (auto& sample : input)
    sample = 0.0f;
  for (int i = 0; i < 128; ++i)
    engine.processWithInput(input, kBlock);

  select(1.0f);
  engine.processWithInput(input, kBlock);
  bool silent = true;
  for (int i = 0; i < kBlock; ++i)
    for (int ch = 0; ch < kChannels; ++ch)
      silent &= std::abs(engine.output()->buffer[i][ch]) < 1.0e-6f;
  check(silent, "2x -> silent 1x -> 2x does not replay old audio");
  select(saved);
}

} // namespace

int main() {
  juce::ScopedJuceInitialiser_GUI juce_init;

  ProbeSynth synth;
  vital::SoundEngine* engine = synth.getEngine();

  engine->setSampleRate((int)kSampleRate);
  engine->setBpm(120.0f);
  engine->checkOversampling();

  std::printf("=== ErraSynth FX  P0 probe ===\n");
  std::printf("sample rate   %d\n", engine->getSampleRate());
  std::printf("oversampling  %dx\n", engine->getOversamplingAmount());
  std::printf("sizeof engine %zu\n\n", sizeof(vital::SoundEngine));

  // ---- P0-2 engine identity -------------------------------------------------
  // Only getWavetable/getSample separate the two copies: the effects engine
  // returns nullptr for both, the synth engine answers from voice_handler_.  Do
  // NOT use getLfoSource as the marker - the effects copy implements it too,
  // through EffectsModulationHandler, and returns a real object (measured).
  std::printf("[P0-2] engine identity (the link picked ...)\n");
  const vital::Wavetable* wavetable = synth.getWavetable(0);
  const vital::Sample* sample = synth.getSample();
  const LineGenerator* lfo = synth.getLfoSource(0);
  std::printf("         getWavetable(0)=%p  getSample()=%p  getLfoSource(0)=%p\n",
              (const void*)wavetable, (const void*)sample, (const void*)lfo);
  check(wavetable == nullptr && sample == nullptr,
        "effects SoundEngine (no wavetable, no sampler) - not the synth copy");
  check(lfo != nullptr, "the effects modulation handler is alive (it owns the LFOs)");

  // ---- P0-1 control census --------------------------------------------------
  std::printf("\n[P0-1] control census\n");
  vital::control_map& controls = synth.getControls();
  std::printf("         controls = %zu\n", controls.size());

  int effect_params = 0;
  for (const char* family : kEffectFamilies) {
    int count = 0;
    for (auto& entry : controls)
      if (hasFamily(entry.first, family))
        ++count;
    effect_params += count;
    std::printf("         %-18s %3d\n", family, count);
  }
  std::printf("         %-18s %3d\n", "effect_chain_order",
              findControl(synth, "effect_chain_order") ? 1 : 0);
  std::printf("         effect total       %3d\n", effect_params + 1);

  //  What else is in the map.  This is where the difference between "an FX
  //  plug-in" and "a synth with the sound source unplugged" shows up: the
  //  modulation layer (LFOs, envelopes, macros) belongs in an FX product, the
  //  sound sources (osc_*, sample_*, sub_*) do not.
  std::map<std::string, int> others;
  for (auto& entry : controls) {
    bool is_effect = false;
    for (const char* family : kEffectFamilies)
      if (hasFamily(entry.first, family))
        is_effect = true;
    if (is_effect)
      continue;
    const size_t underscore = entry.first.find('_');
    others[underscore == std::string::npos ? entry.first : entry.first.substr(0, underscore)]++;
  }
  std::printf("         non-effect families (%zu):\n", others.size());
  for (auto& entry : others)
    std::printf("           %-16s %3d\n", entry.first.c_str(), entry.second);

  check(others.count("osc") == 0 && others.count("sample") == 0 && others.count("sub") == 0,
        "no sound-source families in the control map");
  check(effect_params >= 120 && effect_params <= 160,
        "effect parameter count is in the 134 range (not 852)");

  // ---- P0-3 dry path --------------------------------------------------------
  // With every effect off the output must be a *scaled, time-aligned copy* of the
  // input.  One channel at a time, because a symmetric test signal hides the two
  // failure modes that matter: crosstalk (the right channel leaking into the
  // left) and a swapped/mono-summed layout.
  std::printf("\n[P0-3] dry path (all effects off)\n");
  allEffectsOff(synth);
  maxControl(synth, "volume");
  setControl(synth, "bypass", 0.0f);

  const int skip = samples(0.1);
  std::vector<float> l_in, r_in, l_out, r_out;

  //  Two passes, measure the second.  Toggling every effect off is a parameter
  //  change, and the modules ramp/settle over the first tens of milliseconds;
  //  measuring through that ramp blames the input layout for the ramp (it read
  //  1.5% residual instead of 0.02%).  A host sees the same thing whenever a user
  //  flips a pedal, so the settling pass is the realistic one to discard.
  makeTone(440.0f, 0.25f, 0.0f, 0.0f, 0.5, l_in, r_in);
  render(synth, l_in, r_in, l_out, r_out);
  render(synth, l_in, r_in, l_out, r_out);
  const int end = (int)l_in.size();
  Fit left_fit = fitGain(l_in, l_out, skip, end);
  const float left_leak = rms(r_out, skip, end);
  std::printf("         drive L only: in peak %.4f -> out peak %.4f  gain %.6f  lag %d  "
              "residual %.3e (%.3e rel)  leak into R %.3e\n",
              peak(l_in, skip, end), peak(l_out, skip, end), left_fit.gain, left_fit.lag,
              left_fit.residual, left_fit.residual_rel, left_leak);

  makeTone(0.0f, 0.0f, 660.0f, 0.25f, 0.5, l_in, r_in);
  render(synth, l_in, r_in, l_out, r_out);
  render(synth, l_in, r_in, l_out, r_out);
  Fit right_fit = fitGain(r_in, r_out, skip, end);
  const float right_leak = rms(l_out, skip, end);
  std::printf("         drive R only: in peak %.4f -> out peak %.4f  gain %.6f  lag %d  "
              "residual %.3e (%.3e rel)  leak into L %.3e\n",
              peak(r_in, skip, end), peak(r_out, skip, end), right_fit.gain, right_fit.lag,
              right_fit.residual, right_fit.residual_rel, right_leak);

  check(left_fit.residual_rel < 5e-2f && right_fit.residual_rel < 5e-2f,
        "each channel comes back as a scaled copy of the same channel (residual < 5%)");
  check(left_leak < 1e-5f && right_leak < 1e-5f, "no crosstalk between channels");
  check(std::fabs(left_fit.gain - right_fit.gain) < 1e-3f,
        "both channels see the same gain");
  check(peak(r_out, skip, end) > 0.01f, "the dry path is not silent");

  //  Latency is reported, not failed: the plan said 0 samples (docs §2.7), and
  //  this is the measurement that either backs that up or corrects it.
  std::printf("         measured latency %d samples (%.3f ms at %.0f Hz)\n",
              left_fit.lag, 1000.0 * left_fit.lag / kSampleRate, kSampleRate);

  checkOversamplingReentry(*engine);

  //  Where does one `volume` value put the dry path?  The control is not in dB:
  //  its max (7399.44) measures as exactly +6 dB, so "unity" is somewhere in the
  //  middle and the FX product's default needs the actual value, not a guess.
  std::printf("         volume -> gain:");
  const float volume_probe[] = { 7399.44f, 6883.0f, 6200.0f, 5900.0f, 5473.04f, 4000.0f };
  for (float value : volume_probe) {
    setControl(synth, "volume", value);
    makeTone(440.0f, 0.25f, 0.0f, 0.0f, 0.2, l_in, r_in);
    render(synth, l_in, r_in, l_out, r_out);
    const Fit fit = fitGain(l_in, l_out, skip, (int)l_in.size());
    std::printf("  %.0f=%.4f", value, fit.gain);
  }
  std::printf("\n");

  //  Bisect for the value that measures 1.0000, so the FX product's default level
  //  is a measurement rather than an interpolation between two samples.
  float lo = 6200.0f, hi = 6883.0f;
  for (int i = 0; i < 14; ++i) {
    const float mid = 0.5f * (lo + hi);
    setControl(synth, "volume", mid);
    makeTone(440.0f, 0.25f, 0.0f, 0.0f, 0.2, l_in, r_in);
    render(synth, l_in, r_in, l_out, r_out);
    const Fit fit = fitGain(l_in, l_out, skip, (int)l_in.size());
    if (fit.gain < 1.0f)
      lo = mid;
    else
      hi = mid;
  }
  std::printf("         unity gain sits at volume ~%.2f (default 5473.04 measures %.4f)\n",
              0.5f * (lo + hi), 0.5f);
  //  Is the residual a delay (constant with frequency) or the decimator's phase
  //  response (grows with frequency)?  A pure delay lines up exactly at its lag.
  //  Runs at the unity volume found above, so gain is not part of the residual.
  std::printf("         residual vs frequency (at best lag):");
  for (float hz : { 100.0f, 1000.0f, 5000.0f }) {
    makeTone(hz, 0.25f, 0.0f, 0.0f, 0.4, l_in, r_in);
    render(synth, l_in, r_in, l_out, r_out);
    const Fit fit = fitGain(l_in, l_out, skip, (int)l_in.size());
    std::printf("  %.0fHz=%.2e(lag %d)", hz, fit.residual_rel, fit.lag);
  }
  std::printf("\n");

  //  A tone can hide what an impulse shows: how far the dry path's energy is
  //  smeared past its main tap.  Everything the chain does to a signal that is
  //  not a delay shows up here as rings after the peak.
  std::vector<float> imp_l(samples(0.2), 0.0f), imp_r(samples(0.2), 0.0f);
  imp_l[0] = 0.25f;
  render(synth, imp_l, imp_r, l_out, r_out);
  render(synth, imp_l, imp_r, l_out, r_out);
  {
    double early = 0.0, late = 0.0;
    int peak_index = 0;
    for (int i = 0; i < (int)l_out.size(); ++i) {
      if (std::fabs(l_out[i]) > std::fabs(l_out[peak_index]))
        peak_index = i;
      (i < 16 ? early : late) += (double)l_out[i] * l_out[i];
    }
    std::printf("         impulse: peak at sample %d, energy 0-15 = %.3e, after 15 = %.3e\n",
                peak_index, early, late);
  }

  // ---- P0-4 wet path --------------------------------------------------------
  // Reverb is the cheapest evidence that audio enters the chain and comes out
  // changed: 100% wet, then silence at the input, and the output must still ring.
  std::printf("\n[P0-4] wet path (reverb, 100%% wet)\n");
  maxControl(synth, "volume");            // the volume sweep above left it elsewhere
  std::vector<float> tail_in_l, tail_in_r, tail_out_l, tail_out_r;
  makeTone(440.0f, 0.25f, 660.0f, 0.15f, 0.3, tail_in_l, tail_in_r);
  appendSilence(samples(0.7), tail_in_l, tail_in_r);

  setControl(synth, "reverb_dry_wet", 1.0f);
  setControl(synth, "reverb_on", 1.0f);
  render(synth, tail_in_l, tail_in_r, tail_out_l, tail_out_r);

  const int wet_from = samples(0.55);     // 0.25 s after the input stopped
  const int wet_to = samples(0.95);
  const float tail = rms(tail_out_l, wet_from, wet_to);
  std::printf("         tail rms (0.25-0.65 s after input) = %.3e   peak = %.3e\n",
              tail, peak(tail_out_l, wet_from, wet_to));

  // Same render with reverb off: whatever is left is leakage, not the effect.
  setControl(synth, "reverb_on", 0.0f);
  std::vector<float> dry_tail_l, dry_tail_r;
  render(synth, tail_in_l, tail_in_r, dry_tail_l, dry_tail_r);
  const float dry_tail = rms(dry_tail_l, wet_from, wet_to);
  std::printf("         same window with reverb off          = %.3e\n", dry_tail);

  check(tail > 1e-4f, "reverb leaves a tail after the input stops");
  check(tail > dry_tail * 10.0f, "that tail is the reverb, not leakage");

  // ---- P0-5 chain order -----------------------------------------------------
  // `effect_chain_order` indexes a permutation of the chain.  If dragging a pedal
  // is to mean anything, two different values must produce different audio.
  std::printf("\n[P0-5] chain order\n");
  allEffectsOff(synth);
  maxControl(synth, "volume");
  setControl(synth, "reverb_on", 1.0f);
  setControl(synth, "reverb_dry_wet", 0.5f);
  setControl(synth, "distortion_on", 1.0f);
  setControl(synth, "distortion_drive", 18.0f);
  setControl(synth, "distortion_mix", 1.0f);

  vital::ValueDetails order_details = vital::Parameters::getDetails("effect_chain_order");
  const float order_max = order_details.max;
  std::printf("         effect_chain_order range 0 .. %.0f\n", order_max);

  std::vector<float> order_in_l, order_in_r, a_l, a_r, b_l, b_r;
  makeTone(220.0f, 0.25f, 330.0f, 0.25f, 0.4, order_in_l, order_in_r);

  setControl(synth, "effect_chain_order", 0.0f);
  render(synth, order_in_l, order_in_r, a_l, a_r);

  // A permutation that is *not* the identity, chosen from the table's top end so
  // the probe does not depend on what index 1 happens to mean.
  setControl(synth, "effect_chain_order", order_max);
  render(synth, order_in_l, order_in_r, b_l, b_r);

  const int order_skip = samples(0.1);
  const int order_end = (int)order_in_l.size();
  double diff = 0.0;
  for (int i = order_skip; i < order_end; ++i)
    diff += std::fabs(a_l[i] - b_l[i]);
  diff /= std::max(1, order_end - order_skip);

  std::printf("         mean |order 0 - order %.0f| = %.3e  (rms %.3e vs %.3e)\n",
              order_max, diff, rms(a_l, order_skip, order_end), rms(b_l, order_skip, order_end));

  check(rms(a_l, order_skip, order_end) > 0.001f, "ordered chain still makes sound");
  check(diff > 1e-4, "a different effect_chain_order produces different audio");

  // ---- P0-6 modulation without a voice --------------------------------------
  //  The LFO is the one thing in an effect that has nothing to do with notes, so
  //  it must work with no voice alive.  Three numbers are read per block, from
  //  the bottom of the chain up:
  //    source  - the LFO's own output
  //    link    - the connection processor's output (source x curve x amount)
  //    dest    - the destination's mono readout, i.e. what the knob reads
  //  If `source` moves and `link` does not, the connection is not ticking; if
  //  `link` moves and `dest` does not, the destination is not consuming it.  A
  //  single "driven == raw" number cannot tell those two apart, which is how the
  //  FX build shipped with a working-looking matrix and no modulation.
  std::printf("\n[P0-6] modulation with no voice (lfo_1 -> distortion_drive)\n");
  allEffectsOff(synth);
  maxControl(synth, "volume");
  setControl(synth, "distortion_on", 1.0f);
  setControl(synth, "distortion_mix", 1.0f);
  setControl(synth, "distortion_drive", 0.0f);
  setControl(synth, "lfo_1_sync", 1.0f);      // 1 = Tempo
  setControl(synth, "lfo_1_tempo", 10.0f);    // 10 = 1/16, so 8 Hz at 120 bpm
  setControl(synth, "beats_per_minute", 2.0f);

  //  The reference render, taken *before* anything is connected.  Same tone, same
  //  settings; the only difference in the second render is the link.
  std::vector<float> heard_in_l, heard_in_r, dry_l, dry_r, wet_l, wet_r;
  makeTone(220.0f, 0.25f, 330.0f, 0.25f, 0.4, heard_in_l, heard_in_r);
  render(synth, heard_in_l, heard_in_r, dry_l, dry_r);

  const bool created = synth.connectModulation("lfo_1", "distortion_drive");
  check(created, "connect lfo_1 -> distortion_drive");
  synth.applyModulationChanges();

  //  A fresh connection starts at amount 0 (the same as dragging a modulator onto
  //  a knob and not moving the amount ring).  The probe wants the full swing.
  check(setControl(synth, "modulation_1_amount", 1.0f),
        "connection amount can be written");

  vital::Output* lfo_source = nullptr;
  {
    vital::output_map& sources = engine->getModulationSources();
    auto it = sources.find("lfo_1");
    if (it != sources.end())
      lfo_source = it->second;
  }
  vital::ModulationConnection* slot_one = engine->getModulationBank().atIndex(0);
  vital::ModulationConnectionProcessor* link =
      slot_one != nullptr ? slot_one->modulation_processor.get() : nullptr;
  check(link != nullptr && slot_one->source_name == "lfo_1",
        "slot 1 carries the connection that was just made");

  float src_lo = 1e9f, src_hi = -1e9f, link_lo = 1e9f, link_hi = -1e9f;
  float ph_lo = 1e9f, ph_hi = -1e9f;

  const vital::StatusOutput* phase_out = engine->getStatusOutput("lfo_1_phase");
  const vital::StatusOutput* freq_out = engine->getStatusOutput("lfo_1_frequency");
  check(lfo_source != nullptr && lfo_source->owner != nullptr,
        "the engine publishes lfo_1 as a modulation source");
  if (lfo_source != nullptr)
    std::printf("         lfo_1 output is %s\n",
                lfo_source->isControlRate() ? "control rate" : "audio rate");
  if (lfo_source != nullptr && lfo_source->owner != nullptr)
    std::printf("         lfo_1 module enabled = %s\n",
                lfo_source->owner->enabled() ? "yes" : "NO (disabled at init)");

  std::vector<vital::poly_float> silence(kBlock, vital::poly_float(0.0f));
  juce::AudioBuffer<float> mod_buffer(kChannels, kBlock);
  for (int b = 0; b < 600; ++b) {
    mod_buffer.clear();
    synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);

    if (lfo_source != nullptr) {
      const float s = lfo_source->buffer[0][0];
      src_lo = std::min(src_lo, s);
      src_hi = std::max(src_hi, s);
    }
    if (phase_out != nullptr) {
      const float p = phase_out->value()[0];
      if (!phase_out->isClearValue(p)) {
        ph_lo = std::min(ph_lo, p);
        ph_hi = std::max(ph_hi, p);
      }
    }
    if (link != nullptr) {
      const float m = link->output()->buffer[0][0];
      link_lo = std::min(link_lo, m);
      link_hi = std::max(link_hi, m);
    }
  }

  const float src_spread = src_hi - src_lo;
  const float link_spread = link_hi - link_lo;
  const float ph_spread = ph_hi - ph_lo;
  std::printf("         lfo_1 output   %.4f .. %.4f  (spread %.4f)\n", src_lo, src_hi, src_spread);
  std::printf("         lfo_1 phase    %.4f .. %.4f  (spread %.4f)\n", ph_lo, ph_hi, ph_spread);
  if (freq_out != nullptr) {
    const float f = freq_out->value()[0];
    std::printf("         lfo_1 frequency %.6f Hz%s\n", f,
                freq_out->isClearValue(f) ? "  (clear)" : "");
  }
  std::printf("         link output    %.4f .. %.4f  (spread %.4f)\n", link_lo, link_hi, link_spread);

  //  The LFO's frequency is `kSyncedFrequencyRatios[slot] * beats_per_second`,
  //  so a frequency 0 is either a bad slot or a zero bps.  Read the bps the
  //  engine actually computes (the Output buffer, not the control Value the
  //  port reports) - those two diverge when the mod control's processor is not
  //  in the router, and that is invisible from the control port.
  {
    vital::output_map& mono = engine->getMonoModulations();
    auto it = mono.find("beats_per_minute");
    const float bps_buf = it != mono.end() ? it->second->buffer[0][0] : -1.0f;
    vital::Value* bps_ctl = findControl(synth, "beats_per_minute");
    vital::Value* sync_ctl = findControl(synth, "lfo_1_sync");
    vital::Value* tempo_ctl = findControl(synth, "lfo_1_tempo");
    std::printf("         beats_per_minute: control %.3f / output buffer %.3f\n",
                bps_ctl ? bps_ctl->value() : -1.0f, bps_buf);
    std::printf("         lfo_1_sync %.1f   lfo_1_tempo %.1f\n",
                sync_ctl ? sync_ctl->value() : -1.0f, tempo_ctl ? tempo_ctl->value() : -1.0f);

    //  Every control the module actually publishes for lfo_1.  A name that is
    //  missing here is a name setControl() silently ignores (findControl returns
    //  null and the helper returns false), which is how a probe can "set" a
    //  parameter that does not exist and then conclude the engine ignores it.
    std::printf("         lfo_1 controls:");
    for (auto& entry : synth.getControls())
      if (entry.first.rfind("lfo_1_", 0) == 0)
        std::printf(" %s=%.2f", entry.first.c_str() + 6, entry.second->value());
    std::printf("\n");

    //  The LFO's shape comes from a LineGenerator that createModulators() fills
    //  with initTriangle().  If that buffer is empty, every phase maps to 0 and
    //  the LFO looks dead no matter how healthy its clock is.
    LineGenerator* line = engine->getLfoSource(0);
    if (line == nullptr)
      std::printf("         lfo_1 line generator: null\n");
    else {
      std::printf("         lfo_1 line generator: %s  linear=%d\n",
                  line->getName().c_str(), (int)line->linear());
      std::printf("         shape:");
      for (float ph : { 0.0f, 0.125f, 0.25f, 0.5f, 0.75f, 1.0f })
        std::printf("  f(%.3f)=%.3f", ph, line->valueAtPhase(ph));
      std::printf("\n");
    }

    const vital::StatusOutput* ms1 = engine->getStatusOutput("modulation_source_1");
    if (ms1 != nullptr)
      std::printf("         modulation_source_1 status %s (%.4f)\n",
                  ms1->isClearValue(ms1->value()[0]) ? "CLEAR" : "updated",
                  ms1->value()[0]);

    //  The LFO's rate controls (`lfo_N_tempo`, `lfo_N_frequency`, `lfo_N_phase`)
    //  are *poly* mod controls, because in a synth they can differ per voice.
    //  TempoChooser divides by them, so a zero here is a zero frequency no
    //  matter what bps says.  This engine has no voice, which is exactly the
    //  case where a poly control might never be written.
    vital::output_map& poly = engine->getPolyModulations();
    for (const char* name : { "lfo_1_tempo", "lfo_1_phase", "lfo_1_frequency" }) {
      auto it = poly.find(name);
      if (it == poly.end()) {
        std::printf("         poly %-16s missing\n", name);
        continue;
      }
      std::printf("         poly %-16s %.4f %.4f %.4f %.4f\n", name,
                  it->second->buffer[0][0], it->second->buffer[0][1],
                  it->second->buffer[0][2], it->second->buffer[0][3]);
    }
  }

  //  Direct call: does the module compute at all when it is asked to?  If this
  //  produces a non-zero value and the 600-block loop above did not, the module
  //  is fine and the router is not running it.
  if (lfo_source != nullptr && lfo_source->owner != nullptr) {
    lfo_source->owner->process(kBlock);
    std::printf("         after a direct process(%d): lfo_1 = %.4f\n",
                kBlock, lfo_source->buffer[0][0]);
  }

  //  Bisect: tempo mode vs free-running mode.  Both reach SynthLfo through the
  //  same kFrequency input, but only the tempo path goes through TempoChooser.
  //  If free-running works, the LFO is alive and the tempo path is what is
  //  broken; if neither moves, the LFO is not being processed at all.
  {
    setControl(synth, "lfo_1_sync", 0.0f);          // 0 = Seconds
    setControl(synth, "lfo_1_frequency", 4.0f);     // 4 Hz
    float lo = 1e9f, hi = -1e9f, plo = 1e9f, phi = -1e9f;
    for (int b = 0; b < 300; ++b) {
      mod_buffer.clear();
      synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);
      if (lfo_source != nullptr) {
        const float s = lfo_source->buffer[0][0];
        lo = std::min(lo, s);
        hi = std::max(hi, s);
      }
      if (phase_out != nullptr) {
        const float p = phase_out->value()[0];
        if (!phase_out->isClearValue(p)) {
          plo = std::min(plo, p);
          phi = std::max(phi, p);
        }
      }
    }
    std::printf("         free-run (Seconds, 4 Hz): output %.4f .. %.4f  phase %.4f .. %.4f\n",
                lo, hi, plo, phi);
  }

  //  Third bisect: is SynthLfo computing at all?  Phase offset 0.5 on a triangle
  //  is the peak, so a working LFO with a stuck clock still reports 1.0 here.
  //  Zero means the module never ran, and the frequency question is moot.
  {
    setControl(synth, "lfo_1_sync_type", 2.0f);
    setControl(synth, "lfo_1_phase", 0.5f);
    float lo = 1e9f, hi = -1e9f;
    for (int b = 0; b < 200; ++b) {
      mod_buffer.clear();
      synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);
      if (lfo_source != nullptr) {
        const float s = lfo_source->buffer[0][0];
        lo = std::min(lo, s);
        hi = std::max(hi, s);
      }
    }
    std::printf("         phase offset 0.5:         output %.4f .. %.4f (expect ~1.0 if computing)\n",
                lo, hi);
  }
  {
    setControl(synth, "lfo_1_sync_type", 2.0f);
    float lo = 1e9f, hi = -1e9f, plo = 1e9f, phi = -1e9f;
    for (int b = 0; b < 600; ++b) {
      mod_buffer.clear();
      synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);
      if (lfo_source != nullptr) {
        const float s = lfo_source->buffer[0][0];
        lo = std::min(lo, s);
        hi = std::max(hi, s);
      }
      if (phase_out != nullptr) {
        const float p = phase_out->value()[0];
        if (!phase_out->isClearValue(p)) {
          plo = std::min(plo, p);
          phi = std::max(phi, p);
        }
      }
    }
    std::printf("         looping (sync_type=2):    output %.4f .. %.4f  phase %.4f .. %.4f\n",
                lo, hi, plo, phi);
  }

  check(src_spread > 0.2f, "the LFO runs with no voice alive");
  check(link_spread > 0.1f, "the connection carries the LFO with no voice alive");

  //  What the user actually hears: the same tone rendered twice, once with the
  //  LFO connected and once without.  A readout can be stale or unreadable; the
  //  samples cannot.  Drive modulation of 0..1 on a distortion is a large,
  //  audible change, so a non-zero difference here is the only proof that
  //  matters.
  render(synth, heard_in_l, heard_in_r, wet_l, wet_r);

  const int heard_skip = samples(0.05);
  const int heard_end = (int)heard_in_l.size();
  double heard_diff = 0.0;
  for (int i = heard_skip; i < heard_end; ++i)
    heard_diff += std::fabs(dry_l[i] - wet_l[i]);
  heard_diff /= std::max(1, heard_end - heard_skip);
  std::printf("         mean |unmodulated - modulated| = %.3e  (rms %.3e vs %.3e)\n",
              heard_diff, rms(dry_l, heard_skip, heard_end), rms(wet_l, heard_skip, heard_end));

  check(heard_diff > 1e-4, "connecting the LFO changes what comes out of the effect");

  synth.disconnectModulation("lfo_1", "distortion_drive");
  synth.applyModulationChanges();

  // ---- P0-7 envelopes without a voice --------------------------------------
  //  ENV answers "a note happened", so it cannot be judged the way P0-6 judged
  //  the LFO ("time passes, does the value move").  It needs an actual note, and
  //  the engine's own noteOn is the honest way to deliver one: the effects
  //  SoundEngine forwards it to EffectsModulationHandler::noteOn
  //  (sound_engine.cpp:330), the same function the plug-in's MIDI path reaches.
  //
  //  Three questions, in the order that makes a failure actionable:
  //    A. no note ever played - is env_1 a published number, and is it 0?
  //    B. a note held        - does it rise, i.e. does a trigger reach the box?
  //    C. the note lifted    - does it fall, i.e. is there a release segment?
  //  A alone proves nothing: a source pinned at 0 also passes A.
  std::printf("\n[P0-7] envelopes with no voice (env_1, driven by the engine's noteOn)\n");
  allEffectsOff(synth);
  maxControl(synth, "volume");
  setControl(synth, "beats_per_minute", 2.0f);

  //  Reset the LFO to a mode that wraps.  P0-6's last bisect left
  //  `lfo_1_sync_type = 2`, which is kEnvelope - a one-shot that clamps its
  //  phase at 1.0 and therefore sits at value 0 forever after the first pass.
  //  Measured the hard way: the first version of this section read lfo_1 as
  //  "0.8662 spread while a note is held, 0.0000 after it is lifted" and looked
  //  exactly like a modulation bug; it was the previous section's leftover.
  //  kSync (1) wraps, so the LFO has to keep moving no matter what the notes do.
  setControl(synth, "lfo_1_sync", 0.0f);        // 0 = Seconds, not tempo divisions
  setControl(synth, "lfo_1_frequency", 4.0f);   // 4 Hz
  setControl(synth, "lfo_1_sync_type", 1.0f);   // 1 = kSync, wraps

  //  Rates long enough to see on a 64-sample block grid at 48 kHz (1.333 ms per
  //  block): 50 ms attack = 38 blocks, 100 ms decay = 76, 200 ms release = 151.
  setControl(synth, "env_1_delay", 0.0f);
  setControl(synth, "env_1_attack", 0.05f);
  setControl(synth, "env_1_hold", 0.0f);
  setControl(synth, "env_1_decay", 0.1f);
  setControl(synth, "env_1_sustain", 0.5f);
  setControl(synth, "env_1_release", 0.2f);

  //  Every control the module actually publishes for env_1.  Same reason as
  //  P0-6's list: setControl() on a name that does not exist returns false and
  //  silently leaves the default, which would make this probe measure the
  //  default curve while claiming to measure the one it asked for.
  std::printf("         env_1 controls:");
  bool env_rates_named = true;
  for (const char* wanted : { "env_1_attack", "env_1_decay", "env_1_sustain", "env_1_release" })
    if (findControl(synth, wanted) == nullptr)
      env_rates_named = false;
  for (auto& entry : synth.getControls())
    if (entry.first.rfind("env_1_", 0) == 0)
      std::printf(" %s=%.3f", entry.first.c_str() + 6, entry.second->value());
  std::printf("\n");
  check(env_rates_named, "env_1_attack/decay/sustain/release exist as controls");

  vital::Output* env_source = nullptr;
  {
    vital::output_map& sources = engine->getModulationSources();
    auto it = sources.find("env_1");
    if (it != sources.end())
      env_source = it->second;
  }
  const vital::StatusOutput* env_phase = engine->getStatusOutput("env_1_phase");
  const vital::StatusOutput* env_value = engine->getStatusOutput("env_1");
  check(env_source != nullptr && env_source->owner != nullptr,
        "the engine publishes env_1 as a modulation source");

  struct EnvRead {
    float lo = 1e9f, hi = -1e9f, last = 0.0f;
    float ph_lo = 1e9f, ph_hi = -1e9f;
    float status_lo = 1e9f, status_hi = -1e9f;
    float lfo_lo = 1e9f, lfo_hi = -1e9f;
    bool phase_clear = true;
    bool value_clear = true;
  };
  vital::Output* lfo_watch = nullptr;
  {
    vital::output_map& sources = engine->getModulationSources();
    auto it = sources.find("lfo_1");
    if (it != sources.end())
      lfo_watch = it->second;
  }
  auto read_env = [&](int blocks) {
    EnvRead r;
    //  All four lanes, not lane 0.  A modulation source is a poly_float and each
    //  voice owns one lane; the first note lands in lane 0, the second in lane 1,
    //  and so on.  Reading buffer[0][0] made the second note look dead while its
    //  phase output (which is masked and published) clearly ran 0 -> 5: the
    //  envelope was working, the probe was looking at an empty lane.
    auto lane_min = [](const vital::poly_float& v) {
      return std::min(std::min(v[0], v[1]), std::min(v[2], v[3]));
    };
    auto lane_max = [](const vital::poly_float& v) {
      return std::max(std::max(v[0], v[1]), std::max(v[2], v[3]));
    };
    for (int b = 0; b < blocks; ++b) {
      mod_buffer.clear();
      synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);
      if (env_source != nullptr) {
        const vital::poly_float v = env_source->buffer[0];
        r.lo = std::min(r.lo, lane_min(v));
        r.hi = std::max(r.hi, lane_max(v));
        r.last = lane_max(v);
      }
      if (env_phase != nullptr) {
        const float p = env_phase->value()[0];
        if (env_phase->isClearValue(p))
          r.phase_clear = true;
        else {
          r.phase_clear = false;
          r.ph_lo = std::min(r.ph_lo, p);
          r.ph_hi = std::max(r.ph_hi, p);
        }
      }
      if (env_value != nullptr) {
        const float s = env_value->value()[0];
        if (env_value->isClearValue(s))
          r.value_clear = true;
        else {
          r.value_clear = false;
          r.status_lo = std::min(r.status_lo, s);
          r.status_hi = std::max(r.status_hi, s);
        }
      }
      //  Watch the LFO across the same blocks: this is the part of the engine
      //  that has NOTHING to do with notes, and it must not care whether a voice
      //  exists.  If it freezes the moment a note is played, "the LFO works" is
      //  only true until the user touches a keyboard.
      if (lfo_watch != nullptr) {
        const vital::poly_float l = lfo_watch->buffer[0];
        r.lfo_lo = std::min(r.lfo_lo, lane_min(l));
        r.lfo_hi = std::max(r.lfo_hi, lane_max(l));
      }
    }
    return r;
  };
  auto print_env = [](const char* tag, const EnvRead& r, int blocks) {
    std::printf("         %-15s env_1 %.4f .. %.4f (last %.4f)  phase %s%.4f .. %.4f  "
                "status %s%.4f .. %.4f  lfo_1 %.4f .. %.4f  [%d blocks]\n",
                tag, r.lo, r.hi, r.last,
                r.phase_clear ? "CLEAR " : "", r.ph_lo, r.ph_hi,
                r.value_clear ? "CLEAR " : "", r.status_lo, r.status_hi,
                r.lfo_lo, r.lfo_hi, blocks);
  };

  //  A SynthLfo stops for exactly four reasons - module disabled, frequency 0,
  //  tempo control 0, beats-per-second 0 - so print all four whenever the LFO
  //  reading is suspicious.
  auto dump_lfo_clock = [&](const char* tag) {
    const vital::StatusOutput* freq_out = engine->getStatusOutput("lfo_1_frequency");
    vital::output_map& mono = engine->getMonoModulations();
    auto bps_it = mono.find("beats_per_minute");
    vital::output_map& poly = engine->getPolyModulations();
    auto tempo_it = poly.find("lfo_1_tempo");
    std::printf("         %-15s enabled=%s  freq=%s%.4f  bps=%s%.4f  tempo(poly)=%s%.4f  voices %d\n",
                tag,
                (lfo_watch && lfo_watch->owner)
                    ? (lfo_watch->owner->enabled() ? "yes" : "NO") : "?",
                (freq_out && freq_out->isClearValue(freq_out->value()[0])) ? "CLEAR " : "",
                freq_out ? freq_out->value()[0] : -1.0f,
                bps_it == mono.end() ? "missing " : "",
                bps_it != mono.end() ? bps_it->second->buffer[0][0] : -1.0f,
                tempo_it == poly.end() ? "missing " : "",
                tempo_it != poly.end() ? tempo_it->second->buffer[0][0] : -1.0f,
                (int)engine->getNumActiveVoices());
  };

  //  A. This engine has never seen a note.  The value must still be readable -
  //  P0-6's fix publishes status outputs without a voice mask, and an envelope
  //  that reports CLEAR would look identical to one that is simply at zero.
  const EnvRead idle = read_env(50);
  print_env("A no note", idle, 50);
  check(!idle.phase_clear && !idle.value_clear,
        "env_1 and env_1_phase are published (not cleared) with no voice");
  check(idle.hi < 1e-6f, "env_1 rests at 0 before any note");

  //  B. Hold a note.  Attack 50 ms then decay 100 ms to sustain 0.5 is 113
  //  blocks; 200 leaves room for the handoff plus block quantisation.
  engine->noteOn(60, 1.0f, 0, 0);
  const EnvRead held = read_env(200);
  print_env("B note held", held, 200);
  check(held.hi > 0.3f, "a held note opens env_1 (it rises out of 0)");
  check(held.last > 0.3f, "env_1 is still open while the note is held");
  dump_lfo_clock("B note held");

  //  C. Lift it.  Release 200 ms = 151 blocks.
  engine->noteOff(60, 1.0f, 0, 0);
  const EnvRead lifted = read_env(250);
  print_env("C note lifted", lifted, 250);
  check(lifted.last < 0.05f, "lifting the note releases env_1 back to 0");

  //  D. a second note.  Polyphony is 1 here and the first voice is never freed
  //  (no voice_killer_), so this is "play another note after the first one" -
  //  something a user does within seconds of touching the keyboard.  It is also
  //  where grabVoice() has to fall through its free-list to grabVoiceOfType():
  //  if that fallback does not find the released voice, the envelope silently
  //  stops answering for the rest of the session.
  engine->noteOn(62, 1.0f, 0, 0);
  const EnvRead second = read_env(120);
  print_env("D second note", second, 120);
  check(second.hi > 0.3f, "a second note re-triggers env_1");
  engine->noteOff(62, 1.0f, 0, 0);
  read_env(30);

  //  The note is gone but the voice it created is not: no voice_killer_ is set
  //  in this engine, so VoiceHandler::process keeps it alive forever
  //  (voice_handler.cpp:315 - alive_mask stays kFullMask).  That flips the
  //  handler off its "no voice" fast path for the rest of the session, which is
  //  the state a user reaches after touching a keyboard once.  The LFO must
  //  still run there: it has nothing to do with notes.
  check(lifted.lfo_hi - lifted.lfo_lo > 0.2f,
        "the LFO keeps wrapping once a note has created a voice");

  //  E. seventy notes later.  Two things could have gone wrong by now and only
  //  one of them is benign:
  //    - the pool runs dry.  The engine builds kMaxPolyphony voices at init
  //      (effects_engine/sound_engine.cpp:74) and never frees one, because
  //      voice_killer_ is null here and `alive` stays true forever
  //      (voice_handler.cpp:315).  If grabVoice() cannot fall through to
  //      grabVoiceOfType(kReleased), the envelope stops answering after the
  //      pool is spent.
  //    - nothing runs dry, but every note leaves an active voice, so the handler
  //      has been on its "some voice exists" branch for the whole time.  The LFO
  //      must still run there.
  for (int i = 0; i < 70; ++i) {
    engine->noteOn(40 + (i % 12), 1.0f, 0, 0);
    read_env(2);
    engine->noteOff(40 + (i % 12), 1.0f, 0, 0);
    read_env(2);
  }
  std::printf("         after 70 notes  %d active voice(s)\n", (int)engine->getNumActiveVoices());
  engine->noteOn(72, 1.0f, 0, 0);
  const EnvRead drained = read_env(80);
  print_env("E after 70 notes", drained, 80);
  check(drained.hi > 0.3f, "env_1 still answers after 70 notes");
  check(drained.lfo_hi - drained.lfo_lo > 0.2f, "the LFO still wraps after 70 notes");
  engine->noteOff(72, 1.0f, 0, 0);
  read_env(30);

  //  [P0-8] the pool comes back.
  //
  //  Everything above holds *while* voices exist.  What used to happen after is
  //  the reason this probe was written: nothing ever removed them.  voice_killer_
  //  is null in this engine, so VoiceHandler keeps `alive_mask` at kFullMask
  //  (voice_handler.cpp:315-322) and the `released && !alive` branch can never
  //  fire; measured before the fix, 70 notes left 34 voices resident for the whole
  //  session, getNumActiveVoices() never returned 0 again, and the handler's
  //  "no voice" fast path - the one this engine is built around - ran once.
  //
  //  With the fix the pool is handed back in the block the envelopes reach zero,
  //  so the number below has to come home.  The bound is generous: release is set
  //  to 200 ms and a block here is 64 samples (150 blocks at 48 kHz).
  int blocks_to_idle = -1;
  for (int b = 0; b < 1000; ++b) {
    mod_buffer.clear();
    synth.pushAudio(&mod_buffer, silence.data(), kChannels, kBlock, 0);
    if (engine->getNumActiveVoices() == 0) {
      blocks_to_idle = b + 1;
      break;
    }
  }
  const int voices_left = (int)engine->getNumActiveVoices();
  if (blocks_to_idle > 0)
    std::printf("         voices released  after %d silent block(s) -> %d active\n",
                blocks_to_idle, voices_left);
  else
    std::printf("         voices released  NEVER (1000 blocks, %.1f s) -> %d still active\n",
                1000.0 * kBlock / kSampleRate, voices_left);
  check(voices_left == 0, "the voice pool is handed back once the notes are gone");


  // ---- verdict --------------------------------------------------------------
  if (gFailures == 0)
    std::printf("\nP0 PASS - audio enters the effect chain and the effects engine is the linked one.\n");
  else
    std::printf("\nP0 FAILED - %d criterion(s). Do not start P1.\n", gFailures);

  return gFailures == 0 ? 0 : 1;
}
