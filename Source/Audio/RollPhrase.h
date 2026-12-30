#pragma once
#include "PhraseRender.h"
#include "../PresetDemo.h"

namespace erra_analysis
{
// One immutable pass through the instrument's own performance. Never read a
// DAW timeline, run the live sequencer or send controller events to its GUI.
struct RollPhrase
{
    struct Event { int frame, status, key, value; };
    std::vector<Event> events;
    PhraseJson report;

    std::string prepare (PhrasePlan& plan, const PhraseJson& spec, int rate, int channels,
                         const errasynth::NotePattern* project, double projectBpm,
                         const errasynth::PresetDemo* demo)
    {
        if (! spec.is_object() || ! spec.count ("source") || ! spec.at ("source").is_string()
            || spec.size() != 1 + spec.count ("tailSeconds")
            || (spec.count ("tailSeconds") && ! spec.at ("tailSeconds").is_number()))
            return "use source project or demo with optional tailSeconds only";
        const auto source = spec.at ("source").get<std::string>();
        const auto tail = spec.value ("tailSeconds", 1.);
        if (rate < 16000 || rate > 384000 || channels < 1 || ! std::isfinite (tail) || tail < 0 || tail > 15)
            return "check the prepared sample rate and tailSeconds (0..15)";

        plan = PhrasePlan {};
        events.clear();
        report = PhraseJson::object();
        double duration = 0;
        if (source == "project")
        {
            if (! project || ! project->count)
                return "PROJECT is empty. Use the preset demo or supply phrase notes.";
            const auto& p = *project;
            if (! std::isfinite (projectBpm) || projectBpm < 20. || projectBpm > 300.
                || p.count < 1 || p.count > 128 || p.length != p.clampedLength()
                || ! std::isfinite (p.swing) || ! p.wheel.fits (p.length * p.wheelScale))
                return "check PROJECT timing, CC1 and note count (1..128)";
            plan.bpm = projectBpm;
            const double beat = 60. / plan.bpm;
            duration = p.ticksToPpq (p.length) * beat;
            report["swingTicks"] = p.swingTicks();
            for (int i = 0; i < p.wheel.count; ++i)
                events.push_back ({juce::roundToInt (p.wheel.tick (i) * beat * rate / p.wheel.ppq),
                                   176, 1, p.wheel.value (i)});
            for (int i = 0; i < p.count; ++i)
            {
                const auto& n = p.notes[i];
                if (n.start < 0 || n.start >= p.length || n.length < 1 || n.length > p.length
                    || p.noteEndTicks (n) > p.length || n.pitch < 0 || n.pitch > 127
                    || ! std::isfinite (n.velocity) || n.velocity < 0 || n.velocity > 1)
                    return "fit PROJECT notes and swing inside the loop";
                const int velocity = juce::MidiMessage::noteOn (1, n.pitch, n.velocity).getVelocity();
                const auto on = juce::roundToInt (p.noteStartPpq (n) * beat * rate);
                const auto off = juce::roundToInt (p.noteEndPpq (n) * beat * rate);
                if (! velocity || off <= on) return "check PROJECT note velocity and duration";
                events.push_back ({off, 128, n.pitch, 0});
                events.push_back ({on, 144, n.pitch, velocity});
            }
            // At a shared frame, process the wheel, releases and then attacks.
            std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) {
                const auto order = [] (int status) { return status == 176 ? 0 : status; };
                return a.frame != b.frame ? a.frame < b.frame : order (a.status) < order (b.status);
            });
            bool active[128] {};
            for (const auto& e : events)
                if (e.status != 176)
                {
                    if (e.status == 144 && active[e.key]) return "PROJECT has overlapping notes of the same pitch";
                    active[e.key] = e.status == 144;
                }
        }
        else if (source == "demo")
        {
            if (! demo) return "this preset has no playable DEMO. Use PROJECT or supply phrase notes.";
            // Use decoded SMF times, channels and event order. The display
            // projection is quantized and loses tempo and controller detail.
            if (demo->events.size() > 2048) return "DEMO exceeds 2048 events. Supply a shorter phrase.";
            plan.bpm = demo->bpm;
            duration = demo->seconds;
            report["ignoredPitchBends"] = demo->pitchBendCount;
            report["ignoredOtherControllers"] = demo->otherControlCount;
            report["ignoredOtherMessages"] = demo->otherChannelCount;
            for (const auto& e : demo->events)
                events.push_back ({juce::roundToInt (e.time * rate), e.status, e.key, e.value});
        }
        else return "select project or demo";

        if (! std::isfinite (duration) || duration <= 0 || duration + tail > 30.0000001
            || ! std::isfinite (plan.bpm) || plan.bpm < 20 || plan.bpm > 300)
            return "one performance including the tail must fit within 30 seconds. Supply a shorter phrase.";
        const int body = juce::roundToInt (duration * rate);
        plan.frames = body + juce::roundToInt (tail * rate);
        if (plan.frames < rate / 20 || plan.frames > 30 * rate || plan.frames > 5760000)
            return "phrase including tail requires 0.05..30 seconds and at most 5760000 frames";
        plan.timing = {{"source", source}, {"rate", rate}, {"channels", channels}, {"frames", plan.frames},
                       {"bodyFrames", body}, {"bpm", plan.bpm}};
        int notes = 0, wheels = 0, tempos = 0;
        for (const auto& e : events)
        {
            if (e.status == 255) ++tempos;
            else if (e.status >= 176) ++wheels;
            else if ((e.status >> 4) == 9 && e.value)
            {
                if (! notes++) { plan.firstNote = e.key; plan.firstVelocity = e.value; }
            }
            else plan.lastOff = std::max (plan.lastOff, e.frame);
            plan.timing["events"].push_back ({e.frame, e.status, e.key, e.value});
        }
        if (notes < 1 || notes > 128 || ! plan.lastOff || plan.lastOff > body)
            return "use a playable performance with 1..128 notes";
        report["source"] = source;
        report["notes"] = notes;
        report["cc1"] = wheels;
        report["tempoEvents"] = tempos;
        report["bodyFrames"] = body;
        return {};
    }

    template <typename Synth>
    int advance (Synth& synth, size_t& next, int pos, int end) const
    {
        // Split blocks at CC1 and tempo changes, like the native DEMO player.
        while (next < events.size())
        {
            const auto& e = events[next];
            if (e.frame >= end) break;
            if (e.status >= 176 && e.frame > pos) return e.frame;
            const int channel = e.status & 15;
            if (e.status == 255) synth.setBpm (6.e7f / e.value);
            else if (e.status >= 176) synth.setModWheel (e.value / 127.f, channel);
            else if ((e.status >> 4) == 9 && e.value)
                synth.noteOn (e.key, e.value / 127.f, e.frame - pos, channel);
            else synth.noteOff (e.key, e.value / 127.f, e.frame - pos, channel);
            ++next;
        }
        return end;
    }
};
}
