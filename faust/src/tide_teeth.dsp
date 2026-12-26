declare name "tide_teeth";
import("stdfaust.lib");
// One continuous oscillator. Host writes tempo in BPM.
bpm = hslider("tempo",120,20,400,0.1);
beat = hslider("beat",2,0,4,1);
curve = hslider("curve",0,0,2,1);
space = hslider("spacing[unit:Hz]",196,65,880,1) : si.smoo;
amount = hslider("sweep",0.58,0,1,0.01) : si.smoo;
ringing = hslider("return",0.42,0,1,0.01) : si.smoo;
blend = hslider("mix",0.78,0,1,0.01) : si.smoo;
ph = os.phasor(1, (bpm/60)*(4.0/pow(2.0,int(beat+0.5))));
wave(p) = select2(curve<0.5,select2(curve<1.5,min(1,max(-1,3*cos(2*ma.PI*p))),2*p-1),cos(2*ma.PI*p)) : si.smooth(ba.tau2pole(0.012));
motion(s) = wave(ma.frac(ph+s*0.043))*amount;
// First-order allpass, y = a*x + x[-1] - a*y[-1].
cell(a,x) = (x*a+x') : (+ ~ *(0-a));
stage(m,i) = cell((k-1)/(k+1)) with { k = (ma.PI/ma.SR)*(250+410*i)*pow(2,1.65*m); };
soft(x) = x/sqrt(1+1.6*x*x);
tooth(m) = (+ : de.fdelay(8192,d) : seq(i,4,stage(m,i))) ~ (soft : *(0.81*ringing))
with {d = min(8190,max(2,ma.SR*(1+0.36*m)/max(65,space)));};
channel(s,x) = x + blend*(soft(0.72*hi + (0.69-0.19*ringing)*line)-hi)
with {
 hi = x : fi.highpass(1,105);
 line = hi : tooth(motion(s));
};
process(l,r) = attach(channel(0,l), (0.5+0.5*motion(0)) : hbargraph("sweep_pos",0,1)),channel(1,r);
