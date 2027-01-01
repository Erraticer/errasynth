#pragma once

#include "ErraSynthTheme.h"
#include "UiSettings.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>

namespace osui
{
// Message-thread only. The owner retains the audio, recipes and undo records.
// Mount below the log, above the existing input. One request per user action.
// Echo the complete request into the matching completion, via a SafePointer.
class WaveCompare final : public juce::Component, public ostheme::SkinAware,
                          private juce::Timer
{
public:
    struct Note
    {
        int midi = 60, velocity = 102;  // velocity / 127.0 for analyzeIsolated
        double seconds = 2.0;
    };
    struct Row
    {
        juce::String name, change, listenFor;
        // Optional mono or linked-stereo peak envelope, common scale [0,1].
        std::array<float, 96> peaks {};
        std::array<float, 192> wave {};
    };
    struct Batch
    {
        juce::String auditionId;
        std::array<Row, 4> rows;        // current + 2 model or 3 local versions
        juce::String error;
    };
    enum class Action { generate, play, stop, apply, cancel };
    struct Request
    {
        Action action;
        std::uint64_t serial;
        juce::String auditionId;
        int slot;                       // 0..2
        int index;                      // 0..3, -1 for whole batch
        Note note;
    };
    enum class Reason { stale, presetChanged, undoConflict };
    enum class Result { applied, busy, failed, stale };

    // stop carries the serial of the play being cancelled. Cancel also
    // invalidates any outstanding generation. Never start audio on generate.
    std::function<void (Request)> onRequest;
    std::function<void()> onHeightChanged;

    WaveCompare()
    {
        setTitle ("波表对比");
        for (int i = 0; i < 4; ++i)
        {
            add (plays[i], "listen" + juce::String (i), [this, i] { listen (i); });
            if (i > 0)
                add (applies[i - 1], "apply" + juce::String (i), [this, i] { apply (i); });
        }
        add (again, "generate", [this] { begin (slot, note); });
        add (cancel, "cancel", [this] { dismiss(); });
        again.setTooltip ("按当前音色重新渲染同一对候选，不调用模型，不自动播放");
        update();
    }

    static constexpr int fullHeight = 184, smallHeight = 40;
    int preferredHeight() const
    {
        return state == State::closed ? 0 : state == State::ready || state == State::applying
                                                ? fullHeight + (localExample ? 46 : 0) : smallHeight;
    }

    // Explicit opt-in entry point. Returns false for invalid conditions or
    // while a commit is pending. Regeneration always obtains a new ticket.
    bool begin (int oscSlot, Note single)
    {
        if (! onRequest || state == State::applying || oscSlot < 0 || oscSlot > 2
            || single.midi < 0 || single.midi > 127 || single.velocity < 1 || single.velocity > 127
            || ! std::isfinite (single.seconds) || single.seconds < 0.05 || single.seconds > 5)
            return false;
        if (! stopPreview()) return false;
        heard.fill (false);
        focusRow = 2;
        slot = oscSlot;
        note = single;
        batch = {};
        hint.clear();
        state = State::generating;
        const auto request = next (Action::generate, -1);
        if (update() && serial == request.serial) send (request);
        return true;
    }

    bool generated (const Request& request, Batch result)
    {
        if (state != State::generating || ! matches (request, Action::generate)) return false;
        if (result.auditionId.trim().isEmpty())
        {
            hint = result.error;
            state = State::failed;
            update();
            return false;
        }
        batch = std::move (result);
        state = State::ready;
        if (update() && localExample && canListen && isShowing() && hasKeyboardFocus (true))
            plays[2].grabKeyboardFocus();
        return true;
    }

    // Normalised progress comes from actual playback. Done covers both
    // natural completion and a controller-side refusal to play.
    void progress (const Request& request, float position)
    {
        if (! playing (request) || ! std::isfinite (position)) return;
        if (! permitted()) { refreshPermission(); return; }
        fraction = juce::jlimit (0.0f, 1.0f, position);
        if (localExample && active > 0 && fraction > 0 && ! heard[(size_t) active])
        {
            heard[(size_t) active] = true;
            update();
            return;
        }
        repaint (lane (active));
    }

    void finished (const Request& request, bool failed = false)
    {
        if (! playing (request)) return;
        active = -1;
        fraction = 0;
        hint = failed ? "试听失败，请重试" : "";
        update();
    }

    bool applied (const Request& request, Result result)
    {
        if (state != State::applying || ! matches (request, Action::apply)
            || request.index != committing) return false;
        if (result == Result::busy)
        {
            state = State::ready;
            hint = "合成器忙，请稍后重试";
        }
        else
        {
            state = result == Result::applied ? State::applied
                  : result == Result::stale ? State::stale : State::applyFailed;
        }
        update();
        return true;
    }

    // Call on the current patch's change notification, not on a stale worker.
    // The controller must also verify identity at commit and undo time.
    void invalidate (Reason why)
    {
        if (state == State::closed || ! stopPreview()) return;
        ++serial;
        state = why == Reason::presetChanged ? State::preset
              : why == Reason::undoConflict ? State::conflict : State::stale;
        update();
    }

    // Call before detaching the owner. In-flight applies are not cancellable.
    void dismiss()
    {
        if (state == State::closed || state == State::applying || ! stopPreview()) return;
        const auto request = next (Action::cancel, -1);
        state = State::closed;
        batch = {};
        auto callback = onRequest;
        update();
        if (callback) callback (request);
    }

    void stopListening()
    {
        if (active >= 0 && stopPreview()) update();
    }

    void setLocalExample (bool local)
    {
        localExample = local;
        again.setTooltip (local ? "按当前 OSC 1 波表重新渲染三档，不自动播放"
                                : "按当前音色重新渲染同一对候选，不调用模型，不自动播放");
        repaint();
    }

    void refreshPermission()
    {
        const bool enabled = permitted();
        if (! enabled && ! stopPreview()) return;
        if (! enabled) heard.fill (false);
        if (enabled != canListen) update();
    }

    void refreshSkinColours() override { repaint(); }
    void visibilityChanged() override
    {
        if (! isShowing() && active >= 0 && stopPreview()) update();
    }

    void resized() override
    {
        const int right = getWidth() - 10;
        cancel.setBounds (right - 54, 6, 54, 28);
        again.setBounds (right - 144, 6, 84, 28);
        for (int i = 0; i < 4; ++i)
        {
            auto r = lane (i).reduced (0, 8);
            plays[i].setBounds (r.removeFromLeft (32));
            if (i > 0) applies[i - 1].setBounds (r.removeFromRight (widthOfApply()));
        }
    }

    void paint (juce::Graphics& g) override
    {
        if (state == State::closed) return;
        const auto area = getLocalBounds().toFloat();
        g.setColour (kCardBg);
        g.fillRoundedRectangle (area, 5);
        g.setColour (kBorder.withMultipliedAlpha (0.7f));
        g.drawRoundedRectangle (area.reduced (0.5f), 5, 1);
        auto header = juce::Rectangle<int> (12, 0, getWidth() - (again.isVisible() ? 171 : 81), 40);
        const auto osc = "OSC " + juce::String (slot + 1);
        if (preferredHeight() == smallHeight)
        {
            const bool warning = state != State::generating && state != State::applied;
            text (g, compactText (osc), header, warning ? juce::Colour (kWarning)
                                                        : juce::Colour (kHeadingText), true);
            return;
        }
        if (localExample)
        {
            const auto guide = juce::String ("SETTINGS > AI MAY PLAY THE KEYBOARD");
            if (! canListen && header.getWidth() < 290)
            {
                text (g, "开启试听   SETTINGS", header.removeFromTop (19), kWarning, true, 11);
                text (g, "AI MAY PLAY THE KEYBOARD", header, kWarning, false, 11);
            }
            else if (! canListen)
            {
                if (header.getWidth() >= 510)
                    text (g, "OSC 1   波表相位弯曲", header.removeFromLeft (146), kHeadingText, true);
                text (g, "开启试听请到   " + guide, header, kWarning, true, 12);
            }
            else
            {
                text (g, "OSC 1   波表相位弯曲", header.removeFromLeft (146), kHeadingText, true);
                const auto help = header.getWidth() >= 265 ? "点左侧播放键试听，听过的档位才能应用"
                                : header.getWidth() >= 170 ? "点左侧播放键，试听后可应用"
                                : "先试听，再应用";
                text (g, hint.isNotEmpty() ? hint : juce::String (help), header,
                      hint.isEmpty() ? juce::Colour (kBodyText) : juce::Colour (kWarning), false, 12);
            }
            for (int i = 0; i < 4; ++i) drawRow (g, i);
            return;
        }
        const auto spec = "MIDI " + juce::String (note.midi) + "   ·   力度 "
                          + juce::String (note.velocity) + "   ·   "
                          + juce::String (note.seconds, 2) + " s";
        const auto message = state == State::applying ? juce::String ("正在应用…")
                           : ! canListen ? juce::String ("试听已关闭") : hint;
        const auto title = osc + (localExample ? "  本地示例" : "  波表对比");
        if (header.getWidth() < 315 || (message.isNotEmpty() && header.getWidth() < 460))
        {
            auto top = header.removeFromTop (21);
            text (g, title, top.removeFromLeft (100), kHeadingText, true);
            text (g, message, top, kWarning, false, 12.0f);
            text (g, spec, header, kBodyText, false, 12.0f);
        }
        else
        {
            text (g, title, header.removeFromLeft (109), kHeadingText, true);
            text (g, spec, header.removeFromLeft (205), kBodyText);
            if (message.isNotEmpty()) text (g, message, header, kWarning);
            else if (active >= 0) text (g, batch.rows[active].listenFor, header, accent());
        }
        for (int i = 0; i < 3; ++i) drawRow (g, i);
    }

private:
    enum class State { closed, generating, ready, applying, applied, failed,
                       applyFailed, stale, preset, conflict };
    using Rect = juce::Rectangle<int>;

    static juce::Colour accent() { return kAccentVoice.base; }
    static bool permitted() { return UiSettings::get().aiAudition(); }
    static void text (juce::Graphics& g, const juce::String& s, Rect box,
                      juce::Colour ink, bool bold = false, float size = 13.0f)
    {
        if (box.isEmpty()) return;
        g.setColour (ink);
        g.setFont (bold ? valueFont (size) : labelFont (size));
        g.drawText (s, box, juce::Justification::centredLeft, true);
    }

    struct Button final : juce::Button
    {
        Button() : juce::Button ("") { setWantsKeyboardFocus (true); }
        bool transport = false, stopping = false, commit = false;
        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            auto area = getLocalBounds().toFloat().reduced (1);
            const bool hot = isEnabled() && (over || down);
            const bool filled = transport ? stopping : hot;
            const auto colour = accent();
            const auto fg = filled ? juce::Colour (kCardBg)
                          : commit || transport ? colour : juce::Colour (kHeadingText);
            const auto bg = filled ? colour : commit || transport
                             ? colour.withAlpha (hot ? 0.23f : 0.11f) : juce::Colour (kFieldBg);
            const float opacity = isEnabled() ? 1.0f : 0.42f;
            g.setColour (bg.withMultipliedAlpha (opacity));
            g.fillRoundedRectangle (area, transport ? 14.0f : 4.0f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (kHeadingText);
                g.drawRoundedRectangle (area, transport ? 14.0f : 4.0f, 1.5f);
            }
            g.setColour (fg.withMultipliedAlpha (opacity));
            auto c = area.getCentre().translated (0, down ? 1.0f : 0.0f);
            if (transport)
            {
                if (stopping)
                    g.fillRoundedRectangle (c.x - 4.5f, c.y - 4.5f, 9, 9, 1.1f);
                else
                {
                    juce::Path icon;
                    icon.addTriangle (c.x - 3, c.y - 6, c.x - 3, c.y + 6, c.x + 6, c.y);
                    g.fillPath (icon);
                }
            }
            else
            {
                g.setFont (valueFont (12.5f));
                g.drawText (getButtonText(), getLocalBounds().translated (0, down ? 1 : 0),
                            juce::Justification::centred, false);
            }
        }
    };

