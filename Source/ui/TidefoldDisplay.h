#pragma once
#include "TideVisualData.h"
#include <cmath>

namespace errasynth::moduleviz
{
inline void paintTidefold(juce::Graphics& g, juce::Rectangle<float> bounds,
                          const DynamicsFrame& f, bool dark, juce::Colour accent)
{
    using namespace juce;
    using Box = Rectangle<float>;
    Graphics::ScopedSaveState state(g);
    if (bounds.isEmpty()) return;
    g.reduceClipRegion(bounds.toNearestInt());
    g.addTransform(AffineTransform::translation(bounds.getX(),bounds.getY()));
    const float w=bounds.getWidth(), h=bounds.getHeight();
    const bool small=w<430, wide=w>=590, off=f.bypass || f.mix<=0.00001f;
    const float pad=small?5.f:9.f, title=21.f, row=(h-title-4)/3.f;
    const float label=small?21.f:32.f, input=small?40.f:wide?87.f:57.f;
    const float num=small?36.f:wide?61.f:46.f;
    const float start=pad+label+input, left=start+num, right=w-pad-num;
    const float unit=(right-left)/42.f, mid=left+18.f*unit;
    const Colour base(dark?0xff10151a:0xff202b36), ink(0xfff1f5fa), quiet(0xffa7bac9);
    const Colour amber(0xffffbc60), mint(0xff67e6c9);
    auto text=[&](String s,float x,float y,float width,float height,float size,Colour c,int j=Justification::centred){
        g.setColour(c); g.setFont(Font(FontOptions(size,Font::bold)));
        g.drawText(s,Box(x,y,width,height),Justification(j),false);
    };
    auto rect=[&](float x,float y,float width,float height,Colour c){
        g.setColour(c);g.fillRect(Box(x,y,width,height));
    };
    auto clean=[](float v,float fallback){return std::isfinite(v)?v:fallback;};
    const bool idle=f.hasBands && clean(f.bandInDb[0],-96)<=-95.9f &&
        clean(f.bandInDb[1],-96)<=-95.9f && clean(f.bandInDb[2],-96)<=-95.9f;
    const String status=f.bypass?"BYPASS":off?"DRY":idle?"IDLE":"";
    g.setColour(base);g.fillRoundedRectangle(Box(0,0,w,h),6);
    const float cap=small?11.f:12.f;
    text(f.hasBands?(small?"IN dBFS":"INPUT dBFS"):"BAND",pad,0,label+input,title,cap,quiet);
    const float cueSize=small?10.f:cap;
    const float cueWidth=small?64.f:80.f;
    text("WET UP +",start,0,cueWidth,title,cueSize,off?quiet:amber,Justification::centredLeft);
    text(String::charToString(0x2212)+" WET DOWN",w-pad-cueWidth,0,cueWidth,title,cueSize,
         off?quiet:mint,Justification::centredRight);
    text("0 dB",mid-17,0,34,title,cap,ink);
    // Keep the zero reference visible, even while the status replaces scale labels.
    if(status.isNotEmpty()){
        const float cx=std::round((mid+17+w-pad-cueWidth)*.5f);
        const float bw=small?42.f:52.f;
        g.setColour(off?amber:quiet.withAlpha(.16f));
        g.fillRoundedRectangle(Box(cx-bw*.5f,3,bw,15),3);
        text(status,cx-bw*.5f,0,bw,title,cueSize,off?base:ink);
    }
    if(wide) for(int db : {12,6,-6,-12,-18}){
        if(db<0 && status.isNotEmpty()) continue;
        text((db>0 ? String("+") : String()) + String(db),mid-db*unit-14,0,28,title,11.f,quiet);
    }
    for(int i=0;i<3;++i){
        const float y=std::round(title+i*row), rh=std::round(title+(i+1)*row)-y-3;
        const float db=clean(f.bandInDb[i],-96);
        const float up=jlimit(0.f,18.f,clean(f.upDb[i],0)), dn=jlimit(0.f,24.f,clean(f.downDb[i],0));
        const float opacity=off?.35f:1.f;
        g.setColour(Colours::white.withAlpha(.047f));g.fillRoundedRectangle(Box(pad,y,w-2*pad,rh),3);
        text(String(i==0?"H":i==1?"M":"L"),pad,y,label,rh,small?15.f:17.f,ink);
        if(f.hasBands){
            text(db<=-95.9f?"--":String(db,1),pad+label,y-1,input-4,rh,small?12.f:14.f,db<=-95.9f?quiet:ink);
            const float iw=input-10, px=pad+label+2;
            rect(px,y+rh-5,iw,2,base);
            rect(px,y+rh-5,iw*jlimit(0.f,1.f,(db+72)/72),2,db>0?amber:accent.interpolatedWith(ink,.52f));
        }
        for(int side=0;side<2;++side){
            const bool lift=side==0;
            const Colour hue=lift?amber:mint;
            const float value=lift?up:dn, maxDb=lift?18.f:24.f;
            const float span=unit*maxDb, length=unit*value, l=lift?left:mid;
            rect(l,y,span,rh,hue.withAlpha(.16f*opacity));
            if(length>.001f){
                const float edge=mid+(lift?-length:length);
                g.setGradientFill(ColourGradient(hue.withAlpha(.50f*opacity),mid,y,
                                                  hue.withAlpha(.96f*opacity),edge,y,false));
                g.fillRect(Box(lift?edge:mid,y,length,rh));
                rect(lift?edge:edge-jmin(length,1.5f),y,jmin(length,1.5f),rh,hue.brighter(.65f).withAlpha(opacity));
            }
            for(int tick=1;tick<int(maxDb);++tick){
                const float x=std::round(mid+(lift?-1:1)*span*tick/maxDb);
                if(tick%6==0)rect(x,y,1,rh,base.withAlpha(.48f));
                if(tick%3==0 || span>160)rect(x,y+rh-(tick%3?3:6),1,tick%3?3:6,ink.withAlpha(.42f*opacity));
            }
            const String readout=off?"--":(value<.05f?String("0.0"):String(lift?"+":"-")+String(value,1));
            text(readout,lift?start:right,y,num,rh,small?12.f:wide?16.f:14.f,
                 off||value<.05f?quiet:hue);
        }
        rect(std::round(mid)-1,y,2,rh,ink.withAlpha(off?.25f:.84f));
    }
}
}
