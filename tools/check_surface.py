#!/usr/bin/env python3
"""Check that the three call surfaces describe the same capabilities.

ErraSynth can be driven from three places, and each of them writes its own list
of what it can do:

    the plugin   ControlServer_Introspect.cpp   the `help` table (the authority)
    MCP          errasynth_mcp.py               TOOLS
    CLI          errasynth.py                   the argparse subcommands

Nothing used to compare them, so a command added to the server could go missing
from the other two for releases - which is not a cosmetic bug: an agent that
was never told about a tool does not call it. The README said "18 native tools"
for two releases after the count had grown to 30.

This script is the comparison. It reads the three lists, and every name has to
be accounted for in COVERAGE below:

  * every wire command is either mapped to the tools/subcommands that expose it,
    or listed in NOT_EXPOSED with the reason it is not exposed;
  * every MCP tool and every CLI subcommand is named somewhere in COVERAGE (a
    tool nobody maps is a tool that was added and never wired up);
  * every name COVERAGE mentions actually exists.

A wire command with no entry fails the run - that is the whole point: adding a
command to the server and forgetting the other two surfaces is what the check
exists to catch, and it catches it on the first run rather than in a release.

    python tools/check_surface.py              # offline, reads the C++ source
    python tools/check_surface.py --live       # also asks a running instance

Exit 0 = the three surfaces agree. Exit 1 = at least one name is unaccounted for.
"""

from __future__ import annotations

import argparse
import importlib.util
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

# ---------------------------------------------------------------- the map ----
#
# wire command -> MCP tools -> CLI subcommands. Written by hand, because the
# names genuinely differ ("set" is set_parameter, "get" is get_parameter, the
# note family is two tools). This table is the declaration of that mapping; the
# check is what keeps the declaration and the code from drifting apart.
COVERAGE = {
    "hello|info":  (["get_status", "list_instances"], ["info", "instances"]),
    "list":        (["list_parameters"], ["list"]),
    "get":         (["get_parameter"], ["get"]),
    "readout":     (["readout"], ["readout"]),
    "set":         (["set_parameter"], ["set"]),
    "setMany":     (["set_parameters"], ["setmany"]),
    "previewParameters": (["set_parameters"], ["setmany"]),
    "applyParameterPreview": (["apply_parameter_preview"], ["apply-preview"]),
    "setManyStrict": (["set_parameters"], ["setmany"]),
    "setPresetParameters": (["set_parameters"], ["setmany"]),
    "modules": (["modules"], ["modules"]),
    "performance": (["performance"], ["performance"]),
    "reset":       (["reset_parameters"], ["reset"]),
    "undo|redo":   (["undo"], ["undo"]),
    "undoInfo":    (["undo"], ["undo"]),
    "mod":         (["lfo_shape", "list_modulation_sources", "list_modulation_destinations",
                     "list_modulation_connections", "connect_modulation",
                     "set_modulation", "disconnect_modulation"], ["mod"]),
    "import":      (["import_preset"], ["import"]),
    "save":        (["save_preset"], ["save"]),
    "saveSnapshot": (["save_preset"], ["save"]),
    "generate":    (["generate_sound"], ["generate"]),
    "preset":      (["get_preset_name"], ["preset"]),
    "settings":    (["editor_settings"], ["settings"]),
    "note":        (["play_note", "all_notes_off"], ["note", "allnotesoff"]),
    "pattern":     (["pattern"], ["pattern"]),
    "transcribe":  (["transcribe"], ["transcribe"]),
    "diagnostics": (["collect_diagnostics"], ["diagnostics"]),
    "skin":        (["list_skin_colours", "set_skin_colours", "set_skin_style",
                     "load_skin"], ["skin"]),
    "analyze":     (["analyze_preset"], ["analyze"]),
    "analyzeIsolated": (["analyze_preset", "wavetable"], ["analyze"]),
    "export":      (["export_result"], ["export"]),
    "page":        (["page"], ["page"]),
    "library":     (["library", "wavetable", "wave_frame"], ["library"]),
    "sample":      (["sample"], ["sample"]),
    "watch":       (["watch"], ["watch"]),
    "listen":      (["listen"], ["listen"]),
}

