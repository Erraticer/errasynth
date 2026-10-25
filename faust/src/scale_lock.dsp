// ============================================================================
//  scale_lock — 音阶锁定（Pitchmap 式 pitch mapping 的可行内核）
// ============================================================================
//  一句话：把输入的频谱按**半音分辨率**切开，凡是不在选定音阶上的带，
//  就地搬到最近的音阶半音上去。听起来像"弹错的音被自动纠正到调内"。
//
//  输入 ─┬─[24 个半音带通]─[包络]─┐
//        │                        └─ × sin(2π·f_target·t) ─┐
//        └─[高通 >1 kHz]───────────────────────────────┤
//                                                         └─ norm ─ mix ─ level
//
//  ★ 为什么不是 Zynaptiq 那个：
//    他们靠 partial tracking + 相位保持，本后端拿不到（检测成本见下）。
//    这里用的是 vocoder 重合成：**丢掉原相位**，用振荡器按目标频率重新搭。
//    结果是"音高对了，但音色变电子/瞬态变糊"。这是本路线的物理下限，
//    不是实现没做好。原型就是拿来判断这个下限能不能接受的。
//
//  ★ 频段：C2(65.4) ~ B6(1956)，**60 个半音带**，Q=17（带宽≈1 个半音）。
//    覆盖全部乐音基频（男低音 ~82 Hz、女高音 ~1 kHz 都在内）。
//    实测 CPU 6% 单核（双通道 ~12%），比 spectral_morph 的 22.7% 轻得多。
//    >1956 Hz 走 air 直通（= 最高带中心，不能再写死别的值）。
// ============================================================================

declare name "ScaleLock";
declare author "ErraSynth";
declare license "MIT";

import("stdfaust.lib");

// ---------------------------------------------------------------- 编译期常量
B      = 60;                  // 半音带数（C2 起，60 个半音 = 5 个八度）
LO     = 65.4064;             // C2
Q      = 17.0;                // ≈ 1/Q 半音带宽 ⇒ 相邻带刚好交接
// ★ air 分频点必须**正好等于最高带的中心**（= fc(B-1)），否则 494~1000 Hz
//   这一段既不被 vocoder 处理、也不被 air 直通 ⇒ 整段中频凭空消失，
//   听起来像"电话机 + 高音喇叭"。（第一版写成 1000 Hz 就是这样）
HI_AIR = LO * pow(2.0, float(B - 1) / 12.0);
SOFT_T = 1.0;                 // 软限幅拐点
NORM   = 1.0 / sqrt(float(B)); // B 带非相干求和 ⇒ 除 √B

fc(i) = LO * pow(2.0, float(i) / 12.0);   // 带 i 的中心（= 半音塔）

// ---------------------------------------------------------------- 参数
// 宿主按字母序绑槽 ⇒ param_1=air, param_2=bypass, param_3=key,
//                    param_4=level, param_5=mix, param_6=scale,
//                    param_7=smooth, param_8=strength
air      = hslider("air",      0.25, 0.0,  1.0, 0.01);  // >1k 直通量（救音色）
key      = hslider("key",      0.0,  0.0, 11.0, 1.0);   // 根音：0=C 1=C# … 11=B
level    = hslider("level",    1.0,  0.0,  2.0, 0.01);  // 输出电平
mix      = hslider("mix",      1.0,  0.0,  1.0, 0.01);  // 干湿
scale    = hslider("scale",    0.0,  0.0,  2.0, 1.0);   // 0=大调 1=小调 2=五声
smooth   = hslider("smooth",  30.0,  5.0, 250.0, 1.0);  // 包络跟随 ms
strength = hslider("strength", 1.0,  0.0,  1.0, 0.01);  // 吸附强度（0=不搬）
bypass   = checkbox("bypass");