    static juce::String tag (int row) { return row == 0 ? "当前" : row == 1 ? "A" : "B"; }
    Rect lane (int index) const { return { 10, 40 + index * 46, getWidth() - 20, 46 }; }
    int widthOfApply() const { return getWidth() < 480 ? 62 : 78; }

    void drawRow (juce::Graphics& g, int i)
    {
        const auto& row = batch.rows[i];
        const bool listening = i == active;
        auto r = lane (i);
        g.setColour (kBorder.withMultipliedAlpha (0.58f));
        g.fillRect (r.removeFromTop (1));
        if (listening || (localExample && focusRow == i))
        {
            g.setColour (accent().withAlpha (listening ? 0.105f : 0.065f));
            g.fillRoundedRectangle (r.toFloat().expanded (5, 0), 4);
        }
        r.removeFromLeft (42);
        r.removeFromRight (widthOfApply() + 14);
        if (localExample)
        {
            text (g, i ? row.name : juce::String ("原音"), r.removeFromLeft (48),
                  i == focusRow ? accent() : juce::Colour (kHeadingText), true, 14);
            if (r.getWidth() < 192)
                text (g, row.change, r, kBodyText, false, 12);
            else
            {
                text (g, row.change, r.removeFromLeft (108), kBodyText, false, 12);
                auto plot = r.withSizeKeepingCentre (juce::jmin (320, r.getWidth() - 12), 30).toFloat();
                juce::Path path;
                for (size_t n = 0; n < row.wave.size(); ++n)
                {
                    const float x = plot.getX() + plot.getWidth() * (float) n / (row.wave.size() - 1);
                    const float y = plot.getCentreY() - juce::jlimit (-1.f, 1.f, row.wave[n]) * 13.f;
                    if (n == 0) path.startNewSubPath (x, y);
                    else path.lineTo (x, y);
                }
                g.setColour (focusRow == i ? accent() : juce::Colour (kBodyText).withAlpha (0.72f));
                g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::beveled));
            }
            if (listening)
            {
                g.setColour (accent());
                g.fillRect (10.f, (float) lane (i).getBottom() - 2, (float) lane (i).getWidth() * fraction, 2.f);
            }
            return;
        }
        text (g, tag (i), r.removeFromLeft (42), i == 0 ? juce::Colour (kBodyText) : accent(), true);
        const auto preview = r.getWidth() < 270 ? Rect()
                             : r.removeFromRight (juce::jmin (240, r.getWidth() / 3));
        r.removeFromRight (8);
        const bool twoLines = row.change.isNotEmpty() && r.getWidth() < 355;
        auto title = twoLines ? r.removeFromTop (24) : r.removeFromLeft (juce::jmin (166, r.getWidth() / 2));
        if (row.change.isEmpty()) title = title.getUnion (r);
        text (g, row.name, title, kHeadingText, true, 14);
        text (g, row.change, r, kBodyText, false, 12.5f);

        if (preview.isEmpty()) return;
        const auto plot = preview.toFloat().reduced (0, 7);
        const float centre = plot.getCentreY();
        const auto neutral = juce::Colour (kBodyText).withAlpha (0.58f);
        for (size_t n = 0; n < row.peaks.size(); ++n)
        {
            const float peak = row.peaks[n];
            if (! std::isfinite (peak) || peak <= 0) continue;
            auto cell = plot.getWidth() / (float) row.peaks.size();
            const float x = plot.getX() + cell * (float) n;
            const float amp = juce::jlimit (0.5f, plot.getHeight() / 2, peak * plot.getHeight() / 2);
            g.setColour (listening && (float) n / row.peaks.size() < fraction ? accent() : neutral);
            g.fillRect (x, centre - amp, juce::jmax (1.0f, cell * 0.82f), amp * 2);
        }
        if (listening)
        {
            g.setColour (accent());
            g.fillRect (plot.getX() + fraction * plot.getWidth(), plot.getY(), 1.4f, plot.getHeight());
        }
    }

    juce::String compactText (const juce::String& osc) const
    {
        switch (state)
        {
            case State::generating:  return osc + (localExample ? "  正在渲染三档波表…" : "  正在渲染两组候选…");
            case State::applied:     if (localExample) return osc + "  已应用 · " + batch.rows[committing].name;
                                     return osc + "  已应用 " + tag (committing) + "  ·  "
                                             + batch.rows[committing].name;
            case State::preset:      return "预设已切换，旧候选已失效";
            case State::conflict:    return osc + "  波表有后续编辑，撤销已跳过";
            case State::stale:       return osc + "  音色已改变，候选已过期";
            case State::failed:      return hint.isNotEmpty() ? hint : juce::String ("候选渲染失败，请重新渲染");
            case State::applyFailed: return "未能确认应用结果，请重新渲染";
            default:                 return {};
        }
    }

    void add (Button& button, const juce::String& id, std::function<void()> click)
    {
        addChildComponent (button);
        button.setComponentID (id);
        button.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        button.onClick = std::move (click);
    }

    bool update()
    {
        const int height = preferredHeight();
        const bool changed = lastHeight != height;
        lastHeight = height;
        const bool ready = state == State::ready;
        const bool full = height >= fullHeight;
        canListen = full && permitted();
        if (ready && ! isTimerRunning()) startTimer (100);
        if (! ready) stopTimer();
        for (int i = 0; i < 4; ++i)
        {
            auto& b = plays[i];
            if (i == 3 && ! localExample)
            {
                b.setVisible (false);
                applies[2].setVisible (false);
                continue;
            }
            const auto& row = batch.rows[i];
            b.transport = true;
            b.stopping = i == active;
            b.setVisible (full);
            b.setEnabled (ready && canListen);
            const auto label = localExample ? (i ? row.name : juce::String ("原音")) : tag (i) + " " + row.name;
            b.setButtonText ((b.stopping ? "停止 " : "试听 ") + label);
            b.setTitle (b.getButtonText());
            b.setTooltip (! canListen ? juce::String ("请在 SETTINGS 开启 AI MAY PLAY THE KEYBOARD")
                                      : localExample ? b.getButtonText() + " · MIDI 60 · 2 s · 图示波表首帧"
                                      : b.getButtonText() + "\n" + row.change + "\n" + row.listenFor);
            if (i == 0) continue;
            auto& a = applies[i - 1];
            a.commit = true;
            a.setButtonText (state == State::applying && committing == i ? "应用中…" : "应用 " + tag (i));
            if (localExample) a.setButtonText ("应用");
            a.setTitle (localExample ? "应用 " + label : a.getButtonText());
            a.setVisible (full);
            a.setEnabled (ready && (! localExample || (canListen && heard[(size_t) i])));
            a.setTooltip (localExample ? (a.isEnabled() ? juce::String ("追加 Wave Warp 并移除直流偏移，保留原有帧和调制")
                                                       : juce::String ("先试听这一档"))
                                       : "只替换 OSC " + juce::String (slot + 1) + " 波表 · " + row.name);
        }
        again.setVisible (height > 0 && state != State::generating);
        again.setEnabled (state != State::applying);
        again.setButtonText ("重新渲染");
        cancel.setVisible (height > 0);
        cancel.setEnabled (state != State::applying);
        cancel.setButtonText (full || state == State::generating ? "取消" : "关闭");
        cancel.setTooltip ("关闭比较并停止试听，保留当前音色");
        repaint();
        auto notify = onHeightChanged;
        juce::Component::SafePointer<WaveCompare> safe (this);
        if (changed && notify) notify();
        return safe != nullptr;
    }

    void timerCallback() override { refreshPermission(); }

    Request next (Action action, int index)
    {
        return { action, ++serial, batch.auditionId, slot, index, note };
    }
    bool matches (const Request& request, Action action) const
    {
        return request.serial == serial && request.action == action && request.slot == slot
               && request.auditionId == batch.auditionId;
    }
    bool playing (const Request& request) const
    {
        return state == State::ready && active >= 0 && request.index == active
               && matches (request, Action::play);
    }
    void send (Request request)
    {
        auto callback = onRequest;
        if (callback) callback (std::move (request));
    }
    bool stopPreview()
    {
        if (active < 0) return true;
        const Request stop { Action::stop, serial, batch.auditionId, slot, active, note };
        active = -1;
        fraction = 0;
        const auto token = ++serial;
        juce::Component::SafePointer<WaveCompare> safe (this);
        send (stop);
        return safe != nullptr && serial == token;
    }
    void listen (int i)
    {
        if (state != State::ready || ! onRequest) return;
        if (! permitted()) { refreshPermission(); return; }
        const bool stopping = active == i;
        if (! stopPreview()) return;
        hint.clear();
        if (stopping) { update(); return; }
        active = i;
        focusRow = i;
        const auto request = next (Action::play, i);
        if (update() && serial == request.serial) send (request);
    }
    void apply (int i)
    {
        if (state != State::ready || i < 1 || i > (localExample ? 3 : 2) || ! onRequest) return;
        if (localExample && (! permitted() || ! heard[(size_t) i])) return;
        if (! stopPreview()) return;
        committing = i;
        const auto request = next (Action::apply, i);
        state = State::applying;
        if (update() && serial == request.serial) send (request);
    }

    std::array<Button, 4> plays;
    std::array<Button, 3> applies;
    Button again, cancel;
    Note note;
    Batch batch;
    State state = State::closed;
    int slot = 0, active = -1, committing = -1, lastHeight = 0;
    std::uint64_t serial = 0;
    float fraction = 0;
    std::array<bool, 4> heard {};
    int focusRow = 2;
    bool canListen = false, localExample = false;
    juce::String hint;
};
} // namespace osui
