// A mono processor. ErraSynth runs one copy per channel.
// All three parameters are visible to the module card and modulation matrix.
declare name "soft_drive";
import("stdfaust.lib");
drive = hslider("drive", 2.5, 1, 12, 0.1) : si.smoo;
tone  = hslider("tone", 0.7, 0, 1, 0.01) : si.smoo;
mix   = hslider("mix", 0.65, 0, 1, 0.01) : si.smoo;
saturate(x) = x / (1.0 + abs(x));
process(x) = (1.0-mix)*x + mix*(tone*y+(1.0-tone)*(y+y')*0.5)
with { y = saturate(x*drive); };