// ---------------------------------------------------------------- 音阶偏移表
// 每个 pc（相对根音的 pitch class）要搬几个半音才能落到音阶内。
// 只做 ±1~2 的半音吸附 —— 这才是"音阶锁定"，不是"整体移调"。
// ★ 写成 select2 链是因为 pc 含运行时参数 key（旋钮），不能用编译期查表。
//   每个带每样本约 5~7 次浮点比较，实测远低于带通滤波的成本。
// ★★ select2 的参数顺序是**反的**：`select2(cond, a, b)` 在 cond=0 时取 a、
//    cond=1 时取 b（实测确认，和 C 的 ?: 相反）。所以"命中时返回 X"要写成第三参。
//    这里踩过一次：写成 select2(cond, X, 下一层) 时，cond=1 反而跳进下一层，
//    结果所有带都拿到 +1 半音 —— 表现为"全部音频被升了一个半音"，不是"没处理"。
offMaj(pc)  = select2(pc == 10.0,
              select2(pc ==  8.0,
              select2(pc ==  6.0,
              select2(pc ==  3.0,
              select2(pc ==  1.0, 0.0, -1.0),   // pc 1 → -1
              1.0),                              // pc 3 → +1
              -1.0),                             // pc 6 → -1
              1.0),                              // pc 8 → +1
              1.0);                              // pc 10 → +1

offMin(pc)  = select2(pc == 11.0,
              select2(pc ==  9.0,
              select2(pc ==  6.0,
              select2(pc ==  4.0,
              select2(pc ==  1.0, 0.0, -1.0),
              1.0),
              -1.0),
              -1.0),
              1.0);

// ★ pc=5 (F) 必须 = -1（去 E），第一版写成 +1 会落到 F#（6），
//   而 F# 也不在五声里 —— 等于"搬了个寂寞"。实测落点 5→6 就是这个 bug。
offPent(pc) = select2(pc == 11.0,
              select2(pc == 10.0,
              select2(pc ==  8.0,
              select2(pc ==  6.0,
              select2(pc ==  5.0,
              select2(pc ==  3.0,
              select2(pc ==  1.0, 0.0, -1.0),
              1.0),                              // pc 3  → +1 (4)
              -1.0),                             // pc 5  → -1 (4)
              1.0),                              // pc 6  → +1 (7)
              1.0),                              // pc 8  → +1 (9)
              -1.0),                             // pc 10 → -1 (9)
              1.0);                              // pc 11 → +1 (12)

offRaw(pc) = select3(int(scale), offMaj(pc), offMin(pc), offPent(pc));

// 带 i 的 pitch class（减去根音后取模 12）
// ★ 不用 ma.mod（本版 Faust 没有该符号），也不用 ma.fmod（负数会给负值）
modp(x, n) = x - n * floor(x / n);
pcOf(i) = modp(float(i) - key, 12.0);

// 目标频率：带中心 × 2^(off·strength/12)
// 用 pow(2.0, ·)：白键带的 off 在编译期就是常量 0 ⇒ `pow(2,0)` 折叠成 1.0，
// 只有黑键带（5/12 × 60 = 25 个）真的调 libm。换成 4 阶泰勒多项式做过 A/B，
// 两者差值落在本机测量噪声里（6.7~9.1% 的抖动），所以保留可折叠的写法。
ftarget(i) = fc(i) * pow(2.0, offRaw(pcOf(i)) * strength * (1.0 / 12.0));

// ---------------------------------------------------------------- 每带重合成
tEnv(i) = smooth * 0.001;

// 带通 → 包络。★ 拆成两步是为了让**可视化复用这个包络**：
//   表头读的就是 vocoder 自己量到的带能量，不再额外跑一遍滤波器。
bandEnv(i) = fi.resonbp(fc(i), Q, 1.0) : an.amp_follower_ar(tEnv(i), tEnv(i) * 2.0);
// 包络 × 目标频率振荡器
// ★ 振荡器相位: os.phasor(1.0, f) 是 (period, freq)，首参不是频率（踩过）
bandSig(i, e) = e * sin(2.0 * ma.PI * os.phasor(1.0, ftarget(i)));

