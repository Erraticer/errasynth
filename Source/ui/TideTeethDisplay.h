#pragma once
#include "TideVisualData.h"
#include <cmath>

namespace errasynth::moduleviz
{
inline void paintTideTeeth (juce::Graphics& g, juce::Rectangle<float> bounds,
                            const CombFrame& frame, bool dark, juce::Colour /*accent*/)
{
    using namespace juce;
    if (bounds.getWidth() < 180 || bounds.getHeight() < 90) return;
    Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (bounds.getSmallestIntegerContainer());
    g.setOrigin (roundToInt (bounds.getX()), roundToInt (bounds.getY()));
    const float w = bounds.getWidth(), h = bounds.getHeight();
    const bool small = w < 450 || h < 155;
    const float fs = small ? 10.5f : 12.f;
    const float l = small ? 27.f : 34.f, r = w - (small ? 14.f : 20.f);
    const float t = small ? 29.f : 36.f, b = h - (small ? 18.f : 22.f);
    const auto mint = Colour (0xff67e6c9), gold = Colour (0xffffbc60);
    const auto ink = Colour (dark ? 0xffadbec9 : 0xffbdccd7);
    const auto bg = Colour (dark ? 0xff10151a : 0xff202b36);
    const auto live = frame.hasSignal;
    const auto xf = [=] (float hz) { return l + (r-l)*std::log (hz/35.f)/std::log (18000.f/35.f); };
    const auto yf = [=] (float db) { return t+(b-t)*jlimit (0.f,1.f, std::isfinite(db) ? -db/96.f : 1.f); };
    const auto text = [&] (String s, float x, float y, float width, Colour col, int align)
    {
        g.setColour (col);
        g.drawText (s, Rectangle<float> (x,y-8,width,16), Justification (align), false);
    };
    constexpr int left = Justification::centredLeft, right = Justification::centredRight, mid = Justification::centred;
    g.setColour (bg);
    g.fillRoundedRectangle (0,0,w,h,6.f);
    g.setFont (Font (FontOptions (fs)));
    for (int db=0; db>=-96; db-=12)
    {
        float y = yf ((float)db);
        const bool major = db%24==0;
        g.setColour (ink.withAlpha (major ? .16f : .064f));
        g.fillRect (l,y,r-l,1.f);
        if (major) text (String(db),0,y,l-5,ink,right);
    }
    for (int base : {10,100,1000,10000})
        for (int j=1; j<=9; ++j)
        {
            int hz = base*j;
            if (hz < 35 || hz>18000) continue;
            const bool major = j==1 || j==5 || j==2;
            const float x = xf ((float)hz);
            g.setColour (ink.withAlpha (major ? .145f : .047f));
            g.fillRect (x,t,1.f,b-t);
        }
    for (int hz : {35, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 18000})
    {
        if (hz==50 && w<570) continue;
        if (small && (hz==50 || hz==200 || hz==2000 || hz==10000)) continue;
        String s = hz>=1000 ? String(hz/1000)+"k" : String(hz);
        if (hz==35) s += " Hz";
        text (s,xf((float)hz)-17,(b+h)*.5f,34,ink,mid);
    }
    if (live)
    {
        Graphics::ScopedSaveState inside(g);
        g.reduceClipRegion (Rectangle<float>(l,t,r-l,b-t).getSmallestIntegerContainer());
        Path input, output;
        // Straight segments preserve the measured extrema, including narrow peaks.
        for (int i=0; i<CombFrame::count; ++i)
        {
            const float x = l + (r-l)*float(i)/float(CombFrame::count-1);
            const float in = yf(frame.inputDb[(size_t)i]), out = yf(frame.outputDb[(size_t)i]);
            if (!i) { input.startNewSubPath(x,in); output.startNewSubPath(x,out); }
            else { input.lineTo(x,in); output.lineTo(x,out); }
        }
        Path area (output);
        area.lineTo(r,b); area.lineTo(l,b); area.closeSubPath();
        ColourGradient fill (mint.withAlpha(.84f),0,t,Colour(0xff356ee3).withAlpha(.09f),0,b,false);
        fill.addColour (.55,Colour(0xff1dc9c5).withAlpha(.46f));
        g.setGradientFill(fill); g.fillPath(area);
        g.setColour(mint.withAlpha(.13f));
        g.strokePath(output,PathStrokeType(3.5f,PathStrokeType::curved));
        g.setColour(gold);
        g.strokePath(input,PathStrokeType(1.15f,PathStrokeType::curved));
        g.setColour(mint);
        g.strokePath(output,PathStrokeType(small?1.2f:1.55f,PathStrokeType::curved));
    }
    // Only the top ruler estimates the left delay lattice. The allpasses,
    // feedback and right-channel offset move actual extrema away from these marks.
    const float pos = std::isfinite(frame.sweepPos) ? jlimit(0.f,1.f,frame.sweepPos) : .5f;
    const float spacing = std::isfinite(frame.spacingHz) ? jlimit(65.f,880.f,frame.spacingHz) : 196.f;
    const float step = spacing / (1.f+.36f*(2.f*pos-1.f));
    const float y = small ? 11.f : 14.f;
    g.setFont (Font (FontOptions (fs, Font::bold)));
    text ("dBFS",2,y,l+2,ink,mid);
    auto key = [&] (float x, Colour c, const char* s)
    {
        g.setColour(c); g.fillRoundedRectangle(x,y-1,small?9.f:15.f,2.3f,1.f);
        text(s,x+(small?12.f:20.f),y,32,c,left);
    };
    key(l+7,gold,"IN"); key(l+(small?39.f:57.f),mint,"OUT");
    // Reserve fixed columns so changes of state or digit count do not shift GAP.
    const float endX = w - (small ? 6.f : 9.f);
    const float split = endX - (w < 350 ? 87.f : 128.f);
    const bool validGap = std::isfinite(frame.spacingHz) && frame.spacingHz > 0.f;
    if (w >= 272.f)
        text (validGap ? String("GAP ")+String(roundToInt(spacing))+" Hz" : String("GAP --"),
              split-76.f,y,76.f,ink,right);
    if (!live)
        text ("NO SIGNAL",l,(b+t)*.5f,r-l,ink.withAlpha(.80f),mid);
    if (!live || !validGap || !std::isfinite(frame.sweepPos))
    {
        text ("NOW --",endX-81.f,y,81.f,ink,right);
        return;
    }
    text ("NOW ~"+String(roundToInt(step))+" Hz",endX-83.f,y,83.f,mint,right);
    g.setColour(mint);
    g.fillRect(xf(step)-.8f,t-7.5f,1.6f,7.5f);
    for (int k=2; k*step<=18000.f; ++k)
    {
        const float x=xf(k*step);
        const float alpha=jlimit(.0f,.85f,(xf((k+1)*step)-x)/10.f);
        g.setColour(ink.withAlpha(alpha));
        g.fillRect(x-.5f,t-4.f,1.f,4.f);
    }
}
}
