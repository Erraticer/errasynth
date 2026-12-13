"""Tiny client for ErraSynth's built-in control port.

No third-party dependencies - stdlib only, so an agent can just run it.

The synth listens on 127.0.0.1 and speaks one JSON object per line. Each running
instance drops a discovery file in

    %APPDATA%/ErraSynth/instances/<pid>.json           (Windows - note: Roaming,
    ~/Library/ErraSynth/instances                       not Local, because that is
    $XDG_CONFIG_HOME/ErraSynth/instances                what JUCE calls
                                                        userApplicationDataDirectory)

containing its pid and port, so we never have to guess or scan. Several locations
are checked, so moving that folder would not break discovery.

    import errasynth_client as osx
    with osx.connect() as synth:            # first live instance
        synth.set("filter_1_cutoff", 60)
        print(synth.get("filter_1_cutoff"))
"""

from __future__ import annotations

import json
import os
import socket
import sys
import time

DEFAULT_PORT = 9765
CONNECT_TIMEOUT = 2.0
READ_TIMEOUT = 20.0
# `generate` waits on an external service for up to five minutes (the server
# gives up at 320 s), so it needs a far longer read window than ordinary calls.
GENERATE_TIMEOUT = 330.0

# Discovery only ever talks to loopback, and it may have to rule out a port that
# answers nothing at all. 2.0s is right for a deliberate call to an instance we
# already believe in; it is far too long to spend per candidate port while
# looking for one, so discovery probes use this instead.
PROBE_TIMEOUT = 0.25


class ErraSynthError(RuntimeError):
    pass


class NotFound(ErraSynthError):
    pass


def _home() -> str:
    return os.path.expanduser("~")


def instance_dirs() -> list[str]:
    """Every place an instance card could be, most likely first.

    The first entry is where the plugin actually writes; the rest are cheap
    fallbacks in case that ever changes.
    """
    if sys.platform == "win32":
        roaming = os.environ.get("APPDATA") or os.path.join(_home(), "AppData", "Roaming")
        local = os.environ.get("LOCALAPPDATA") or os.path.join(_home(), "AppData", "Local")
        roots = [os.path.join(roaming, "ErraSynth"),
                 os.path.join(local, "ErraSynth")]
    elif sys.platform == "darwin":
        roots = [os.path.join(_home(), "Library", "ErraSynth"),
                 os.path.join(_home(), "Library", "Application Support", "ErraSynth")]
    else:
        cfg = os.environ.get("XDG_CONFIG_HOME") or os.path.join(_home(), ".config")
        roots = [os.path.join(cfg, "ErraSynth")]
    return [os.path.join(r, "instances") for r in roots]


def instance_dir() -> str:
    """The primary location (what we report to the user in messages)."""
    return instance_dirs()[0]


def _talk(port: int, request: dict, timeout: float = CONNECT_TIMEOUT,
          connect_timeout: float | None = None) -> dict:
    """One request, one response. Raises on any transport problem.

    `timeout` is the read window, not just the connect window: every command
    that matters here is answered on the same connection, and the slow ones
    (`generate` waits on a remote service) need a longer one than the rest.

    `connect_timeout` overrides just the connect window. It matters because a
    port can be in a state where the SYN is dropped rather than refused - a
    firewall rule, or a listener that died without the stack releasing the
    endpoint - and then every connect costs the full timeout instead of failing
    instantly. Discovery passes a short one so that ruling out such a port is
    cheap.
    """
    payload = (json.dumps(request) + "\n").encode("utf-8")
    with socket.create_connection(
            ("127.0.0.1", port),
            timeout=CONNECT_TIMEOUT if connect_timeout is None else connect_timeout) as sock:
        sock.settimeout(timeout)
        sock.sendall(payload)
        buf = b""
        while b"\n" not in buf:
            chunk = sock.recv(65536)
            if not chunk:
                break
            buf += chunk
    if not buf:
        raise ErraSynthError("no reply from port %d" % port)
    return json.loads(buf.split(b"\n", 1)[0].decode("utf-8"))


class Instance:
    def __init__(self, pid: int, port: int, info: dict | None = None):
        self.pid = pid
        self.port = port
        self.info = info or {}

    def __repr__(self):
        preset = self.info.get("preset", "?")
        return "Instance(pid=%s, port=%s, preset=%r)" % (self.pid, self.port, preset)

    @property
    def label(self) -> str:
        return "pid %s  port %s  preset %s" % (self.pid, self.port, self.info.get("preset", "?"))