// ---------------------------------------------------------------- 可视化（120 个表头）
//  60 根 "e01..e60" = 每个半音带的能量（vocoder 自己算出来的那个包络）
//  60 个 "k01..k60" = 这个半音在不在当前音阶里 ⇒ 拖 key / scale / strength，整排实时重画
//
//  ★★ 为什么是 120 行硬写：Faust 的 bargraph label 必须字面量，**调用点也要字面量** ——
//     写成 engM(i, e)（i 是 par 的形参）会直接 `pattern matching failed`。
//     这几段由生成脚本产出（见 .workbuddy 里的 build_scale_ui.py），改 B 就重跑，不要手改。
//
//  ★ 表头不占调制槽：params_ 与 meters_ 是两条独立 vector（user_module_host.cpp:184）。
//  ★ 用 attach() 旁听：attach(a,b) 输出 a、只求值 b ⇒ 音频通路不变。
//  ★ 掩码必须挂**非常量**信号（这里依赖 key/scale/strength），纯常量会被 Faust 折叠掉。
//  ★ 每样本 60 次 log 是白给的开销，所以压缩用 sqrt（硬件指令）而不是 dB。
engVal(v)  = min(1.0, max(0.0, sqrt(max(v, 0.0)) * 0.46 - 0.06));
// 音阶内 ⇔ offRaw(pc) == 0（就是"这个带不需要被搬"）
inScale(i) = select2(abs(offRaw(pcOf(i))) < 0.5, 0.0, 1.0);
// 掩码高度 = 0.20（边界常在）+ 0.55 × strength（吸附强度）⇒ 拖 STRENGTH 整排升降
mskLvl(i)  = (0.20 + 0.55 * strength) * inScale(i);

// ---- 60 根能量柱 ----
engM(0, v) = v : engVal : vbargraph("e01", 0.0, 1.0);
engM(1, v) = v : engVal : vbargraph("e02", 0.0, 1.0);
engM(2, v) = v : engVal : vbargraph("e03", 0.0, 1.0);
engM(3, v) = v : engVal : vbargraph("e04", 0.0, 1.0);
engM(4, v) = v : engVal : vbargraph("e05", 0.0, 1.0);
engM(5, v) = v : engVal : vbargraph("e06", 0.0, 1.0);
engM(6, v) = v : engVal : vbargraph("e07", 0.0, 1.0);
engM(7, v) = v : engVal : vbargraph("e08", 0.0, 1.0);
engM(8, v) = v : engVal : vbargraph("e09", 0.0, 1.0);
engM(9, v) = v : engVal : vbargraph("e10", 0.0, 1.0);
engM(10, v) = v : engVal : vbargraph("e11", 0.0, 1.0);
engM(11, v) = v : engVal : vbargraph("e12", 0.0, 1.0);
engM(12, v) = v : engVal : vbargraph("e13", 0.0, 1.0);
engM(13, v) = v : engVal : vbargraph("e14", 0.0, 1.0);
engM(14, v) = v : engVal : vbargraph("e15", 0.0, 1.0);
engM(15, v) = v : engVal : vbargraph("e16", 0.0, 1.0);
engM(16, v) = v : engVal : vbargraph("e17", 0.0, 1.0);
engM(17, v) = v : engVal : vbargraph("e18", 0.0, 1.0);
engM(18, v) = v : engVal : vbargraph("e19", 0.0, 1.0);
engM(19, v) = v : engVal : vbargraph("e20", 0.0, 1.0);
engM(20, v) = v : engVal : vbargraph("e21", 0.0, 1.0);
engM(21, v) = v : engVal : vbargraph("e22", 0.0, 1.0);
engM(22, v) = v : engVal : vbargraph("e23", 0.0, 1.0);
engM(23, v) = v : engVal : vbargraph("e24", 0.0, 1.0);
engM(24, v) = v : engVal : vbargraph("e25", 0.0, 1.0);
engM(25, v) = v : engVal : vbargraph("e26", 0.0, 1.0);
engM(26, v) = v : engVal : vbargraph("e27", 0.0, 1.0);
engM(27, v) = v : engVal : vbargraph("e28", 0.0, 1.0);
engM(28, v) = v : engVal : vbargraph("e29", 0.0, 1.0);
engM(29, v) = v : engVal : vbargraph("e30", 0.0, 1.0);
engM(30, v) = v : engVal : vbargraph("e31", 0.0, 1.0);
engM(31, v) = v : engVal : vbargraph("e32", 0.0, 1.0);
engM(32, v) = v : engVal : vbargraph("e33", 0.0, 1.0);
engM(33, v) = v : engVal : vbargraph("e34", 0.0, 1.0);
engM(34, v) = v : engVal : vbargraph("e35", 0.0, 1.0);
engM(35, v) = v : engVal : vbargraph("e36", 0.0, 1.0);
engM(36, v) = v : engVal : vbargraph("e37", 0.0, 1.0);
engM(37, v) = v : engVal : vbargraph("e38", 0.0, 1.0);
engM(38, v) = v : engVal : vbargraph("e39", 0.0, 1.0);
engM(39, v) = v : engVal : vbargraph("e40", 0.0, 1.0);
engM(40, v) = v : engVal : vbargraph("e41", 0.0, 1.0);
engM(41, v) = v : engVal : vbargraph("e42", 0.0, 1.0);
engM(42, v) = v : engVal : vbargraph("e43", 0.0, 1.0);
engM(43, v) = v : engVal : vbargraph("e44", 0.0, 1.0);
engM(44, v) = v : engVal : vbargraph("e45", 0.0, 1.0);
engM(45, v) = v : engVal : vbargraph("e46", 0.0, 1.0);
engM(46, v) = v : engVal : vbargraph("e47", 0.0, 1.0);
engM(47, v) = v : engVal : vbargraph("e48", 0.0, 1.0);
engM(48, v) = v : engVal : vbargraph("e49", 0.0, 1.0);
engM(49, v) = v : engVal : vbargraph("e50", 0.0, 1.0);
engM(50, v) = v : engVal : vbargraph("e51", 0.0, 1.0);
engM(51, v) = v : engVal : vbargraph("e52", 0.0, 1.0);
engM(52, v) = v : engVal : vbargraph("e53", 0.0, 1.0);
engM(53, v) = v : engVal : vbargraph("e54", 0.0, 1.0);
engM(54, v) = v : engVal : vbargraph("e55", 0.0, 1.0);
engM(55, v) = v : engVal : vbargraph("e56", 0.0, 1.0);
engM(56, v) = v : engVal : vbargraph("e57", 0.0, 1.0);
engM(57, v) = v : engVal : vbargraph("e58", 0.0, 1.0);
engM(58, v) = v : engVal : vbargraph("e59", 0.0, 1.0);
engM(59, v) = v : engVal : vbargraph("e60", 0.0, 1.0);

