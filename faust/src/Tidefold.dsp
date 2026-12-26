declare name "Tidefold";
import("stdfaust.lib");
// Start at the actual control setting, then dezipper automation.
glide(x) = x : si.smooth((ba.time>0)*exp(-180.0/ma.SR));
// Reuse an exact function value only while its argument is unchanged.
cached(fn,x) = step ~ _
with { step(last)=select2((ba.time>0)&(x==x'),fn(x),last); };
depth = glide(hslider("Depth",32,0,100,1)*0.01);
speed = glide(hslider("Time",100,25,300,1)*0.01);
up = glide(hslider("Up",65,0,100,1)*0.01);
down = glide(hslider("Down",80,0,100,1)*0.01);
ig = cached(ba.db2linear,glide(hslider("Input[unit:dB]",0,-18,12,0.1)));
og = cached(ba.db2linear,glide(hslider("Output[unit:dB]",0,-18,6,0.1)));
wet = glide(hslider("mix",1,0,1,0.01)*(1-hslider("bypass",0,0,1,1)));
clip01(x)=min(1,max(0,x));
square(x)=select2(x==0,select2(x==6,x^2,36.0),0.0);
knee(x)=max(0,x-3)+square(min(6,max(0,x+3)))/12;
pk(a,b)=max(abs(a),abs(b));
motion(a,b,ref,ms) = min(max(0,2*(ref-db)), target : si.smooth(cached(exp,-1000/(ma.SR*speed*ms))))
with {
    fall=cached(exp,-1000/(ma.SR*speed*ms*38));
    env=pk(a,b) : max ~ *(fall);
    db=20*log10(max(0.0000001,env));
    gate=clip01((db+76)/18);
    lift=gate*min(18,0.78*knee(ref-7-db));
    cut=min(24,0.86*knee(db-ref));
    target=depth*(up*lift-down*cut);
};
process(l,r)=attach(l+wet*(yl*safe-l),meters),r+wet*(yr*safe-r)
with {
    a=l*ig; b=r*ig;
    lo(x)=x:fi.lowpass(1,180);
    top(x)=x:fi.lowpass(1,3200);
    al=lo(a); bl=lo(b);
    am=top(a)-al; bm=top(b)-bl;
    ah=a-top(a); bh=b-top(b);
    dl=motion(al,bl,-16,5);
    dm=motion(am,bm,-19,2.5);
    dh=motion(ah,bh,-23,1.2);
    meters=(max(0,dl):hbargraph("Low Up",0,18))+(max(0,-dl):hbargraph("Low Dn",0,24))
          +(max(0,dm):hbargraph("Mid Up",0,18))+(max(0,-dm):hbargraph("Mid Dn",0,24))
          +(max(0,dh):hbargraph("High Up",0,18))+(max(0,-dh):hbargraph("High Dn",0,24));
    combine(x,p,q,s)=og*(x+p*(ba.db2linear(dl)-1)+q*(ba.db2linear(dm)-1)+s*(ba.db2linear(dh)-1));
    yl=combine(a,al,am,ah); yr=combine(b,bl,bm,bh);
    excess=max(0,pk(yl,yr)-0.86);
    safe=(0.86+excess/(1+8*excess))/(0.86+excess);
};
