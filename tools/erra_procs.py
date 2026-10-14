# -*- coding: utf-8 -*-
"""按「路径」而不是「进程名」定位正在运行的 ErraSynth 实例。

为什么需要它
------------
`taskkill /IM ErraSynth.exe /F` 是按**镜像名**匹配的，而本机上同时存在两个不同
来源的同名可执行文件：

    D:\\errasynth\\ErraSynth.exe                                            <- 装机点（日常在用）
    <buildtree>\\ErraSynth_artefacts\\Release\\Standalone\\ErraSynth.exe     <- 构建产物

于是「构建前清场」这个动作会把**装机点上正在用的那个实例**一起杀掉 —— 而构建其实
只需要它即将重新链接的那一个 artefact；验收也只需要它自己那份被测二进制。
2026-10-11 实测踩到：构建撞 LNK1104（同一构建树上并发链接），
并且 `_acceptance.py` / `_fxp_save_test.py` 一跑就顺手干掉装机点实例。

实现
----
* `taskkill` **没有**「按路径」这一项过滤（只有 IMAGENAME / PID / SESSION /
  STATUS / WINDOWTITLE / MEMUSAGE），所以不能只靠 taskkill 解决。
* 实例发现卡片 `%APPDATA%/ErraSynth/instances/<pid>.json` 只记 `app`/`pid`/`port`，
  **不含 exe 路径**（而且从不清理陈旧卡片），所以它也帮不上忙。
* 剩下的办法就是枚举进程的 `Path` —— 这里借 PowerShell 的 `Get-Process`
  （本项目的构建链路本来就依赖 PowerShell，不引入新依赖）。
* **读不到 `Path` 的进程一律放过**：杀不动是安全方向，宁可少杀不可错杀。

本模块只提供「按路径匹配 + 按 pid 杀」，**不改变调用方清场的时机与顺序**。
命令行自检：

    python tools/erra_procs.py                  # 列出所有实例及其路径
    python tools/erra_procs.py <exe 路径>       # 只杀「跑的就是这个 exe」的实例
"""
import os
import subprocess

__all__ = ["erra_processes", "kill_instances_of", "same_exe"]

_PS_QUERY = (
    "Get-Process ErraSynth -ErrorAction SilentlyContinue | ForEach-Object {"
    " $p = $null; try { $p = $_.Path } catch { };"
    " Write-Output ($_.Id.ToString() + '|' + $p) }"
)


def erra_processes(timeout=20.0):
    """返回 [(pid, exe_path), ...]，含每一个正在运行的 ErraSynth 进程。

    `exe_path` 读不到时为 `""`（提权 / 受保护的进程）。枚举本身失败时返回 `[]` ——
    调用方要把它理解成「一个都没认出来」，**不是**「一个都没在跑」。
    """
    try:
        done = subprocess.run(
            ["powershell", "-NoProfile", "-NonInteractive", "-Command", _PS_QUERY],
            capture_output=True, text=True, timeout=timeout)
    except Exception:
        return []

    found = []
    for line in (done.stdout or "").splitlines():
        line = line.strip()
        if "|" not in line:
            continue
        pid_text, _, path = line.partition("|")
        try:
            found.append((int(pid_text.strip()), path.strip()))
        except ValueError:
            continue
    return found


def same_exe(a, b):
    """路径相等判定，容忍分隔符/大小写差异；任一侧为空即 False。"""
    if not a or not b:
        return False
    return os.path.normcase(os.path.abspath(a)) == os.path.normcase(os.path.abspath(b))


def kill_instances_of(exe, log=None):
    """只杀「自己跑的就是 `exe`」的那些 ErraSynth 实例，返回被杀的 pid 列表。

    路径读不到的实例放过（见模块 docstring）。除这些之外**不碰任何东西**：
    构建树清场时，装机点 `D:\\errasynth` 上正在用的实例会活下来。
    """
    target = os.path.normcase(os.path.abspath(exe))
    killed = []
    for pid, path in erra_processes():
        if not path:
            if log:
                log("  stoplk: pid=%d 路径读不到，放过" % pid)
            continue
        if os.path.normcase(os.path.abspath(path)) != target:
            if log:
                log("  stoplk: pid=%d 是别处的实例，放过 (%s)" % (pid, path))
            continue
        subprocess.run(["taskkill", "/F", "/PID", str(pid)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        killed.append(pid)
        if log:
            log("  stoplk: pid=%d 已杀 (%s)" % (pid, path))
    return killed


if __name__ == "__main__":
    import sys

    if len(sys.argv) > 1:
        print("target =", sys.argv[1])
        print("killed =", kill_instances_of(sys.argv[1], log=lambda s: print(s)))
    else:
        rows = erra_processes()
        if not rows:
            print("no ErraSynth process")
        for pid, path in rows:
            print("pid=%-7d %s" % (pid, path or "(路径读不到)"))