def discover(clean_stale: bool = False) -> list[Instance]:
    """Every live instance, newest discovery file first.

    A card left behind by an instance that was killed rather than closed is skipped
    (and deleted when clean_stale is set).
    """
    found: list[Instance] = []
    seen_ports: set[int] = set()

    for d in instance_dirs():
        if not os.path.isdir(d):
            continue

        for name in sorted(os.listdir(d)):
            if not name.endswith(".json"):
                continue
            path = os.path.join(d, name)
            try:
                with open(path, "r", encoding="utf-8") as fh:
                    meta = json.load(fh)
                port = int(meta["port"])
                card_pid = int(meta.get("pid", 0))
            except Exception:
                continue

            if port in seen_ports:
                continue
            # Claim the port BEFORE probing it, so that N cards pointing at the
            # same port cost one probe and not N. They usually do all point at
            # the same port: the allocator starts every instance at 9765, so a
            # folder that has accumulated stale cards is mostly duplicates of a
            # handful of ports, and probing one port per card made discovery
            # scale with folder size instead of with live instances.
            seen_ports.add(port)

            try:
                info = _talk(port, {"cmd": "hello"},
                             timeout=PROBE_TIMEOUT, connect_timeout=PROBE_TIMEOUT)
            except Exception:
                # the instance is gone but left its card behind
                if clean_stale:
                    try:
                        os.remove(path)
                    except OSError:
                        pass
                continue

            # trust the pid the instance reports over the one on the card: a stale
            # card can point at a port a newer instance has since taken over
            pid = int(info.get("pid", card_pid))
            found.append(Instance(pid, port, info))

    found.sort(key=lambda i: i.pid, reverse=True)
    return found


def stale_cards() -> list[str]:
    """Discovery files whose instance no longer answers - left by a hard kill."""
    live_ports = {i.port for i in discover()}
    stale: list[str] = []
    for d in instance_dirs():
        if not os.path.isdir(d):
            continue
        for name in sorted(os.listdir(d)):
            if not name.endswith(".json"):
                continue
            path = os.path.join(d, name)
            try:
                with open(path, "r", encoding="utf-8") as fh:
                    if int(json.load(fh)["port"]) in live_ports:
                        continue
            except Exception:
                pass
            stale.append(path)
    return stale


def _read_card(pid: int) -> Instance | None:
    """Read `instances/<pid>.json` directly, without scanning the folder.

    A pid is enough to name the file, so a caller that already knows it should
    never pay for discovery: `discover()` has to TCP-probe every distinct port it
    finds to tell a live card from a stale one, which is O(#cards) - and O(2s per
    unreachable port) whenever the allocator's range contains a port that drops
    SYNs instead of refusing them. Probing here is a single extra round trip
    against an instance we have already been told about, and it is what keeps a
    recycled pid from silently pointing at somebody else's instance.
    """
    for d in instance_dirs():
        path = os.path.join(d, "%d.json" % pid)
        if not os.path.exists(path):
            continue
        try:
            with open(path, "r", encoding="utf-8") as fh:
                meta = json.load(fh)
            port = int(meta["port"])
        except Exception:
            continue
        try:
            info = _talk(port, {"cmd": "hello"},
                         timeout=PROBE_TIMEOUT, connect_timeout=PROBE_TIMEOUT)
        except Exception:
            continue
        return Instance(int(info.get("pid", pid)), port, info)
    return None


def connect(port: int | None = None, pid: int | None = None, index: int = 0) -> "Client":
    """Connect to one instance. Explicit port wins, then pid, then the newest."""
    if port is None and pid is None:
        live = discover()
        if not live:
            raise NotFound(
                "no running ErraSynth instance found (looked in %s)" % instance_dir()
            )
        if index >= len(live):
            raise NotFound("only %d instance(s) running" % len(live))
        port = live[index].port
    elif port is None:
        inst = _read_card(pid)
        if inst is None:
            raise NotFound("no running instance with pid %s" % pid)
        port = inst.port
    return Client(port)


