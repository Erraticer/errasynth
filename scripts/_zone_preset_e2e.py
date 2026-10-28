"""M3 端到端：一个真实的双 zone 预设，存出去是一份文档 + 一个文件夹，读回来还是两行。

    python scripts/_zone_preset_e2e.py
    ERRA_EXE=D:/osb-ws_sampler/.../ErraSynth.exe python scripts/_zone_preset_e2e.py

探针分工（别重复它们的活）：

| 器具 | 测的是 |
|---|---|
| `tools/zone_table_test.ps1` | 引擎写出来的**文档**（37 项，不起进程） |
| `tools/preset_assets_test.ps1` | **容器**折叠/展开（18 项，不碰引擎以外的东西） |
| 本脚本 | 两者之间的**接线**：`savePreset` → `stateToStringForFile` → `externalise` → 磁盘， 以及 `importPreset` → `loadPresetFile` → `unfold` → `loadFromJson` |

最后那 20 行接线是唯一没有探针覆盖的地方，因为它要求一个完整的 `ErraSynthAudioProcessor`。
用控制口是为了不走界面：`cmd=save` 调的就是 `savePreset`，`cmd=import` 调的就是
`importPreset`，与菜单存盘是同一条路径。

**怎么不用鼠标就得到两行 zone**：`ERRA_SYNTH_ZONE_EDIT=2` 让编辑器开在 SAMPLE 页并把表
播种成两行（`SampleZoneOverlay::seedZones`）。`addZone` 给新行的是 bank 的 `silent` 缓冲，
所以两行都有 PCM —— 这也正是"没有音频的行"在本引擎里不存在的原因。

一条从头到尾的判据链：
    两行 → 存 → 文件夹里两个 wav（文档里没有 samples）→ 读 → 再存 → 同一个文档
任何一环丢了 zone，第二份文档就只有一行、没有文件夹，最后那条比对必然红。
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))          # <repo>/scripts
REPO = os.path.dirname(HERE)
TOOLS = os.environ.get("ERRA_TOOLS") or os.path.join(REPO, "tools")
sys.path.insert(0, HERE)
sys.path.insert(0, TOOLS)

import errasynth_client as osx                                   # noqa: E402
from erra_procs import kill_instances_of                          # noqa: E402

# 本线的构建树优先于装机点：这个脚本验的是刚改的代码，不是 D:/errasynth 上那份。
def _pick_exe():
    for path in (os.environ.get("ERRA_EXE") or "",
                 os.path.join(REPO, "..", "..", "osb-ws_sampler",
                              "ErraSynth_artefacts", "Release", "Standalone",
                              "ErraSynth.exe"),
                 r"D:/osb-ws_sampler/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe",
                 r"D:/errasynth/ErraSynth.exe"):
        if path and os.path.exists(path):
            return os.path.abspath(path)
    return r"D:/errasynth/ErraSynth.exe"


EXE = _pick_exe()
SEED = 2

failures = 0
checks = 0


def check(what, ok, detail=""):
    global failures, checks
    checks += 1
    if not ok:
        failures += 1
    print(f"{'PASS' if ok else 'FAIL'}   {what}")
    if detail:
        print(f"         {detail}")
    sys.stdout.flush()
    return ok


def wavs(folder):
    if not os.path.isdir(folder):
        return []
    return sorted(n for n in os.listdir(folder) if n.lower().endswith(".wav"))


def sample_of(path):
    """文档里 `settings.sample` 那一块 —— 里面没有预设名，所以两份可以直接比。"""
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)["settings"]["sample"]


def same_table(one, other):
    """两份 `settings.sample` 是否描述同一张表。

    文件夹名**不参与比较**，而且必须不参与：它跟着预设名走，两份文件本来就叫
    `two.errasynth` 和 `again.errasynth`。第一版直接 `one == other` 就红在这一条上 ——
    差的全是 `two_samples/` 对 `again_samples/`，三行，音频一个字节都没差。要钉的是
    "同一个表写出来还是同一个表"，不是"两个不同名字的文件长一样"。
    """
    def strip(node):
        if isinstance(node, dict):
            return {k: (os.path.basename(v) if k == "file" and isinstance(v, str)
                        else strip(v))
                    for k, v in node.items()}
        if isinstance(node, list):
            return [strip(v) for v in node]
        return node
    return strip(one) == strip(other)


def launch():
    kill_instances_of(EXE)          # 按路径，不按映像名：装机那份是同名不同二进制
    time.sleep(1.0)
    env = dict(os.environ)
    env["ERRA_SYNTH_ZONE_EDIT"] = str(SEED)
    return subprocess.Popen([EXE], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    print("exe:", EXE)
    out = tempfile.mkdtemp(prefix="erra_zone_e2e_")
    print("out:", out)
    a = os.path.join(out, "two.errasynth")
    b = os.path.join(out, "again.errasynth")

    proc = launch()
    c = None
    for _ in range(60):
        try:
            c = osx.connect(pid=proc.pid)
            break
        except osx.NotFound:
            time.sleep(0.5)
    if c is None:
        print("FAIL: no control server")
        kill_instances_of(EXE)
        return 1

    try:
        # 播种发生在编辑器构造时，控制口可能先起来
        time.sleep(1.5)

        # ---- 存 ----------------------------------------------------------
        print("\n--- 存：两行 → 文档 + 文件夹 ---")
        r = c.save_preset(a)
        print("      save:", r.get("message"))
        if not check("save 报告成功", bool(r.get("saved")), str(r)):
            return 1
        if not check("预设文件在", os.path.exists(a), a):
            return 1

        folder = os.path.join(out, "two_samples")
        found = wavs(folder)
        if not check("同名文件夹出现在旁边", os.path.isdir(folder), folder):
            return 1
        if not check(f"文件夹里 {SEED} 个 wav", len(found) == SEED, ", ".join(found)):
            return 1

        first = sample_of(a)
        rows = first.get("zones", [])
        check("文档里是整张表", len(rows) == SEED, f"{len(rows)} 行")

        inline = first.get("samples") is not None or any(
            row.get("samples") is not None for row in rows)
        check("音频不再内嵌", not inline,
              "顶层 samples=" + str(first.get("samples") is not None)
              + " 行内=" + str(sum(1 for row in rows if row.get("samples") is not None)))

        refs = [first.get("file", "")] + [row.get("file", "") for row in rows]
        check("每行都指到文件、且都在那个文件夹里",
              all(ref.startswith("two_samples/") for ref in refs),
              " | ".join(refs))

        check("顶层镜像指的是 row 0 那个文件，不是第二份",
              refs[0] == refs[1] if len(refs) > 1 else False,
              f"顶层={refs[0]} row0={refs[1] if len(refs) > 1 else '(缺)'}")

        # ---- 读回来 ------------------------------------------------------
        print("\n--- 读回来 ---")
        r = c.import_preset(a)
        print("      import:", r.get("message"))
        check("import 没报错", r.get("ok") is not False, str(r)[:200])

        # ---- 再存，两份文档应当一样 --------------------------------------
        print("\n--- 再存：同一个表应当写出同一个文档 ---")
        r = c.save_preset(b)
        print("      save:", r.get("message"))
        check("第二次 save 成功", bool(r.get("saved")), str(r))
        if os.path.exists(b):
            again = sample_of(b)
            check("读回来的表还是两行", len(again.get("zones", [])) == SEED,
                  f"{len(again.get('zones', []))} 行")
            check("两份文档是同一张表（文件夹名除外）", same_table(again, first),
                  "identical" if same_table(again, first) else "differs")
            check("第二个文件夹里也是两个 wav",
                  len(wavs(os.path.join(out, "again_samples"))) == SEED,
                  ", ".join(wavs(os.path.join(out, "again_samples"))))

        # ---- 单 zone 不落文件夹 ------------------------------------------
        # 这一条**不在这里测**：控制口没有删行的命令，把表接回一行要走界面。
        # 它由 tools/preset_assets_test.ps1 的 C11 覆盖（一行 → 不折叠、清掉残留），
        # 而"1 行时 savePreset 走的是同一条 externalise"是本文件的读法，不是假设。
    finally:
        kill_instances_of(EXE)

    print(f"\n{checks} checks, {failures} failed")
    print("RESULT:", "PASS" if failures == 0 else "FAIL")
    if failures == 0:
        shutil.rmtree(out, ignore_errors=True)
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
