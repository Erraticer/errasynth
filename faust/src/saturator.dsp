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

process(x) = sig(x) : outMeter
with {
    sig(x) = (x * (1.0 - bypass)) : sat(drive) : tone_lp(cutoff) : *(level)
           + x * bypass;

    // 表头。★ Faust 的 bargraph 是**透传**的（1 进 1 出，输出=输入），所以它
    // 摆在输出路径上不改一个采样值，只是"顺路"把流经它的信号显示出来。
    //
    // ★★ 这就决定了它能显示什么：**只能是流经它的音频本身**。想显示一个
    //    "旁听"的包络/频谱是做不到的——Faust 会把没有连到输出的支路当死代码
    //    删掉（实测：`(x,x):(_, tap:!)` 编译后 metadata 里连 vbargraph 都没有）。
    //    所以表头读的是瞬时值：正半周冲上去，负半周被 min=0 钳住。宿主侧的
    //    表头是"快起慢落"的弹道，于是它的观感就是一张峰值表。
    //
    // 表头不占调制槽：宿主把 bargraph 解析进另一张表（meters_），引擎的 8 个
    // user_mod_*_param_* 只对应 hslider/checkbox，所以这张表是白拿的。
    outMeter = vbargraph("out", 0.0, 1.0);
};