class Client:
    def __init__(self, port: int = DEFAULT_PORT):
        self.port = port

    # ---- plumbing ----
    def call(self, **request) -> dict:
        reply = _talk(self.port, request, timeout=READ_TIMEOUT)
        if not reply.get("ok", False):
            raise ErraSynthError(reply.get("error", "command failed"))
        return reply

    def raw(self, request: dict, timeout: float | None = None) -> dict:
        """Send a request verbatim.

        `timeout` overrides the read window. It exists for the commands that
        are slow on purpose: `generate` calls an external sound-generation
        service and legitimately takes ten to fifteen seconds, which is longer
        than the default read window, so a caller that does not extend it gets
        a timeout on a call that was working fine.
        """
        return _talk(self.port, request,
                     timeout=READ_TIMEOUT if timeout is None else timeout)

    def close(self):
        pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # ---- convenience ----
    def hello(self) -> dict:
        return self.call(cmd="hello")

    def schema(self, prefix: str | None = None) -> list[dict]:
        req = {"cmd": "list"}
        if prefix:
            req["prefix"] = prefix
        return self.call(**req)["params"]

    def get(self, name: str) -> float:
        return self.call(cmd="get", name=name)["value"]

    def get_many(self, names: list[str]) -> dict:
        return self.call(cmd="get", names=names)["values"]

    def set(self, name: str, value) -> float:
        return self.call(cmd="set", name=name, value=value)["value"]

    def set_label(self, name: str, label: str) -> float:
        return self.call(cmd="set", name=name, label=label)["value"]

    def set_many(self, values: dict) -> dict:
        return self.call(cmd="setMany", values=values)["applied"]

    def reset(self, name: str | None = None, prefix: str | None = None) -> int:
        req = {"cmd": "reset"}
        if name:
            req["name"] = name
        if prefix:
            req["prefix"] = prefix
        return self.call(**req)["reset"]

    def preset(self) -> str:
        return self.call(cmd="preset")["preset"]

    def settings(self, **values) -> dict:
        """Read, and optionally write, the editor preferences.

        They live in %APPDATA%/ErraSynth/settings.json and are shared with the
        editor, so a script can configure the same switch a user clicks.
        """
        return self.call(cmd="settings", **values)

    def skin(self, action: str = "list", **rest) -> dict:
        """The editor's 59 colour slots and the shape block.

        list     every slot's name, group and current colour, plus the skins this
                 build can wear, the current shape and the shape keys with ranges
        get      the same values for names you already have (plus the shape)
        set      one slot; setMany writes a map with a single apply
        reset    the stock table
        save     write the table out as a .erratheme and wear it
        load     wear an existing skin (the SKIN menu's pick)
        style    the shape block alone: shape / radius / shadow / depth /
                 lightBias / light / dark, and the keys it accepts
        setStyle write any of those seven, live

        Colours are '#aarrggbb', '#rrggbb', [r, g, b] or 0xAARRGGBB. Writes are
        live and are not written to disk unless action='save' - the plugin's
        undo button takes them back, which is why this is safe to try.

        The shape half is what makes a dark skin possible: with the stock
        ``light`` of #ffffff, a dark page keeps a white highlight on every raised
        edge. ``setStyle`` with shape='flat' and a dark ``light`` is the other half
        of that change. ``font`` is reported but read only.

        Section overrides are read only, and they are why a write can land with no
        visible effect: a skin may pin a slot to one region, ``list`` names those in
        ``sectionsInUse`` / ``sections`` / each slot's ``overriddenIn``, and the
        write replies say which of the slots you just wrote were pinned
        (``shadowed``, and ``pinned`` for the shape keys).
        """
        return self.call(cmd="skin", action=action, **rest)

    def import_preset(self, path: str) -> dict:
        return self.call(cmd="import", path=path)

    def save_preset(self, path: str, overwrite: bool = False,
                    note: str | None = None, style: str | None = None,
                    author: str | None = None) -> dict:
        """Write the live state to a file; the extension picks the format.

        An existing file is refused unless `overwrite` is True - the refusal
        names the file so a second, deliberate call can succeed. `note` and
        `style` survive only in .errasynth/.vital (.fxp has no room for them).
        """
        request: dict = {"cmd": "save", "path": path}
        if overwrite:
            request["overwrite"] = True
        if note is not None:
            request["note"] = note
        if style is not None:
            request["style"] = style
        if author is not None:
            request["author"] = author
        return self.call(**request)

    def undo(self, action: str = "undo") -> dict:
        """Walk the editor's undo stack: action = undo | redo | info.

        'info' reports canUndo/canRedo/depth/position without moving the cursor.
        """
        cmd = {"info": "undoInfo"}.get(action, action)
        if cmd not in ("undo", "redo", "undoInfo"):
            raise ErraSynthError("undo action must be undo | redo | info")
        return self.call(cmd=cmd)

    def readout(self, name: str) -> dict:
        """Why a driven control reads differently from its slider position."""
        return self.call(cmd="readout", name=name)

    def page(self, name: str, snapshot: str | None = None,
             file: str | None = None) -> dict:
        """Bring an editor tab to the front, optionally render it or hand it a file."""
        request: dict = {"cmd": "page", "name": name}
        if snapshot:
            request["snapshot"] = snapshot
        if file:
            request["file"] = file
        return self.call(**request)

    def generate(self, prompt: str, seconds: float | None = None,
                 name: str | None = None, path: str | None = None,
                 endpoint: str | None = None, model: str | None = None,
                 key: str | None = None, protocol: str | None = None,
                 timeout: float = GENERATE_TIMEOUT) -> dict:
        """Ask the sound-generation service for a clip and load it into the sampler.

        This is the one slow command in the server: it suspends audio while it
        renders and may take minutes, so it uses `raw` with a long read window
        instead of `call`'s 20 s one. On failure the reply still carries the
        service's httpStatus / error rather than a collapsed string - that is
        the whole point of `raw` here.

        `endpoint` / `model` / `key` / `protocol` override the AI page's saved
        settings for this one call; omit them to use those settings. `seconds`
        is clamped to the configured cap by the server, which reports the clamp.
        """
        request: dict = {"cmd": "generate", "prompt": prompt}
        if seconds is not None:
            request["seconds"] = seconds
        if name:
            request["name"] = name
        if path:
            request["path"] = path
        if endpoint:
            request["endpoint"] = endpoint
        if model:
            request["model"] = model
        if key:
            request["key"] = key
        if protocol:
            request["protocol"] = protocol
        return self.raw(request, timeout=timeout)

    def diagnostics(self, action: str = "plan", save_to: str | None = None,
                    options: dict | None = None) -> dict:
        """The SETTINGS page's SAVE BUNDLE, reachable without a hand to click it.

        action="plan" lists every entry a bundle would carry and writes nothing -
        not even the log rotation, which comes back as a number instead of being
        done.  action="collect" writes the zip to `save_to`, which may be a
        folder or a file name (a folder gets
        ErraSynth-diagnostics-<commit>-<stamp>.zip inside it).  action="open"
        reveals the log folder.

        `options` is the checkbox panel by another name: logsPerFamily,
        includeImportTrace, includeSettings, redactSecrets, includeInstanceCards
        and importTraceTailKb.  The defaults are the ones the UI ships with -
        redaction on, ten traces per family, nothing else.

        The list a plan returns and the archive a collect writes both come from
        the same collector inside the plugin, so they cannot describe different
        bundles.
        """
        request: dict = {"cmd": "diagnostics", "action": action}
        if save_to:
            request["saveTo"] = save_to
        if options:
            request["options"] = options
        return self.call(**request)

    def analyze(self, path: str | None = None, seconds: float = 2.0, note: int = 60,
                velocity: float = 0.8) -> dict:
        """Offline-render the loaded preset and return its acoustic fingerprint.

        Keys: rmsDb, peakDb, crest, zcr, attackMs, centroidHz, bandwidthHz,
        bandsDb (8 log bands) and fingerprint (a short id of all of them).
        Also midRms, sideRms, sideRmsDb, sideToMidDb and correlation.  The level
        figures come from the channels averaged, on purpose, so that a wide patch
        does not read as louder than the same patch in mono - which means they
        cannot see stereo at all.  The mid/side pair is what moves when a width,
        spread or stereo-shifting control does something.
        `path` imports first, so one call covers "load this and tell me what it
        sounds like".  Level plus spectral shape separates the failures the
        parameter dump cannot see: right level + wrong shape means the wavetable
        did not load, right shape + wrong level means the master trim is off.
        """
        request = {"cmd": "analyze", "seconds": seconds, "note": note, "velocity": velocity}
        if path:
            request["path"] = path
        return self.call(**request)

    def note_on(self, note: int, velocity: float = 0.8, channel: int = 1) -> dict:
        return self.call(cmd="note", action="on", note=note, velocity=velocity, channel=channel)

    def note_off(self, note: int, channel: int = 1) -> dict:
        return self.call(cmd="note", action="off", note=note, channel=channel)

    def all_notes_off(self) -> dict:
        return self.call(cmd="note", action="allOff")

    # ---- the piano roll's pattern ----
    #  The notes the internal sequencer plays. `get` also returns `data`, the
    #  serialised form the host's state blob carries, so a caller can keep it and
    #  hand it back to pattern_load() - which is the round trip, not a copy of it.
    def pattern_get(self) -> dict:
        """{ppq, lengthTicks, lengthSteps, swing, count, units:"ticks",
            notes:[{start,pitch,velocity,length}], data}

        Positions and lengths are in ticks, 96 to the quarter note - so 24 to a
        sixteenth-note step. `data` is the serialised form the plugin stores.
        """
        return self.call(cmd="pattern", action="get")

    def pattern_set(self, notes=None, length: int | None = None,
                    swing: float | None = None, units: str = "steps") -> dict:
        """Replace the whole pattern.

        `units` picks what the numbers mean: "steps" (the default - a step is a
        sixteenth, what a person means by "step 4") or "ticks" (96 to the
        quarter note, which is what pattern_get() returns, so its output can be
        fed straight back). Inside a note object the names carry their own unit
        as well: `step`/`steps` are always steps, `start`/`length` follow
        `units`, and `start` wins over `step`.

        A note may be {"start","pitch","velocity","length"} or
        [start, pitch, velocity, length]. Fields out of range are clamped, and a
        note past the (clamped) pattern length is dropped - the plugin is the
        one that decides, not the caller.
        """
        request: dict = {"cmd": "pattern", "action": "set", "units": units}
        if notes is not None:
            request["notes"] = notes
        if length is not None:
            request["length"] = length
        if swing is not None:
            request["swing"] = swing
        return self.call(**request)

    def pattern_clear(self) -> dict:
        """Remove every note (and silence anything still ringing)."""
        return self.call(cmd="pattern", action="clear")

    def pattern_load(self, data: str) -> dict:
        """Replace the pattern from the serialised form pattern_get() returns."""
        return self.call(cmd="pattern", action="load", data=data)

    def pattern_export(self) -> dict:
        """Write one pass of the pattern as a .mid under MIDI\\.

        Returns {"file", "bytes"}. This is the only way a plugin can get notes
        onto a host's timeline: no plugin format lets us write into a host's own
        piano roll, so the file is something the user drags in.
        """
        return self.call(cmd="pattern", action="export")

    def mod_sources(self) -> list[str]:
        return self.call(cmd="mod", action="sources")["sources"]

    def mod_destinations(self) -> dict:
        reply = self.call(cmd="mod", action="destinations")
        return {"mono": reply["mono"], "poly": reply["poly"]}

    def mod_list(self) -> list[dict]:
        return self.call(cmd="mod", action="list")["connections"]

    def mod_connect(self, source: str, destination: str, amount: float | None = None,
                    bipolar: bool | None = None, stereo: bool | None = None) -> dict:
        req = {"cmd": "mod", "action": "connect", "source": source, "destination": destination}
        if amount is not None:
            req["amount"] = amount
        if bipolar is not None:
            req["bipolar"] = bipolar
        if stereo is not None:
            req["stereo"] = stereo
        return self.call(**req)

    def mod_set(self, source: str, destination: str, **fields) -> dict:
        return self.call(cmd="mod", action="set", source=source, destination=destination, **fields)

    def mod_disconnect(self, source: str, destination: str) -> dict:
        return self.call(cmd="mod", action="disconnect", source=source, destination=destination)

    # ---- push ----
    def watch(self, seconds: float | None = None, hz: float = 30.0, prefix: str | None = None):
        """Yield {'event': 'changed', ...} dicts as controls move."""
        request = {"cmd": "watch", "on": True, "hz": hz}
        if prefix:
            request["prefix"] = prefix

        sock = socket.create_connection(("127.0.0.1", self.port), timeout=CONNECT_TIMEOUT)
        sock.settimeout(0.5)
        sock.sendall((json.dumps(request) + "\n").encode("utf-8"))

        deadline = None if seconds is None else time.time() + seconds
        buf = b""
        try:
            while deadline is None or time.time() < deadline:
                try:
                    chunk = sock.recv(65536)
                except socket.timeout:
                    continue
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    if line.strip():
                        yield json.loads(line.decode("utf-8"))
        finally:
            sock.close()
