// ============================================================================
// saturator.dsp -- 最小的模块模板，从这里开始改
//
// 4 个控件、软失真、一阶音调、干湿。
//
// 两条硬要求（宿主的行为，不是风格问题）：
//   1. 所有可调参数必须用 hslider / vslider / nentry / checkbox / button 声明。
//      宿主从 JSON 元数据里发现它们，再映射到 DSP 内存里的槽位 ——
//      用 let 或常量写的参数宿主看不见。
//   2. bypass **必须真的直通**：写成 x*(1-bypass) 而丢掉 "+ x*bypass" 那一支，
//      bypass 打开时就是静音而不是直通。
//
// 编译：cd faust && node build.mjs src/saturator.dsp
// ============================================================================

import("stdfaust.lib");

drive  = hslider("drive",  2.0, 1.0, 20.0, 0.1);    // 失真量
tone   = hslider("tone",   0.5, 0.0,  1.0, 0.01);   // 音调（低通截止）
level  = hslider("level",  0.7, 0.0,  1.0, 0.01);   // 输出电平
bypass = checkbox("bypass");                        // 直通开关

sat(x, g) = ma.tanh(x * g);
tone_lp(f, x) = fi.lowpass(1, f, x);

cutoff = 200.0 + tone * tone * 8000.0;              // 二次映射，低频段更细腻

process(x) = (x * (1.0 - bypass)) : sat(drive) : tone_lp(cutoff) : *(level)
           + x * bypass;
