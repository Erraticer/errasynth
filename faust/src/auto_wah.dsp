// ============================================================================
// auto_wah.dsp -- 内部自带调制的模块
//
// 为什么这个模块值得当作范例：
//   vital 的调制矩阵**不认**用户模块的参数（模块参数表是编译期静态的），
//   所以在这个限制解除之前，用户没法把 LFO 拖到模块参数上。
//   —— 但这**不妨碍模块自己在内部做调制**。
//   这个模块自带一个 LFO 扫滤波器，不需要宿主提供任何调制源。
//
// 试听要点：rate=0.05 是慢速呼吸，rate=8 是典型的哇音踏板扫频。
//
// 编译：cd faust && node build.mjs src/auto_wah.dsp
// ============================================================================

import("stdfaust.lib");

rate   = hslider("rate",   0.8, 0.05, 8.0, 0.01);   // LFO 速率 Hz
depth  = hslider("depth",  0.7,  0.0, 1.0, 0.01);   // 扫频深度
q      = hslider("q",      4.0,  0.5, 12.0, 0.1);   // 共振量
level  = hslider("level",  0.8,  0.0, 1.0, 0.01);   // 输出电平
bypass = checkbox("bypass");

// 内部 LFO：0..1 三角波
lfo = os.lf_trianglepos(rate);

// 中心频率随 LFO 扫动：200 Hz -> 3.2 kHz
fc  = 200.0 + depth * lfo * 3000.0;

// 共振低通做哇音（Q 越高越"哇"）
wah(f, resonance, x) = fi.resonlp(f, resonance, 1.0, x);

// 轻微软削波，避免共振峰值过冲
out(y) = ma.tanh(y * 1.2) * level;

process(x) = (x * (1.0 - bypass)) : wah(fc, q) : out
           + x * bypass;