# Wire commands that deliberately have no MCP tool or CLI subcommand. Each one
# needs a reason, because "not exposed" and "forgotten" look identical otherwise.
NOT_EXPOSED = {
    "ping": "liveness probe; the MCP server answers JSON-RPC ping itself, and the "
            "CLI has `raw '{\"cmd\":\"ping\"}'`",
}

# Names that exist on a surface without mapping to a wire command of their own.
MCP_ONLY = {
    "draft_preset": "Bridge-owned private instrument reusing existing sound handlers",
    "list_instances": "discovery, served from the instance cards, not from a command",
}
CLI_ONLY = {
    "help": "prints the plugin's own help table; the command it sends is `help`",
    "raw": "escape hatch: sends any request object, including ones with no tool",
}

# Wire commands the dispatcher answers but `help` deliberately does not name.
# The reverse direction of the check: an implemented command that never made it
# into the help table is exactly how `library`, `sample` and `transcribe` were
# invisible to every agent for releases.
INTERNAL = {
    "help": "answers with the table itself; listing it inside the table would be circular",
    "shapetest": "times the wave-shape rebuild; a probe, not a capability",
    "render": "the analyzer's older name for analyze, kept as an alias",
    "schema": "the read family's older name for list, same answer",
}


def dispatcher_commands_from_source() -> list[str]:
    """Every cmd string the handlers test for, whether `==` or `!=`.

    The negative form matters: `handleSample` opens with `if (cmd != "sample")
    return {}`, so a grep for `cmd ==` alone would not see it - and that family
    was one of the ones missing from help.
    """
    source_dir = os.path.join(ROOT, "Source")
    found = set()
    for name in sorted(os.listdir(source_dir)):
        if not (name.startswith("ControlServer") and name.endswith(".cpp")):
            continue
        with open(os.path.join(source_dir, name), encoding="utf-8") as fh:
            found.update(re.findall(r'cmd\s*(?:==|!=)\s*"([A-Za-z]+)"', fh.read()))
    return sorted(found)


def wire_commands_from_source() -> list[str]:
    """The `help` table, read where it is defined.

    Reading the C++ source rather than a running instance keeps the check
    usable with nothing open - and the table is a literal array, so the parse is
    exact. `--live` re-checks against the real server for the day that stops
    being true.
    """
    path = os.path.join(ROOT, "Source", "ControlServer_Introspect.cpp")
    with open(path, encoding="utf-8") as fh:
        text = fh.read()

    start = text.find('if (cmd == "help")')
    if start < 0:
        raise SystemExit("could not find the help block in " + path)
    end = text.find("return reply (b, envelope);", start)
    block = text[start:end]

    found = re.findall(r'\{"cmd",\s*"([^"]+)"\}', block)
    if not found:
        raise SystemExit("the help block parsed to zero commands - has its shape changed?")
    return found


def wire_commands_live() -> list[str]:
    """The same list, from a running instance this time."""
    sys.path.insert(0, HERE)
    import errasynth_client as osx

    client = osx.connect()
    answer = client.call(cmd="help")
    return [entry["cmd"] for entry in answer["commands"]]


def load_modules():
    """Import the two tools modules without assuming the cwd."""
    def load(name, filename):
        spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, filename))
        module = importlib.util.module_from_spec(spec)
        sys.modules[name] = module        # errasynth.py imports it back by name
        spec.loader.exec_module(module)
        return module

    sys.path.insert(0, HERE)
    mcp = load("errasynth_mcp", "errasynth_mcp.py")
    cli = load("errasynth", "errasynth.py")
    return mcp, cli


def cli_subcommands(module) -> list[str]:
    parser = module.build_parser()
    for action in parser._actions:
        if isinstance(action, argparse._SubParsersAction):
            return sorted(action.choices)
    raise SystemExit("errasynth.py has no subcommands - build_parser() changed shape")