// ---- 60 个音阶掩码 ----
mskM(0, v) = v : vbargraph("k01", 0.0, 1.0);
mskM(1, v) = v : vbargraph("k02", 0.0, 1.0);
mskM(2, v) = v : vbargraph("k03", 0.0, 1.0);
mskM(3, v) = v : vbargraph("k04", 0.0, 1.0);
mskM(4, v) = v : vbargraph("k05", 0.0, 1.0);
mskM(5, v) = v : vbargraph("k06", 0.0, 1.0);
mskM(6, v) = v : vbargraph("k07", 0.0, 1.0);
mskM(7, v) = v : vbargraph("k08", 0.0, 1.0);
mskM(8, v) = v : vbargraph("k09", 0.0, 1.0);
mskM(9, v) = v : vbargraph("k10", 0.0, 1.0);
mskM(10, v) = v : vbargraph("k11", 0.0, 1.0);
mskM(11, v) = v : vbargraph("k12", 0.0, 1.0);
mskM(12, v) = v : vbargraph("k13", 0.0, 1.0);
mskM(13, v) = v : vbargraph("k14", 0.0, 1.0);
mskM(14, v) = v : vbargraph("k15", 0.0, 1.0);
mskM(15, v) = v : vbargraph("k16", 0.0, 1.0);
mskM(16, v) = v : vbargraph("k17", 0.0, 1.0);
mskM(17, v) = v : vbargraph("k18", 0.0, 1.0);
mskM(18, v) = v : vbargraph("k19", 0.0, 1.0);
mskM(19, v) = v : vbargraph("k20", 0.0, 1.0);
mskM(20, v) = v : vbargraph("k21", 0.0, 1.0);
mskM(21, v) = v : vbargraph("k22", 0.0, 1.0);
mskM(22, v) = v : vbargraph("k23", 0.0, 1.0);
mskM(23, v) = v : vbargraph("k24", 0.0, 1.0);
mskM(24, v) = v : vbargraph("k25", 0.0, 1.0);
mskM(25, v) = v : vbargraph("k26", 0.0, 1.0);
mskM(26, v) = v : vbargraph("k27", 0.0, 1.0);
mskM(27, v) = v : vbargraph("k28", 0.0, 1.0);
mskM(28, v) = v : vbargraph("k29", 0.0, 1.0);
mskM(29, v) = v : vbargraph("k30", 0.0, 1.0);
mskM(30, v) = v : vbargraph("k31", 0.0, 1.0);
mskM(31, v) = v : vbargraph("k32", 0.0, 1.0);
mskM(32, v) = v : vbargraph("k33", 0.0, 1.0);
mskM(33, v) = v : vbargraph("k34", 0.0, 1.0);
mskM(34, v) = v : vbargraph("k35", 0.0, 1.0);
mskM(35, v) = v : vbargraph("k36", 0.0, 1.0);
mskM(36, v) = v : vbargraph("k37", 0.0, 1.0);
mskM(37, v) = v : vbargraph("k38", 0.0, 1.0);
mskM(38, v) = v : vbargraph("k39", 0.0, 1.0);
mskM(39, v) = v : vbargraph("k40", 0.0, 1.0);
mskM(40, v) = v : vbargraph("k41", 0.0, 1.0);
mskM(41, v) = v : vbargraph("k42", 0.0, 1.0);
mskM(42, v) = v : vbargraph("k43", 0.0, 1.0);
mskM(43, v) = v : vbargraph("k44", 0.0, 1.0);
mskM(44, v) = v : vbargraph("k45", 0.0, 1.0);
mskM(45, v) = v : vbargraph("k46", 0.0, 1.0);
mskM(46, v) = v : vbargraph("k47", 0.0, 1.0);
mskM(47, v) = v : vbargraph("k48", 0.0, 1.0);
mskM(48, v) = v : vbargraph("k49", 0.0, 1.0);
mskM(49, v) = v : vbargraph("k50", 0.0, 1.0);
mskM(50, v) = v : vbargraph("k51", 0.0, 1.0);
mskM(51, v) = v : vbargraph("k52", 0.0, 1.0);
mskM(52, v) = v : vbargraph("k53", 0.0, 1.0);
mskM(53, v) = v : vbargraph("k54", 0.0, 1.0);
mskM(54, v) = v : vbargraph("k55", 0.0, 1.0);
mskM(55, v) = v : vbargraph("k56", 0.0, 1.0);
mskM(56, v) = v : vbargraph("k57", 0.0, 1.0);
mskM(57, v) = v : vbargraph("k58", 0.0, 1.0);
mskM(58, v) = v : vbargraph("k59", 0.0, 1.0);
mskM(59, v) = v : vbargraph("k60", 0.0, 1.0);

