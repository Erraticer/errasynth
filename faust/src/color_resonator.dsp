// ============================================================================
// color_resonator.dsp —— Harmonic Color Resonator（对标 Cymatics GAMMA）
//
// 一句话：把输入音频送进一组"按音阶调谐"的高 Q 谐振器，各谐振器的响应之和
//         就是那层 color bass 的"彩色和声"。
//
// **不是 FFT / spectral** —— 纯 IIR 谐振器组（bank of resonators），因此
// **不需要 sidechain**，正好适配 ErraSynth 效果器 in=out、无侧链的通道约束。
// （GAMMA 本体也是 tuned resonator bank，不是 FFT。）
//
// 结构：
//   x ──┬──> par(36 × resonbp) ──sum──(level·mix)──┐
//       └────────────────(1−mix)───────────────────┴──> out
//
//   频率  f_i = fRoot · 2^(i/12) · (1 + detune_i)      i = 第 i 个半音, 0..35(3 八度)
//   掩码  mask_i = (scaleBits >> (i%12)) & 1          // 音阶外的半音直接不激励
//
// 参数 8 个（宿主只有前 8 个参数有调制槽，故恰好用满）：
//   root / scale / decay / tone / spread / mix / level / bypass
//
// 定标（2026-10-07 实测决定，见下）：fi.resonbp 的**峰增益恰好 = g·q**，
//   故取 g = 1/√q ⇒ 单谐振器峰增益 = √q（decay=0.55 → q≈146 → 12.1×），
//   36 路除 √36 后整机对"持续准频音"约 2.0×。若不做这一步，
//   decay=1 时整机增益达 36.8×（+31dB），必然削顶。
//
// 编译：cd faust && node build.mjs src/color_resonator.dsp
// ============================================================================

declare name "ColorResonator";
declare license "same as repository";

import("stdfaust.lib");

// ---------------------------------------------------------------- 参数（8 个）
root   = hslider("root[midi]", 36, 24, 60, 1);     // 根音（MIDI 音高，bass 范围）
scale  = nentry("scale[major:minor:dorian:pentatonic:harmonic_minor]", 0, 0, 4, 1);
decay  = hslider("decay",  0.55, 0.0, 1.0, 0.01);  // 谐振尾音 → Q (8..258)
tone   = hslider("tone",   0.50, 0.0, 1.0, 0.01);  // 三个八度间的能量倾斜(±4.5dB)
spread = hslider("spread", 0.15, 0.0, 1.0, 0.01);  // 失谐/展宽(±7 音分)
mix    = hslider("mix",    1.00, 0.0, 1.0, 0.01);  // 干湿比
level  = hslider("level",  1.00, 0.0, 3.0, 0.01);  // 输出电平
bypass = checkbox("bypass");

// ---------------------------------------------------------------- 音阶掩码
// bit i = 相对根音的第 i 个半音是否在音阶内（12 位整数）
//   major 2741 / minor 1453 / dorian 1709 / pentatonic 661 / harmonic_minor 2477
//
// ★★ 坑：Faust 的 `select2(sel, x, y)` 语义是 **(1-sel)*x + sel*y**，
//    即 **sel != 0 时取 y（第二个参数）**，跟"if 条件 then 第一个"的直觉相反。
//    我最初用嵌套 select2 写五个音阶，结果所有 scale 都落到同一个分支
//    （实测 scale=0 恒得 2477、scale=1..4 恒得 2741）。
//    ⇒ 所以"条件成立时想要的值"必须写在**第二位**：select2(cond, 否值, 是值)。
scaleBits = select2(scale < 0.5,
              select2(scale < 1.5,
                select2(scale < 2.5,
                  select2(scale < 3.5, 2477, 661),
                  1709),
                1453),
              2741);

// ---------------------------------------------------------------- 谐振器组
NSEMI = 12;
NOCT  = 3;
NRES  = NSEMI * NOCT;                              // 36 个谐振器 = 12 半音 × 3 八度

// ★★ 头号坑：Faust 的 "/" 是**浮点除法**，`i / 12` 得到 0.0833 而不是 0。
//    我最初写 `semi(i) + NSEMI*oct(i)` 求半音序号，结果整个式子退化成
//    `i + i%12`，freq(4) 算成了 103.8 Hz（正确是 82.4），全盘错位。
//    ⇒ 频率直接用 i（第 i 个谐振器 = 相对根音第 i 个半音）；真要取整用 int()。
//    （"%" 是整数取余，本身没问题。）
semi(i) = i % NSEMI;

fRoot     = 440.0 * pow(2.0, (root - 69.0) / 12.0);
// detune 以"音分"为单位；ln2/1200 = 5.776e-4，线性化足够准（±4 音分内误差 <1e-9）
// 上限取 ±7 音分：±10 音分实测准频音掉 10dB（把谐振器推出自身 0.25~0.45Hz 带宽），
// ±4 音分只掉 0.7dB（几乎听不出）—— 取中间值，既听得到"展宽/去僵化"，又不动摇音准。
detune(i) = (float(i % 5) - 2.0) * 3.5 * spread;                  // ±7 cent @ spread=1
freq(i)   = fRoot * pow(2.0, float(i) / 12.0) * (1.0 + detune(i) * 0.0005776);

mask(i) = float((scaleBits >> semi(i)) & 1);
// tone 是三个八度之间的 dB 倾斜：tone=0.5 全平；tone=1 抬高频端 / tone=0 抬低频端
tilt(i) = pow(2.0, (float(i) / float(NRES) - 0.5) * (tone - 0.5) * 3.0);
gain(i) = mask(i) * tilt(i);

q = 8.0 + decay * 250.0;                               // 8 .. 258

// ★ fi.resonbp(fc, q, g, x) 的峰增益 = g·q（实测：q=8/40/145/258 → 8.0/40.0/143.5/258.0，
//   且与 fc 无关）。取 g = 1/√q ⇒ 峰增益 √q，decay 只改尾巴长度、不再爆电平。
gres   = 1.0 / sqrt(q);
res(i) = fi.resonbp(freq(i), q, gres);

// 36 路非相干求和 ⇒ 幅度约涨 sqrt(36)=6 倍，故内部先除回来，level 再补
norm = 1.0 / sqrt(float(NRES));

wet(x) = (x <: par(i, NRES, res(i) : *(gain(i))) :> _) * norm;

// ---------------------------------------------------------------- 混合与旁通
// bypass 打开时输出原始信号（真直通，不是静音）
process(x) = select2(bypass, x * (1.0 - mix) + wet(x) * mix * level, x);
