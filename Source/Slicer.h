// Cutting one recording into the pieces a kit is made of.
//
// This is S1 of the slice work: the piece nobody has to guess about. A drum
// loop, a percussion take, a beat someone bounced - the transients are the
// structure, and "one hit, one key" is a description of the audio rather than a
// belief about it. The pitched instrument (one sample per note, transposed from
// its own root) is deliberately parked at P2: measured on real stems, 30 s of
// material covered 7-9 pitch classes and polyphonic takes sliced into chords, so
// it fails on exactly the input a user is most likely to bring. Drums do not
// have that failure mode.
//
// What this is not: a note detector. `TranscribeEngine` needs the model for that
// and refits the audio to 22050 Hz and 2 s windows; a kit only needs to know
// where the hits are. Nothing here calls ONNX, and nothing here measures pitch -
// a slice has no root, it has the key it was placed on.
//
// The detector is spectral flux with an adaptive threshold:
//
//   * per frame: Hann window -> FFT -> magnitude -> log1p compression, so a
//     loud kick cannot hide a hi-hat in the same frame;
//   * flux = sum of the positive magnitude differences, which is the "something
//     just switched on" signal as opposed to "something is loud right now";
//   * threshold walks with the material - median of a +-window around each
//     frame, plus a margin scaled by the file's own 90th percentile. A quiet
//     take and a loud one therefore get the same number of hits for the same
//     number of hits, which a fixed threshold cannot do.
//
// Both numbers `sensitivity` moves are in the margin, not in the median, so
// turning it up adds the quiet hits without moving the line that separates them.

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <vector>

namespace osslice
{

//  One hit. `start`..`end` are sample points, end exclusive, and they are the
//  region a caller copies - not the transient itself.
struct Piece
{
    int start = 0;
    int end = 0;

    //  Where the hit's loudest sample sits, relative to start, and how loud it
    //  was. The peak is what "the strongest pieces" is decided by when there are
    //  more hits than keys; the offset is what a later preview would draw a
    //  stem from rather than from the region's midpoint.
    int peakIndex = 0;
    float peak = 0.0f;
};

struct Options
{
    //  0..1. Higher cuts more: it lowers the margin above the local median.
    //  0.4 is what measured best on real material: 0.5 turned a 30 s drum loop
    //  into 144 pieces where 109 were hits, and 0.3 started losing the quiet
    //  ones. Both were counted, not guessed.
    float sensitivity = 0.4f;

    //  Two hits closer together than this are one hit, keeping the stronger.
    //  Below ~30 ms it stops distinguishing a flam from a single drum; above
    //  ~120 ms a fast hi-hat pattern starts losing hits.
    int minGapMs = 40;

    //  Pieces shorter than this are folded into the piece before them rather
    //  than becoming keys: a 6 ms fragment is a detector artefact, and a key
    //  that plays 6 ms of nothing is a key the user reports as broken.
    int minPieceMs = 25;

    //  Two hits closer than this to the sound's own end produce a piece with
    //  almost no tail; the ceiling keeps a long take from producing more keys
    //  than the table has.
    int maxSlices = 64;

    //  Hits per second above which the material is not a kit.
    //
    //  Measured on real stems at sensitivity 0.4: drums 3.6/s, piano 2.3/s, a
    //  vocal take 2.9/s - and a sustained violin 13.1/s, because every bow
    //  change and every vibrato cycle is a spectral change and the detector
    //  faithfully reports all of them. The number that separates them is not
    //  how hard a piece starts (0.31 for drums, 0.19 for the violin - too close
    //  to use) but how many pieces a second the material produces.
    //
    //  8/s sits well clear of both sides. A 16th-note hi-hat at 140 BPM is
    //  9.3/s and would be refused, which is correct: 280 hi-hats are not a kit,
    //  they are a loop, and the answer is to load a shorter excerpt.
    float maxDensityPerSecond = 8.0f;

    //  Cut it anyway. The number above is a judgement about material ("this is
    //  a loop, not a kit") and a judgement can be wrong about a file the user
    //  knows better than the detector does - a dense break, a hi-hat pattern
    //  they deliberately want mapped out.
    //
    //  What this does *not* do is simply lift the ceiling. There are still only
    //  maxSlices keys, and the pieces kept by that ceiling are the ones from the
    //  start in time order - so "ignore the guard" would hand back the opening
    //  seconds of a selection the user framed as a whole, with nothing to say
    //  the rest existed. With this on, the cuts are instead thinned to one per
    //  equal window across the whole material: same count, all of it covered.
    //  See `thinOnePerWindow` in Slicer.cpp.
    bool force = false;
};

struct Result
{
    bool ok = false;
    juce::String note;              //  why this many, or why none - spoken to a user

    std::vector<Piece> pieces;

    //  What the detector saw before the ceiling and the length filter. The
    //  difference between this and pieces.size() is the report.
    int onsetsFound = 0;
    int droppedShort = 0;
    int droppedSilent = 0;
    int droppedOver = 0;            //  past maxSlices
    float density = 0.0f;           //  hits per second the detector found

    //  Written only when the density guard fired, in both directions: a caller
    //  that was refused needs the number to *offer* the cut ("cut anyway (64)")
    //  and a caller that forced it needs the number to report what it got. It is
    //  computed from the same onset list the guard looked at, so the promise and
    //  the delivery are the same number by construction - a button that says 64
    //  and delivers 61 would be worse than no button.
    int forcedPieces = 0;
    bool forced = false;            //  `pieces` below came through Options::force

    float threshold = 0.0f;         //  the margin that was used, for the report

    //  The detector's own numbers. Here because "no transients found" is a
    //  sentence that can mean four different things - silent input, a margin
    //  above everything, every candidate rejected as a non-maximum, or every
    //  hit merged into the next one - and a caller looking at a file that should
    //  have produced a kit has no way to tell them apart from the outside.
    int frames = 0;
    float fluxP50 = 0.0f;
    float fluxP90 = 0.0f;
    float fluxPeak = 0.0f;
    int aboveLine = 0;              //  frames over localMedian + margin
    int localMaxima = 0;            //  ... and also a local maximum
};

//  Detect and cut. `audio` is read only; the pieces index into it and the caller
//  copies (and fades) from there.
Result slice (const juce::AudioBuffer<float>& audio, double sampleRate, const Options& options);

//  The detector alone, for a caller that wants to draw the cut lines before
//  committing to a table. Same code path as slice() - a preview that disagrees
//  with the result is worse than no preview.
//
//  `out` receives the detector's own numbers even when nothing is returned,
//  which is the only way to say *why* a file produced no pieces.
std::vector<int> detectOnsets (const juce::AudioBuffer<float>& audio, double sampleRate,
                               const Options& options, Result* out = nullptr);

//  The names a kit's keys get, in order. Kept next to the slicer because a piece
//  and its key are one thing to a user: "02" on the zone row has to be the
//  second hit they can hear.
juce::String pieceName (int index, int total);

} // namespace osslice