// ---------------------------------------------------------------- 主信号流
spSq(x) = x * x;
// 软限幅：|y| ≪ T 时严格线性（与 spectral_morph 同一个式子）
soft(y) = y / sqrt(sqrt(1.0 + spSq(spSq(y / SOFT_T))));

// 高频直通：救回齿音/瞬态，否则整段会像"电话里的合成器"
airSig(x) = x : fi.highpass(2, HI_AIR) : *(air);

// ★★ vocoder 的电平**随素材类型漂移**：白噪进出 1:1，但单音/乐音会到 +8.5 dB
//    （实测：锯齿琶音 dry peak 0.364 → wet 0.972）。原因是包络跟随器量的是**峰值**
//    而不是能量，一个音被多个带同时抓住时各带都按满幅重合成。
//    解法：让湿信号的包络跟随输入包络（自适应，限幅 0.35~2.0 防止泵动）。
//    不做这步的话，用户第一反应会是"这插件电平坏了"，而不是听音阶。
process(x) = select2(bypass, out, x) : taps
with {
    // ★★ 求和必须仍然走 `par(...) :> _` —— 换成显式 60 路元组会让浮点求和顺序变化，
    //    音频就不再逐位相同了（实测 126720 个样本全不同）。表头因此挂在**另一条支路**上：
    //    `envs` 被引用两次（主路径 / 表头），两条支路共享同一组滤波器，只算一遍。
    envs  = x <: par(i, B, bandEnv(i));
    bands = envs : par(i, B, bandSig(i));
    wet0  = (bands :> _) * NORM;
    // 用 RMS（功率再开方）而不是峰值 —— 峰值跟随器对"多个带同时满幅"没有惩罚，
    // 换成 RMS 后单音和宽带的比值才对得上。
    rmsIn  = sqrt(max(spSq(x)    : an.amp_follower_ar(0.02, 0.15), 1e-8));
    rmsWet = sqrt(max(spSq(wet0) : an.amp_follower_ar(0.02, 0.15), 1e-8));
    lc     = min(3.0, max(0.15, rmsIn / rmsWet));
    wet    = wet0 * lc;
    // ★ soft 只作用在湿信号上：干路必须**逐位精确**，
    //   否则 mix=0 就不是真直通（render_check 要求 max|out-in| < 1e-6，
    //   而 soft 在 x=0.5、T=1 处会吃掉 7.5e-3，直接 FAIL）。
    wetS = soft(wet + airSig(x));
    out  = level * (x * (1.0 - mix) + wetS * mix);

    // ------------------------------------------------------------ 可视化支路
    //  envs 是 60 路带包络（与主路径同一个信号源，不重复跑滤波器）；
    //  60 个 engM 各自把一路包络压成 0..1 挂表头，求和结果丢掉（attach 保证它不被优化掉）。
    //  原来的 in_lvl / out_lvl 两个电平表撤掉了：60 根带柱本身就带电平信息。
    engBank = envs : ( engM(0), engM(1), engM(2), engM(3), engM(4), engM(5), engM(6), engM(7), engM(8), engM(9), engM(10), engM(11), engM(12), engM(13), engM(14), engM(15), engM(16), engM(17), engM(18), engM(19), engM(20), engM(21), engM(22), engM(23), engM(24), engM(25), engM(26), engM(27), engM(28), engM(29), engM(30), engM(31), engM(32), engM(33), engM(34), engM(35), engM(36), engM(37), engM(38), engM(39), engM(40), engM(41), engM(42), engM(43), engM(44), engM(45), engM(46), engM(47), engM(48), engM(49), engM(50), engM(51), engM(52), engM(53), engM(54), engM(55), engM(56), engM(57), engM(58), engM(59) ) :> _;
    mskBank = ( mskM(0, mskLvl(0)), mskM(1, mskLvl(1)), mskM(2, mskLvl(2)), mskM(3, mskLvl(3)), mskM(4, mskLvl(4)), mskM(5, mskLvl(5)), mskM(6, mskLvl(6)), mskM(7, mskLvl(7)), mskM(8, mskLvl(8)), mskM(9, mskLvl(9)), mskM(10, mskLvl(10)), mskM(11, mskLvl(11)), mskM(12, mskLvl(12)), mskM(13, mskLvl(13)), mskM(14, mskLvl(14)), mskM(15, mskLvl(15)), mskM(16, mskLvl(16)), mskM(17, mskLvl(17)), mskM(18, mskLvl(18)), mskM(19, mskLvl(19)), mskM(20, mskLvl(20)), mskM(21, mskLvl(21)), mskM(22, mskLvl(22)), mskM(23, mskLvl(23)), mskM(24, mskLvl(24)), mskM(25, mskLvl(25)), mskM(26, mskLvl(26)), mskM(27, mskLvl(27)), mskM(28, mskLvl(28)), mskM(29, mskLvl(29)), mskM(30, mskLvl(30)), mskM(31, mskLvl(31)), mskM(32, mskLvl(32)), mskM(33, mskLvl(33)), mskM(34, mskLvl(34)), mskM(35, mskLvl(35)), mskM(36, mskLvl(36)), mskM(37, mskLvl(37)), mskM(38, mskLvl(38)), mskM(39, mskLvl(39)), mskM(40, mskLvl(40)), mskM(41, mskLvl(41)), mskM(42, mskLvl(42)), mskM(43, mskLvl(43)), mskM(44, mskLvl(44)), mskM(45, mskLvl(45)), mskM(46, mskLvl(46)), mskM(47, mskLvl(47)), mskM(48, mskLvl(48)), mskM(49, mskLvl(49)), mskM(50, mskLvl(50)), mskM(51, mskLvl(51)), mskM(52, mskLvl(52)), mskM(53, mskLvl(53)), mskM(54, mskLvl(54)), mskM(55, mskLvl(55)), mskM(56, mskLvl(56)), mskM(57, mskLvl(57)), mskM(58, mskLvl(58)), mskM(59, mskLvl(59)) ) :> _;
    taps(y) = attach(attach(y, engBank), mskBank);
};