def split_aliases(name: str) -> list[str]:
    """'hello|info' -> ['hello', 'info'], so each half can be matched."""
    return [part.strip() for part in name.split("|") if part.strip()]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--live", action="store_true",
                    help="also ask a running instance for its help table, and check "
                         "that it matches the source")
    args = ap.parse_args()

    wire = wire_commands_from_source()
    dispatcher = dispatcher_commands_from_source()
    mcp, cli = load_modules()
    tools = [t["name"] for t in mcp.TOOLS]
    subs = cli_subcommands(cli)

    problems = []
    notes = []

    # 0. every implemented command is declared in help (or is internal)
    declared = {part for command in wire for part in split_aliases(command)}
    for command in dispatcher:
        if command not in declared and command not in INTERNAL:
            problems.append(
                "the dispatcher answers %r but the help table does not name it: add it "
                "to the help table (that is what every agent reads), or to INTERNAL with "
                "a reason" % command)

    if args.live:
        try:
            live = wire_commands_live()
        except Exception as e:                      # noqa: BLE001
            problems.append("--live was given but no instance answered: %s" % e)
            live = []
        missing = [c for c in wire if c not in live]
        extra = [c for c in live if c not in wire]
        if missing or extra:
            problems.append(
                "the running instance's help does not match the source: missing %s, extra %s"
                % (missing, extra))
        else:
            notes.append("live help matches the source (%d commands)" % len(live))

    # 1. every wire command accounted for
    for command in wire:
        parts = split_aliases(command)
        hit = [key for key in COVERAGE
               if set(split_aliases(key)) & set(parts)]
        if hit:
            continue
        if command in NOT_EXPOSED or any(p in NOT_EXPOSED for p in parts):
            continue
        problems.append(
            "wire command %r is on no surface: add it to COVERAGE (with the MCP tool "
            "and CLI subcommand that expose it) or to NOT_EXPOSED (with a reason)"
            % command)

    # 2. every name COVERAGE mentions exists
    for command, (mapped_tools, mapped_subs) in COVERAGE.items():
        parts = split_aliases(command)
        if not any(p in c or c in p for c in wire for p in parts):
            problems.append("COVERAGE names %r, which the help table does not have"
                            % command)
        for tool in mapped_tools:
            if tool not in tools:
                problems.append("COVERAGE maps %r to MCP tool %r, which does not exist"
                                % (command, tool))
        for sub in mapped_subs:
            if sub not in subs:
                problems.append("COVERAGE maps %r to CLI subcommand %r, which does not exist"
                                % (command, sub))

    # 3. no orphans on either side
    mapped_tools = {t for tools_, _ in COVERAGE.values() for t in tools_}
    mapped_subs = {s for _, subs_ in COVERAGE.values() for s in subs_}

    for tool in tools:
        if tool not in mapped_tools and tool not in MCP_ONLY:
            problems.append(
                "MCP tool %r is mapped to no wire command: add it to COVERAGE, or to "
                "MCP_ONLY with a reason" % tool)
    for sub in subs:
        if sub not in mapped_subs and sub not in CLI_ONLY:
            problems.append(
                "CLI subcommand %r is mapped to no wire command: add it to COVERAGE, "
                "or to CLI_ONLY with a reason" % sub)

    # 4. a name declared in *_ONLY must actually exist (the reverse direction)
    for name in MCP_ONLY:
        if name not in tools:
            problems.append("MCP_ONLY names %r, which MCP does not expose" % name)
    for name in CLI_ONLY:
        if name not in subs:
            problems.append("CLI_ONLY names %r, which the CLI does not have" % name)
    for name in INTERNAL:
        if name not in dispatcher:
            problems.append("INTERNAL names %r, which no handler answers" % name)

    print("dispatcher %d commands   wire %d declared   MCP %d tools   CLI %d subcommands"
          % (len(dispatcher), len(wire), len(tools), len(subs)))
    for note in notes:
        print("  note: " + note)

    if problems:
        print("\n%d problem(s):" % len(problems))
        for p in problems:
            print("  - " + p)
        return 1

    print("the three surfaces agree")
    return 0


if __name__ == "__main__":
    sys.exit(main())
