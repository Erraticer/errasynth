# mascot 作者工具

给画小人的人用的两个脚本，**只用 Python 标准库**（不需要 Pillow，不需要装插件）。
随安装包发在 `安装目录\tools\mascot\`；绿色包在发布目录的 `tools\mascot\`。

格式与尺寸的权威说法在 [`docs/MASCOT_FORMAT.md`](../../docs/MASCOT_FORMAT.md)，
给作者的最短路径在 `Documents\ErraSynth\Mascots\README.txt`（插件首次运行会写）。

## validate.py —— 合法吗

```bash
python tools/mascot/validate.py "Documents\ErraSynth\Mascots\我的角色"
python tools/mascot/validate.py "...\我的角色" --quiet    # 只给结论行
```

退出码 `0` 合法 / `1` 不合法 / `2` 用法错，可以直接挂进脚本或 CI。

它检查：`mascot.json` 的 `format`/`version`/`canvas`、`idle` 必填（`active` 可选）、
帧必须是纯数字命名的 PNG（或者一张单图 `source: "sheet"` 按 `cols`/`rows` 切格，
见格式文档 §5.1）、同一状态内帧尺寸一致、帧尺寸是画布的整数倍且横纵倍率相同、
有没有 alpha 通道。然后会把切帧公式演一遍（`idx = floor(phase × 帧数)`），
「画了 8 张但只看得见 1 张」这类问题在这一行就露出来。

**这个文件是规格的可执行版本**。C++ 侧的读取在 `Source/ui/MascotPack.h`，两边必须逐条
一致；不一致时以 `docs/MASCOT_FORMAT.md` 为准，文档错了就改文档。

## preview.py —— 动起来什么样

```bash
python tools/mascot/preview.py "...\我的角色"        # 生成 <包>/preview.html
python tools/mascot/preview.py "...\我的角色" --bpm 96 --zoom 4
```

产出**单个** HTML（图片 base64 内嵌，发给别人也不会丢图），双击就能看：

* 尺寸是引擎真实的 120×120 窗口——内边距 6、底部 BPM 条 20，剩下的 108×88 才是画布，
  所以「角色画到边界外了没有」肉眼一看就知道；
* 按 manifest 里声明的时序播（`beats` 或 `seconds`；`idle` 声明成 `beats` 时用引擎的
  兜底 2.6 s，因为宿主停着的时候没有拍）；
* 能暂停、拖 BPM、逐帧看缩略图——作者最常问的就是「第 5 帧到底播到没有」。

## 为什么不是 GIF

GIF 只能给一张脱离上下文的图，而且得装 Pillow 才生成。HTML 零依赖、能复现真实窗口比例、
还能交互——这一条决定了作者能不能在自己机器上自查。
