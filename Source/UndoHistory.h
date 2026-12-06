#pragma once

#include <deque>
#include <juce_core/juce_core.h>

// ================= undo history =================
//
// A stack of whole-state snapshots, not a log of parameter diffs.
//
// Why whole state: the things a user most wants back are not VST parameters.
// An LFO shape, a modulation route, a swapped wavetable and a dragged module
// card change the engine's state without ever moving a host-visible value, so
// a diff drawn from setControlValue() could not restore them. Serum 2 does the
// same thing for the same reason - it will undo a preset switch back to the
// exact "modified" star (measured, see docs), which is a UI flag, not a
// parameter. The snapshot is therefore the same three strings the project blob
// already carries:
//
//   engine  - vital->stateToString(): every parameter, the modulation matrix,
//             the LFO/envelope settings, the wavetable references and the
//             inline sample data.
//   modules - userModulesToJson(): rack order, slot, module path, knob values.
//   pattern - the piano roll's NotePattern.
//
// The fourth segment of the project blob (the AI session id) is deliberately
// absent: undoing a knob must not switch the user's conversation out from
// under them.
//
// Cost, measured on the real preset library rather than guessed: a plain patch
// is ~57 KB once the inline sample data is set aside, and 854 scalar
// parameters are only 3.3 KB of that. The 172 KB / 1.5 MB figures belong to
// patches carrying sample audio, so the byte budget below is what keeps a
// sample-heavy patch from eating the whole stack.
//
// Rebase semantics: the stack is linear with a cursor, so undo/redo is a move
// along it and a new edit at an older position drops the redo branch. That is
// the same shape as a text editor, and the reason redo can be offered at all
// - the AI page's 20-step undo has no redo precisely because it only keeps a
// list of things that happened.
namespace osundo
{

struct Snapshot
{
    juce::String engine;
    juce::String modules;
    juce::String pattern;

    bool operator== (const Snapshot& other) const
    {
        return engine == other.engine
            && modules == other.modules
            && pattern == other.pattern;
    }

    bool operator!= (const Snapshot& other) const { return ! operator== (other); }

    // String::length(), not getNumBytesAsUTF8(): these three are JSON and
    // numbers, so the two agree, and the budget is a guard rail rather than an
    // accounting ledger.
    juce::int64 byteSize() const
    {
        return (juce::int64) engine.length()
             + (juce::int64) modules.length()
             + (juce::int64) pattern.length();
    }
};

class History
{
public:
    // Steps and bytes are both caps, whichever bites first. 64 steps matches
    // what the piano roll already offers and clears the >= 20 Serum 2 was
    // measured to keep; 64 MB is roughly 1100 steps of a plain patch and 42 of
    // a sample-heavy one, which is the range that actually matters.
    static constexpr int        kMaxSteps = 64;
    static constexpr juce::int64 kMaxBytes = 64ll * 1024 * 1024;

    // Start from a known state. Called on construction and whenever the host
    // restores the project: old snapshots point at engine objects that a
    // wholesale state load has already replaced, so they must not survive.
    void reset (Snapshot initial)
    {
        states_.clear();
        bytes_ = 0;
        cursor_ = 0;
        push (std::move (initial));
    }

    void clear()
    {
        states_.clear();
        bytes_ = 0;
        cursor_ = 0;
    }

    bool empty() const { return states_.empty(); }

    // Record the state the engine is in now. Returns false when nothing
    // changed, which is the normal case for a mouseDown that never moved and
    // for setters that write the value they already had - and is what keeps
    // "one drag is one step" honest without a timer deciding it.
    bool commit (const Snapshot& state)
    {
        if (states_.empty())
        {
            push (state);
            return true;
        }

        if (states_[cursor_] == state)
            return false;

        // Editing from an older position: the future that was there can no
        // longer be reached, exactly like a text editor's redo branch.
        while (states_.size() > cursor_ + 1)
        {
            bytes_ -= states_.back().byteSize();
            states_.pop_back();
        }

        push (state);
        trim();
        return true;
    }

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ + 1 < states_.size(); }

    // Replace the entry the cursor is on with the state the engine is really
    // in, keeping the step count. This is what an applied snapshot needs: a
    // restored module chain settles a handful of values of its own while it is
    // being re-instantiated - a freshly built card re-seeds every slot base -
    // and those belong to the step that was just restored, not to a new edit
    // sitting on top of it. Without this, every redo of a module change pushed
    // a step of its own and the next Ctrl+Z looked like it did nothing.
    bool absorb (const Snapshot& state)
    {
        if (states_.empty())
        {
            push (state);
            return true;
        }

        if (states_[cursor_] == state)
            return false;

        bytes_ -= states_[cursor_].byteSize();
        bytes_ += state.byteSize();
        states_[cursor_] = state;
        return true;
    }
    // Move the cursor and hand back the state to apply. nullptr when there is
    // nowhere to go. The caller applies it; this class never touches the engine.
    const Snapshot* undo()
    {
        if (! canUndo())
            return nullptr;
        --cursor_;
        return &states_[cursor_];
    }

    const Snapshot* redo()
    {
        if (! canRedo())
            return nullptr;
        ++cursor_;
        return &states_[cursor_];
    }

    const Snapshot* current() const
    {
        return states_.empty() ? nullptr : &states_[cursor_];
    }

    int depth() const { return (int) states_.size(); }
    int position() const { return (int) cursor_; }

private:
    void push (Snapshot state)
    {
        bytes_ += state.byteSize();
        states_.push_back (std::move (state));
        cursor_ = states_.size() - 1;
    }

    // Drop the oldest entries when the budget is exceeded. Never drops the
    // entry the cursor is on: a snapshot over budget is still better than a
    // stack that has forgotten where the user actually is.
    void trim()
    {
        while ((int) states_.size() > kMaxSteps || bytes_ > kMaxBytes)
        {
            if (cursor_ == 0 || states_.size() <= 1)
                break;
            bytes_ -= states_.front().byteSize();
            states_.pop_front();
            --cursor_;
        }
    }

    std::deque<Snapshot> states_;
    std::size_t cursor_ = 0;
    juce::int64 bytes_ = 0;
};

} // namespace osundo
