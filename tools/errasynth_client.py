"""Tiny client for ErraSynth's built-in control port.

No third-party dependencies - stdlib only, so an agent can just run it.

The synth listens on 127.0.0.1 and speaks one JSON object per line. Each running
instance drops a discovery file in

    %APPDATA%/ErraSynth/instances                      (Windows - note: Roaming,
    ~/Library/ErraSynth/instances                       not Local, because that is
    $XDG_CONFIG_HOME/ErraSynth/instances                what JUCE calls
                                                        userApplicationDataDirectory)

containing its pid, port and token. Hosted instances use one file per instance
even when sharing a PID. The client never has to guess or scan. Several
locations are checked, so moving that folder would not break discovery. The
token is what the port demands before it answers anything (see ControlServer.h);
this module reads it out of the card for you, which is why no call site here
takes one.

    import errasynth_client as osx
    with osx.connect() as synth:            # first live instance
        synth.set("filter_1_cutoff", 60)
        print(synth.get("filter_1_cutoff"))
"""

from __future__ import annotations

import base64
import array
import json
import os
import re
import socket
import sys
import tempfile
import time
import wave
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from contextvars import ContextVar

DEFAULT_PORT = 9765
CONNECT_TIMEOUT = 2.0
READ_TIMEOUT = 20.0
# `generate` waits on an external service for up to five minutes (the server
# gives up at 320 s), so it needs a far longer read window than ordinary calls.
GENERATE_TIMEOUT = 330.0

# Transcription decodes a whole file before answering: 30 s of audio costs about
# 0.2 s, but a three-minute one is a different order, so it cannot share the 20 s
# ordinary window either.
TRANSCRIBE_TIMEOUT = 300.0

# The wire protocol this client understands. The server sends its own number in
# `hello`, and nothing used to read it, so a plugin that grew a protocol 2 would
# have been driven with protocol 1 assumptions - silently, and wrongly: a
# request that means one thing to the client and another to the server cannot be
# detected from a well-formed reply. A higher number is refused rather than
# guessed at; a missing one is accepted, because a build that predates the field
# is exactly what an older client already knows how to talk to.
PROTOCOL_VERSION = 1
WIRE_PREFIX_LIMIT = 8
BRIDGE_PREFIX_LIMIT = 16

# Discovery only ever talks to loopback, and it may have to rule out a port that
# answers nothing at all. 2.0s is right for a deliberate call to an instance we
# already believe in; it is far too long to spend per candidate port while
# looking for one, so discovery probes use this instead.
PROBE_TIMEOUT = 0.25

# Probing candidate ports one after another made discovery scale with the number
# of ports the instance folder still remembers: 60 dead ports at 0.25s each is a
# 15-second stall on the very first tool call. They are independent loopback
# connects, so they go out together instead.
MAX_DISCOVERY_THREADS = 16

# Even an explicitly refused connection may belong to a starting instance.
# Age alone never establishes that a registration is obsolete.
STARTUP_GRACE_SECONDS = 60.0


class ErraSynthError(RuntimeError):
    """A failure the caller is expected to handle, with a stable code.

    `code` is the machine-readable half of the message. An agent has to tell
    "there is no instance running" (start one) from "that control name does not
    exist" (list the controls) from "the generation service refused" (stop
    retrying) - and a sentence in English is not something a program can branch
    on. The codes are what an MCP client sees as `[CODE] message`; they are part
    of the interface, so they stay the same when the wording changes.
    """

    #: Codes this module can raise on its own. The plugin can also send its own
    #: in the reply (`{"ok":false,"code":"..."}`); whatever it sends wins, so
    #: this list can grow on the C++ side without a client change.
    CODES = ("NO_INSTANCE", "UNREACHABLE", "TIMEOUT", "PROTOCOL",
             "UNKNOWN_CONTROL", "UNKNOWN_COMMAND", "BAD_ARGUMENT",
             "NOT_FOUND", "ALREADY_EXISTS", "SERVICE_REFUSED", "COMMAND_FAILED",
             "UNAUTHORIZED", "PATH_REFUSED", "TOO_MANY_CLIENTS",
             "AMBIGUOUS_INSTANCE", "STALE_INSTANCE")

    def __init__(self, message, code: str | None = None):
        super().__init__(message)
        self.code = code or "COMMAND_FAILED"

    def as_dict(self):
        return {"ok": False, "code": self.code, "error": str(self), **getattr(self, "details", {})}

    def as_text(self) -> str:
        return "[%s] %s" % (self.code, self)


class NotFound(ErraSynthError):
    """No live instance, or not the one that was asked for."""

    def __init__(self, message, code: str = "NO_INSTANCE"):
        super().__init__(message, code)


# The plugin words its refusals for a human, so the code is derived from the
# sentence it already sends. Deliberately a small, explicit table rather than
# fuzzy matching: a wrong code is worse than COMMAND_FAILED, because an agent
# will act on it. Each entry is a phrase the C++ side actually writes (see
# ControlServer::fail and its callers).
_CODE_HINTS = (
    ("instance changed", "STALE_INSTANCE"),
    ("unknown control", "UNKNOWN_CONTROL"),
    ("unknown cmd", "UNKNOWN_COMMAND"),
    #  The plugin words this family several ways - "no such file", "no such
    #  wavetable", "no such preset", "no such folder in library". One prefix
    #  covers them all, and a new one added on the C++ side does not have to be
    #  taught to this table before it reads as NOT_FOUND.
    ("no such ", "NOT_FOUND"),
    ("has no folder", "NOT_FOUND"),
    ("already exists", "ALREADY_EXISTS"),
    ("missing '", "BAD_ARGUMENT"),
    ("needs '", "BAD_ARGUMENT"),
    ("expected ", "BAD_ARGUMENT"),
    ("unknown action", "BAD_ARGUMENT"),
    #  The plugin answers and closes when all its connection slots are taken;
    #  worth a code of its own because the fix is on the caller's side (close a
    #  connection), not a retry later.
    ("too many clients", "TOO_MANY_CLIENTS"),
    #  Only reached when the plugin sends the sentence without its code, which
    #  it does not do any more - kept so an older instance still reads right.
    ("needs its token", "UNAUTHORIZED"),
    #  `generate`'s endpoint rule: a request-supplied address may only name this
    #  network, and only http/https is reachable at all. Before "refusing to
    #  write", which is the other refusal family.
    ("refusing to send a request", "ENDPOINT_REFUSED"),
    ("refusing to write", "PATH_REFUSED"),
)


def classify(message: str) -> str:
    """Best guess at a code for a reply that did not carry one."""
    lowered = (message or "").lower()
    for phrase, code in _CODE_HINTS:
        if phrase in lowered:
            return code
    return "COMMAND_FAILED"


def _home() -> str:
    return os.path.expanduser("~")


def _roaming_root() -> str:
    return os.environ.get("APPDATA") or os.path.join(_home(), "AppData", "Roaming")


def registration_root_mismatch() -> bool:
    """Compare the current process's shell folder and environment, never search other profiles."""
    if sys.platform != "win32":
        return False
    try:
        import ctypes
        shell = ctypes.create_unicode_buffer(32768)
        # Same CSIDL_APPDATA lookup as JUCE, without creating a directory.
        if ctypes.windll.shell32.SHGetSpecialFolderPathW(None, shell, 26, False) and shell.value:
            def key(value):
                return os.path.normcase(os.path.normpath(value))
            return key(shell.value) != key(_roaming_root())
    except (AttributeError, ImportError, OSError, ValueError):
        pass  # Optional diagnostic. A failed lookup cannot establish a mismatch.
    return False


def instance_dirs() -> list[str]:
    """Every place an instance card could be, most likely first.

    The first entry is where the plugin actually writes; the rest are cheap
    fallbacks in case that ever changes.
    """
    if sys.platform == "win32":
        roaming = _roaming_root()
        local = os.environ.get("LOCALAPPDATA") or os.path.join(_home(), "AppData", "Local")
        roots = [os.path.join(roaming, "ErraSynth"),
                 os.path.join(local, "ErraSynth")]
    elif sys.platform == "darwin":
        roots = [os.path.join(_home(), "Library", "ErraSynth"),
                 os.path.join(_home(), "Library", "Application Support", "ErraSynth")]
    else:
        cfg = os.environ.get("XDG_CONFIG_HOME", "")
        if not os.path.isabs(cfg) or not os.path.normpath(cfg).strip("/"):
            cfg = os.path.join(_home(), ".config")
        roots = [os.path.join(cfg, "ErraSynth")]
    return [os.path.join(r, "instances") for r in roots]


def instance_dir() -> str:
    """The primary location (what we report to the user in messages)."""
    return instance_dirs()[0]


#: port -> token, filled the first time a port is spoken to. Only `_talk` uses
#: it, and only for callers that did not bring a token of their own (the small
#: probe scripts in this folder). A Client does its own lookup and its own
#: refresh, because it may outlive an instance restart.
_TOKEN_CACHE: dict[int, str] = {}


# The introductory patch is a sequence of optional reads. Share one deadline
# across that sequence, never across MCP workers or later, deliberate calls.
_read_deadline = ContextVar("errasynth_read_deadline", default=None)


@contextmanager
def initial_read_window(seconds: float):
    deadline = time.monotonic() + seconds
    prior = _read_deadline.get()
    marker = _read_deadline.set(deadline if prior is None else min(prior, deadline))
    try:
        yield
    finally:
        _read_deadline.reset(marker)


def _talk(port: int, request: dict, timeout: float = CONNECT_TIMEOUT,
          connect_timeout: float | None = None, token: str | None = None) -> dict:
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

    `token` is the credential the port was started with. Omitting it means "look
    it up in the discovery cards and remember it", which is what a one-off probe
    wants; a caller that already holds one passes it and skips the file read.
    """
    if token is None and "token" not in request:
        if port not in _TOKEN_CACHE:
            _TOKEN_CACHE[port] = token_for_port(port)
        token = _TOKEN_CACHE[port]

    if token and "token" not in request:
        request = dict(request, token=token)

    payload = (json.dumps(request) + "\n").encode("utf-8")
    deadline = _read_deadline.get()
    started = time.monotonic()
    def remaining(limit):
        if deadline is None:
            return limit
        left = deadline - time.monotonic()
        if left <= 0:
            raise ErraSynthError("Initial read window elapsed", "TIMEOUT")
        return min(left, limit)

    phase = "connection"
    try:
        with socket.create_connection(
                ("127.0.0.1", port),
                timeout=remaining(CONNECT_TIMEOUT if connect_timeout is None else connect_timeout)) as sock:
            phase = "request"
            sock.settimeout(remaining(timeout))
            sock.sendall(payload)
            phase = "reply"
            buf = b""
            while b"\n" not in buf:
                if deadline is not None:
                    sock.settimeout(remaining(timeout))
                chunk = sock.recv(65536)
                if not chunk:
                    break
                buf += chunk
    except (ConnectionRefusedError, ConnectionResetError) as e:
        # Nothing is listening: the instance exited and its port went with it.
        raise ErraSynthError("port %d is not accepting connections (%s)" % (port, e),
                             "UNREACHABLE") from e
    except (socket.timeout, TimeoutError) as e:
        error = ErraSynthError(
            "port %d timed out during %s after %.2fs"
            % (port, phase, time.monotonic() - started), "TIMEOUT")
        error.phase = phase
        raise error from e
    except OSError as e:
        raise ErraSynthError("cannot reach port %d: %s" % (port, e), "UNREACHABLE") from e

    if not buf:
        raise ErraSynthError("port %d closed the connection without a reply" % port,
                             "UNREACHABLE")
    try:
        return json.loads(buf.split(b"\n", 1)[0].decode("utf-8"))
    except (ValueError, UnicodeDecodeError) as e:
        # Something answered but not in our protocol - usually another app that
        # took the port after our instance died.
        raise ErraSynthError("port %d answered with something that is not JSON (%s)"
                             % (port, e), "PROTOCOL") from e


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


def _probe_failure(exc) -> str:
    if isinstance(exc.__cause__, ConnectionRefusedError):
        return "connectionRefused"
    if isinstance(exc, ErraSynthError):
        if exc.code == "TIMEOUT":
            return {"connection": "connectTimeout", "request": "sendTimeout",
                    "reply": "replyTimeout"}.get(getattr(exc, "phase", None), "timeout")
        if exc.code == "PROTOCOL":
            return "invalidReply"
        if exc.code == "UNREACHABLE":
            return "unreachable"
    return "probeFailed"


def _probe(port: int, token: str = "", *, verify=False, failures=None) -> dict | None:
    """One `hello` against one port; None when nothing live answers.

    A missed probe cannot establish that the instance exited. Each worker may
    record one fixed category, never a card, exception message or reply field.

    TOO_MANY_CLIENTS remains visible as busy.
    """
    request = {"cmd": "hello"}
    if token:
        request["token"] = token
    try:
        # An empty registration may belong to a legacy build. During discovery
        # use this snapshot even then, without a cache lookup or a second scan.
        reply = _talk(port, request, timeout=PROBE_TIMEOUT, connect_timeout=PROBE_TIMEOUT,
                      token=token if failures is not None else None)
    except Exception as exc:
        if failures is not None:
            failures.append(_probe_failure(exc))
        if verify and not isinstance(exc.__cause__, ConnectionRefusedError):
            return {"unverified": True}
        return None
    if failures is not None and (
            not isinstance(reply, dict) or ("ok" not in reply and "code" not in reply)
            or type(reply.get("ok", False)) is not bool or type(reply.get("pid", 0)) is not int
            or not isinstance(reply.get("capabilities", {}), dict)
            or not isinstance(reply.get("instanceId"), (str, type(None)))):
        failures.append("invalidReply")
        return {"unverified": True} if verify else None
    if reply.get("ok"):
        return reply
    if reply.get("code") == "TOO_MANY_CLIENTS":
        return reply
    if failures is not None:
        code = reply.get("code")
        failures.append("unauthorized" if code == "UNAUTHORIZED" else
                        "staleInstance" if code == "STALE_INSTANCE" else "rejected")
    return {"unverified": True} if verify else None


def _remove_stale_card(candidate) -> int:
    """Recheck an old registration after probing. Keep changed or unrelated files."""
    port, (path, pid, stamp, token) = candidate
    try:
        name = os.path.basename(path)
        if (pid <= 0 or not 1 <= port <= 65535 or time.time() - stamp <= STARTUP_GRACE_SECONDS
                or (name != f"{pid}.json" and not name.startswith(f"{pid}-{port}-"))
                or os.path.islink(path) or os.path.getmtime(path) != stamp):
            return 0
        with open(path, encoding="utf-8") as fh:
            meta = json.load(fh)
        # Legacy registrations can lack the app field. Require a matching
        # credential in that case. Never remove arbitrary JSON by port alone.
        if (not isinstance(meta, dict) or meta.get("app", "ErraSynth") != "ErraSynth"
                or ("app" not in meta and not token)
                or type(meta.get("pid")) is not int or type(meta.get("port")) is not int
                or meta.get("pid") != pid or meta.get("port") != port
                or meta.get("token", "") != token or os.path.getmtime(path) != stamp):
            return 0
        os.remove(path)
        return 1
    except (OSError, ValueError):
        return 0


def _port_cards(*, verify=False, diagnostics=None) -> dict[int, list[tuple[str, int, float, str]]]:
    """Every port any card mentions -> [(card path, pid on card, mtime, token)].

    A card that cannot be parsed is skipped rather than fatal: instances are
    killed mid-write often enough that one truncated file must not hide the live
    instance sitting next to it.

    The token travels with the card because that is where the plugin publishes
    it: the port refuses a request that does not carry it, so a probe that only
    knew the port could no longer tell a live instance from a dead one.
    """
    by_port: dict[int, list[tuple[str, int, float, str]]] = {}
    for d in instance_dirs():
        if diagnostics is None and not os.path.isdir(d):
            continue
        try:
            names = sorted(os.listdir(d))
        except OSError as exc:
            if diagnostics is not None and not isinstance(exc, FileNotFoundError):
                diagnostics["unreadableDirs"] += 1
            if verify:
                raise selection_error("AMBIGUOUS_INSTANCE", "Cannot read all instance cards. Select a port.")
            continue
        for name in names:
            if not name.endswith(".json"):
                continue
            if diagnostics is not None:
                diagnostics["cardsSeen"] += 1
            path = os.path.join(d, name)
            try:
                mtime = os.path.getmtime(path)
                with open(path, "r", encoding="utf-8") as fh:
                    meta = json.load(fh)
                port = int(meta["port"])
                if diagnostics is not None and (type(meta["port"]) not in (int, str) or not 1 <= port <= 65535):
                    raise ValueError("Invalid discovery port")
                card_pid = int(meta.get("pid", 0))
                token = str(meta.get("token") or "")
            except Exception as exc:
                if diagnostics is not None:
                    diagnostics["unreadableCards" if isinstance(exc, OSError) else "invalidCards"] += 1
                if verify:
                    raise selection_error("AMBIGUOUS_INSTANCE", "Incomplete instance card. Retry or select a port.")
                continue
            by_port.setdefault(port, []).append((path, card_pid, mtime, token))
    return by_port


def _matching_cards(cards, pid):
    # A peer's housekeeping can touch an old card on a reused port.
    # After hello, modification time alone cannot identify the live process.
    return [card for card in cards if card[1] == pid] if pid else cards


def _current_card(cards):
    # After a clock correction a leftover on a recycled port can appear to be
    # newer than a freshly published card. Prefer a plausible timestamp. This
    # never probes more candidates, and hello still has to verify the identity.
    if len(cards) == 1:
        return cards[0]
    ceiling = time.time() + 2.0
    latest = max(cards, key=lambda card: (card[2] <= ceiling, card[2]))
    if sys.platform != "win32" or latest[1] <= 0:
        return latest
    # Two hosted identities sharing this PID and port represent successive
    # lifetimes. A heartbeat or clock change can advance the OLD modification
    # time past the new one. Windows creation time remains stable on a touch.
    def hosted(card):
        return (card[1] == latest[1]
                and re.fullmatch(rf"{card[1]}-\d+-[0-9a-f]{{32}}(?:-[0-9a-f]{{32}})?\.json",
                                 os.path.basename(card[0])))
    if not hosted(latest):
        return latest
    peers = [card for card in cards if hosted(card)]
    if len(peers) < 2:
        return latest
    try:
        def created(card):
            stats = os.stat(card[0], follow_symlinks=False)
            birth = getattr(stats, "st_birthtime_ns", stats.st_ctime_ns)
            return (birth <= ceiling * 1e9, birth, card[2] <= ceiling, card[2])
        return max(peers, key=created)
    except OSError:
        return latest  # A concurrent unload removed a file.


def token_for_port(port: int, pid: int | None = None) -> str:
    """Resolve the current local registration, scoped to hello's PID when known."""
    cards = _matching_cards(_port_cards().get(port, []), pid)
    if not cards:
        return ""
    return _current_card(cards)[3]


def discover(clean_stale: bool = False, *, verify=False, diagnostics=None) -> list[Instance]:
    """Instances in descending PID order. Never treat that order as selection.

    Pass a fresh Counter as diagnostics to summarize a read-only discovery.
    Each worker records its own result. The caller combines them after join.
    Explicit clean_stale removes only old, unchanged cards on connection refusal.

    Cards are grouped by port before anything is probed, so N cards pointing at
    one port cost one probe instead of N - the allocator starts every instance
    at 9765, so a folder that has accumulated stale cards is mostly duplicates
    of a handful of ports. The surviving ports are then probed concurrently:
    looping over them one at a time is what turned a folder with a few hundred
    cards into a 15-second stall on the first call.
    """
    by_port = _port_cards(verify=verify, diagnostics=diagnostics)
    if not by_port:
        return []

    ports = list(by_port)
    failures = {p: [] for p in ports} if diagnostics is not None or clean_stale else None

    def probe_port(p: int) -> dict | None:
        token = _current_card(by_port[p])[3]
        if failures is not None:
            return _probe(p, token, verify=verify, failures=failures[p])
        return _probe(p, token, verify=True) if verify else _probe(p, token)

    if len(ports) == 1:
        replies = [(ports[0], probe_port(ports[0]))]
    else:
        with ThreadPoolExecutor(
                max_workers=min(len(ports), MAX_DISCOVERY_THREADS)) as pool:
            replies = list(zip(ports, pool.map(probe_port, ports)))

    if diagnostics is not None:
        diagnostics["probes"] = len(ports)
        for reasons in failures.values():
            diagnostics.update(reasons)

    found: list[Instance] = []
    for port, info in replies:
        if info is None:
            if clean_stale and failures[port] == ["connectionRefused"]:
                for card in by_port[port]:
                    _remove_stale_card((port, card))
            continue

        # trust the pid the instance reports over the one on the card: a stale
        # card can point at a port a newer instance has since taken over
        card_pid = _current_card(by_port[port])[1]
        found.append(Instance(int(info.get("pid", card_pid)), port, info))

    found.sort(key=lambda i: i.pid, reverse=True)
    return found


def edit_target(port, identity):
    return f"port:{port}@{identity}" if identity else None


def selection_error(code, message, live=None):
    """Show only public identity fields. Discovery cannot authorize an edit."""
    choices = []
    for i in discover() if live is None else live:
        h = i.info
        choice = {k: h.get(k) for k in ("pluginKind", "version", "preset", "instanceId")}
        choice.update(port=i.port, pid=i.pid, editTarget=edit_target(i.port, h.get("instanceId")))
        if h.get("unverified") or h.get("code") == "TOO_MANY_CLIENTS":
            choice["unavailable"] = True
        elif choice["editTarget"]:
            choice["sessionArgs"] = ["--session", str(i.port), choice["instanceId"]]
            choice["cliArgs"] = ["--port", str(i.port), "--instance-id", choice["instanceId"]]
        choices.append(choice)
    labels = " | ".join(
        "port %s PID %s %s" % (t["port"], t["pid"],
            " ".join(t["cliArgs"]) + " / MCP " + t["editTarget"]
            if "cliArgs" in t else "unavailable for edits")
        for t in choices)
    error = ErraSynthError(message + (" Choices: " + labels if labels else ""), code)
    error.details = {"state": "choose" if choices else "no_instance", "instances": choices}
    return error


def edit_client(*, port=None, pid=None, index=None, expected=None):
    """Resolve once per live edit. The server checks this ID on every request."""
    # A new process has no way to know who owned a port or list position
    # at selection time. Never learn the expected ID from today's occupant.
    if (port is not None or index is not None) and not expected:
        live = discover(verify=True)
        if port is not None:
            live = [item for item in live if item.port == port]
        raise selection_error(
            "AMBIGUOUS_INSTANCE",
            "Confirm the instance before editing. Check the preset and port in instances "
            "or list_instances, then copy cliArgs or pass editTarget as instance. "
            "An instance without an ID is read-only.", live)
    if port is None and pid is None:
        live = discover(verify=True)
        if not live:
            raise NotFound("No responding instance")
        if index is not None and expected and 0 <= index < len(live):
            item = live[index]
        elif len(live) == 1 and index in (None, 0):
            item = live[0]
        else:
            raise selection_error("AMBIGUOUS_INSTANCE", "Select a verified port and instance ID.", live)
        if item.info.get("unverified") or item.info.get("code") == "TOO_MANY_CLIENTS":
            raise selection_error("AMBIGUOUS_INSTANCE", "Cannot verify the target. Retry discovery.", live)
        port = item.port
        identity = item.info.get("instanceId")
        client = Client(port)
    elif port is not None:
        client = Client(port)
        identity = client.hello().get("instanceId")
    else:
        try:
            client = connect(pid=pid)
        except ErraSynthError as exc:
            if exc.code == "AMBIGUOUS_INSTANCE":
                raise selection_error(exc.code, str(exc)) from exc
            raise
        identity = client.expected_instance_id
    if not identity:
        raise selection_error("UNSUPPORTED", "No instance ID. Read only until the synth is updated.")
    if expected is not None and identity != expected:
        raise selection_error("STALE_INSTANCE", "Instance changed. Select again.")
    client.expected_instance_id = identity
    return client


def card_count() -> int:
    """How many discovery cards are on disk right now."""
    total = 0
    for d in instance_dirs():
        try:
            with os.scandir(d) as it:
                total += sum(1 for e in it if e.name.endswith(".json"))
        except OSError:
            pass
    return total


def prune_cards() -> dict[str, int]:
    """Explicit maintenance for old cards on refused or confirmed reused ports.

    Keep ambiguous replies, fresh registrations and the confirmed owner's cards.

    Returns {"removed": n, "kept": n}.
    """
    by_port = _port_cards()
    if not by_port:
        return {"removed": 0, "kept": 0}

    ports = list(by_port)

    def probe_port(p: int):
        failures = []
        info = _probe(p, _current_card(by_port[p])[3], failures=failures)
        return info, failures == ["connectionRefused"]

    if len(ports) == 1:
        replies = [(ports[0], probe_port(ports[0]))]
    else:
        with ThreadPoolExecutor(
                max_workers=min(len(ports), MAX_DISCOVERY_THREADS)) as pool:
            replies = list(zip(ports, pool.map(probe_port, ports)))

    removed = 0
    doomed = []
    for port, (info, refused) in replies:
        cards = by_port[port]
        if refused:
            doomed.extend((port, card) for card in cards)
        elif info and info.get("ok") is True:
            pid = info.get("pid")
            if pid and _matching_cards(cards, pid):
                doomed.extend((port, card) for card in cards if card[1] != pid)

    if doomed:
        # Deleting a few thousand small files one at a time took two minutes
        # here: the folder sits on a roaming profile, so every delete is a
        # filter-driver round trip. They are independent files, so they go in
        # parallel, which brings the same sweep down to a couple of seconds.
        with ThreadPoolExecutor(
                max_workers=min(len(doomed), MAX_DISCOVERY_THREADS)) as pool:
            removed = sum(pool.map(_remove_stale_card, doomed))
    return {"removed": removed, "kept": sum(map(len, by_port.values())) - removed}


def stale_cards() -> list[str]:
    """Unconfirmed cards for the CLI count. A missed probe does not prove exit."""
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
    """Resolve legacy and per-instance cards. A shared PID is ambiguous."""
    matches = {}
    uncertain = set()
    paths = []
    for d in instance_dirs():
        try:
            paths.extend(os.path.join(d, name) for name in os.listdir(d)
                         if name == f"{pid}.json" or
                         (name.startswith(f"{pid}-") and name.endswith(".json")))
        except OSError:
            continue
    for path in paths:
        try:
            with open(path, "r", encoding="utf-8") as fh:
                meta = json.load(fh)
            port = int(meta["port"])
            token = str(meta.get("token") or "")
        except Exception:
            # A sibling may be publishing its card. Never turn a partial
            # view of the host into a unique match (or a bare-number port).
            uncertain.add(path)
            continue
        try:
            request = {"cmd": "hello"}
            if token:
                request["token"] = token
            info = _talk(port, request,
                         timeout=PROBE_TIMEOUT, connect_timeout=PROBE_TIMEOUT)
        except Exception as exc:
            # Only a refused connection proves there is no listener. A busy
            # sibling, timeout or reset must not redirect a write elsewhere.
            if not isinstance(exc.__cause__, ConnectionRefusedError):
                uncertain.add(port)
            continue
        if not info.get("ok"):
            uncertain.add(port)
            continue
        if int(info.get("pid", 0)) == pid:
            matches[port] = Instance(pid, port, info)
    if uncertain.difference(matches):
        raise ErraSynthError("cannot verify all instances for PID %s; select a confirmed port:NNNN" % pid,
                             "AMBIGUOUS_INSTANCE")
    if len(matches) > 1:
        raise ErraSynthError("multiple instances share this PID; select port:NNNN", "AMBIGUOUS_INSTANCE")
    return next(iter(matches.values()), None)


def instance_for_pid(pid: int) -> "Instance | None":
    """Resolve a unique live instance using only this PID's cards."""
    return _read_card(pid)


def newest_card(limit: int = 6) -> Instance | None:
    """The most recently written card that still answers.

    Connecting with no hint only needs the newest instance, and its card already
    names the port, so one probe settles it. Scanning the whole folder first
    costs one probe per distinct port, which is what made a first connection
    take ~17 s once the folder had accumulated a few hundred cards.

    Cards are tried newest-first, and at most `limit` distinct ports are probed:
    the instance that was just closed is usually still the newest card, so a
    couple of tries past it is normally enough.
    """
    cards = []
    for port, group in _port_cards().items():
        _, _, mtime, token = _current_card(group)
        cards.append((mtime, port, token))
    ceiling = time.time() + 2.0
    cards.sort(key=lambda card: (card[0] <= ceiling, card[0]), reverse=True)
    for _mtime, port, token in cards[:max(0, limit)]:
        info = _probe(port, token)
        if info is not None:
            return Instance(int(info.get("pid", 0)), port, info)
    return None


def connect(port: int | None = None, pid: int | None = None, index: int = 0) -> "Client":
    """Connect to one instance. Explicit port wins, then pid, then the newest."""
    def selected(inst):
        client = Client(inst.port)
        client.expected_instance_id = inst.info.get("instanceId")
        return client

    if port is None and pid is None:
        if index == 0:
            newest = newest_card()
            if newest is not None:
                return selected(newest)
            # fall through: the newest few cards were all dead, so pay for the
            # full scan rather than claim that nothing is running
        live = discover()
        if not live:
            raise NotFound(
                "no running ErraSynth instance found (looked in %s)" % instance_dir()
            )
        if index >= len(live):
            raise NotFound("only %d instance(s) running" % len(live))
        return selected(live[index])
    elif port is None:
        inst = _read_card(pid)
        if inst is None:
            raise NotFound("no running instance with pid %s" % pid)
        return selected(inst)
    return Client(port)


# ---- where this side may write a wav -------------------------------------
#
# Mirrors the plugin's writePathProblem (ControlServer.cpp) for the one file
# this side writes itself: listen_to_wav. The plugin's own write commands are
# checked server-side, but `listen` only streams PCM - the wav is written by
# the CLI/MCP process, so the same rule has to hold here or the audio loop
# would be a way around the whitelist.
_WRITABLE_EXTENSIONS = (".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg",
                        ".fxp", ".vital", ".errasynth", ".errawt",
                        ".mid", ".midi", ".json", ".zip", ".png")
_FORBIDDEN_COMPONENTS = {".ssh", ".gnupg", ".aws", ".azure", ".kube",
                         ".docker", ".git", ".password-store", ".config",
                         "launchagents", "launchdaemons", "autostart",
                         "startup"}


def _inside_dir(directory: str, path: str) -> bool:
    try:
        directory = os.path.realpath(directory)
        path = os.path.realpath(path)
        return os.path.commonpath([directory, path]) == directory
    except (ValueError, OSError):
        return False


def write_path_problem(path: str) -> str:
    """Empty when `path` is a place this client may write a wav; else why not."""
    if not path:
        return "the path is empty"
    full = os.path.abspath(os.path.expanduser(path))
    ext = os.path.splitext(full)[1].lower()
    if ext not in _WRITABLE_EXTENSIONS:
        return ("refusing to write '%s': only %s files"
                % (os.path.basename(full),
                   " ".join(e.lstrip(".") for e in _WRITABLE_EXTENSIONS)))
    for part in full.replace("\\", "/").split("/"):
        if part.lower() in _FORBIDDEN_COMPONENTS:
            return ("refusing to write %s: that folder holds credentials or code that "
                    "runs at login, and the port does not write there" % full)

    home = os.path.expanduser("~")
    temp = tempfile.gettempdir()
    content = os.path.join(home, "Documents", "ErraSynth")
    in_home = _inside_dir(home, full)
    in_temp = _inside_dir(temp, full)
    in_content = _inside_dir(content, full)
    if not in_home and not in_temp and not in_content:
        return ("refusing to write %s: writes stay inside your own folders (%s, the temp "
                "folder, or the ErraSynth content tree at %s) - choose a path under one "
                "of those" % (full, home, content))
    if in_home and not in_temp and not in_content:
        appdata = os.path.join(home, "AppData")
        library = os.path.join(home, "Library")
        roaming = os.environ.get("APPDATA") or os.path.join(home, "AppData", "Roaming")
        ours_roam = os.path.join(roaming, "ErraSynth")
        ours_local = os.path.join(home, "AppData", "Local", "ErraSynth")
        if (_inside_dir(appdata, full) and not _inside_dir(ours_roam, full)
                and not _inside_dir(ours_local, full)):
            return ("refusing to write %s: application data is not a place for presets or "
                    "audio, and only ErraSynth's own folder there is writable" % full)
        if _inside_dir(library, full) and not _inside_dir(ours_roam, full):
            return ("refusing to write %s: application data is not a place for presets or "
                    "audio, and only ErraSynth's own folder there is writable" % full)
    return ""


class Client:
    """One instance's port.

    Every call opens its own TCP connection, so a Client may be shared across
    threads: there is no socket to interleave, and two calls in flight are two
    independent connections. That is what lets the MCP server dispatch a slow
    `generate` on one worker while another answers `list_parameters`.

    The server itself is single-threaded (it dispatches one request at a time on
    its own tick), so calls aimed at the same instance queue inside the plugin;
    calls aimed at different instances really do run together.
    """

    def __init__(self, port: int = DEFAULT_PORT, token: str | None = None):
        self.port = port
        self.expected_instance_id = None
        self._owner_pid = None
        self._uses_registration = token is None
        #  The token the plugin publishes in its discovery card, looked up here
        #  rather than demanded from every caller: a port is the only handle a
        #  caller has, and the card is the only thing that maps port -> token.
        #  Empty means "no card knows this port" - a stub service in a test, or
        #  a build from before the port was token-gated. Both accept a request
        #  with no token, so sending none is right in exactly those two cases.
        self.token = token if token is not None else token_for_port(port)

    def _send(self, request: dict, timeout: float) -> dict:
        #  Explicit, including the empty case: this Client has already decided
        #  what its token is, and a second lookup here would only be a second
        #  opinion that could differ after an instance restarted.
        if self.expected_instance_id:
            request = dict(request, expectedInstanceId=self.expected_instance_id)
        return _talk(self.port, request, timeout=timeout, token=self.token)

    def _refresh_token(self) -> bool:
        """Re-read the card after a refusal. True when the token changed.

        An instance that restarted on the same port has a new token, and a
        Client cached across that restart would keep the old one - one refusal,
        one file read, and the retry works. That is cheaper than either giving
        up or requiring callers to reconnect by hand.
        """
        fresh = token_for_port(self.port, self._owner_pid)
        if fresh and fresh != self.token:
            self.token = fresh
            return True
        return False

    # ---- plumbing ----
    def call(self, timeout: float = READ_TIMEOUT, **request) -> dict:
        """Send one request and raise on `ok:false`.

        `timeout` is the read window, not a wire field: no command has one, so
        it is safe to keep it out of the request. The slow-but-ordinary commands
        (`transcribe`) pass a longer one here rather than going through `raw`,
        because they still want a refusal to arrive as an ErraSynthError with a
        code - `raw` is for the one command (`generate`) whose failure reply is
        data the caller has to read.
        """
        reply = self._send(request, timeout)

        if not reply.get("ok", False) and reply.get("code") == "UNAUTHORIZED":
            if self._refresh_token():
                reply = self._send(request, timeout)

        if not reply.get("ok", False):
            message = reply.get("error") or "command failed"
            # A code from the plugin wins: it knows why it refused. Otherwise
            # fall back to reading the sentence it sent.
            if reply.get("code") == "PATCH_BUSY":
                message += ". Wait for the active operation to finish. Retry reads serially. Check current state before retrying a write."
            error = ErraSynthError(message, reply.get("code") or classify(message))
            if error.code == "STALE_PREVIEW" and isinstance(reply.get("conflicts"), list):
                error.details = {"conflicts": reply["conflicts"], "applied": {}}
            if error.code == "PREVIEW_NEEDS_AUDIO" and reply.get("applied") == {}:
                error.details = {"applied": {}}
            raise error
        return reply

    def raw(self, request: dict, timeout: float | None = None) -> dict:
        """Send a request verbatim.

        `timeout` overrides the read window. It exists for the commands that
        are slow on purpose: `generate` calls an external sound-generation
        service and legitimately takes ten to fifteen seconds, which is longer
        than the default read window, so a caller that does not extend it gets
        a timeout on a call that was working fine.
        """
        return self._send(request, READ_TIMEOUT if timeout is None else timeout)

    def close(self):
        pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    # ---- convenience ----
    def hello(self) -> dict:
        """Identity, and the protocol check every connection goes through.

        `get_client` calls this to revalidate a cached instance, so this is also
        where a version mismatch is caught before any tool acts on the reply.
        """
        info = self.call(cmd="hello")
        identity = info.get("instanceId")
        if self.expected_instance_id and identity != self.expected_instance_id:
            raise ErraSynthError("instance changed; select the intended instance again", "STALE_INSTANCE")
        if identity:
            self.expected_instance_id = identity
        pid = info.get("pid")
        if self._uses_registration and pid and pid != self._owner_pid:
            self._owner_pid = pid
            self.token = token_for_port(self.port, pid)
        theirs = info.get("protocol")
        if isinstance(theirs, int) and theirs > PROTOCOL_VERSION:
            raise ErraSynthError(
                "the plugin speaks protocol %d and this client speaks %d - "
                "update tools/ (pip is not involved; the repo's tools/ is the client)"
                % (theirs, PROTOCOL_VERSION), "PROTOCOL")
        return info

    def schema(self, prefix: str | None = None) -> list[dict]:
        req = {"cmd": "list"}
        if prefix:
            req["prefix"] = prefix
        return self.call(**req)["params"]

    def schema_groups(self, prefixes: list[str]) -> list[dict]:
        """Preserve a single snapshot even for more groups than the wire accepts."""
        if (not isinstance(prefixes, list) or not 1 <= len(prefixes) <= BRIDGE_PREFIX_LIMIT
                or any(not isinstance(p, str) or not p.strip() for p in prefixes)):
            raise ErraSynthError(f"Expected 1..{BRIDGE_PREFIX_LIMIT} nonempty prefixes", "BAD_ARGUMENT")
        # Older engines also return all rows. Filter locally in either case.
        groups = list(dict.fromkeys(prefixes))
        rows = (self.call(cmd="list", prefixes=groups)["params"]
                if len(groups) <= WIRE_PREFIX_LIMIT else self.schema())
        # Retain caller group order and the full original row for each first match.
        selected = {}
        for prefix in groups:
            for row in rows:
                if row["name"].startswith(prefix):
                    selected.setdefault(row["name"], row)
        return list(selected.values())

    def get(self, name: str) -> float:
        return self.call(cmd="get", name=name)["value"]

    def get_many(self, names: list[str]) -> dict:
        return self.call(cmd="get", names=names)["values"]

    def set(self, name: str, value) -> float:
        return self.call(cmd="set", name=name, value=value)["value"]

    def set_label(self, name: str, label: str) -> float:
        return self.call(cmd="set", name=name, label=label)["value"]

    def set_many(self, values: dict, *, strict: bool = False, preset_edit: bool = False) -> dict:
        return self.batch_reply(values, strict=strict, preset_edit=preset_edit)["applied"]

    def modules(self, action="list", *, instanceId=None, **fields):
        """Operate on installed Faust effects. Never redirect a write to a replacement instance."""
        required = {"list": set(), "load": {"key"}, "set": {"moduleId", "address", "value"},
                    "move": {"moduleId", "position"}, "remove": {"moduleId"}}
        if action == "measure":
            probe = fields.get("input", "tone")
            if probe not in ("tone", "noise", "note"):
                raise ErraSynthError("Use input=tone, noise or note", "BAD_ARGUMENT")
            optional = {"input", "wavDir"}
            if probe == "note":
                optional.update(("note", "velocityMidi"))
            required[action] = {"moduleId"} | (fields.keys() & optional)
            for key, low in (("note", 0), ("velocityMidi", 1)):
                if key in fields and (type(fields[key]) is not int or not low <= fields[key] <= 127):
                    raise ErraSynthError("Invalid " + key, "BAD_ARGUMENT")
            if "wavDir" in fields and (not isinstance(fields["wavDir"], str) or not os.path.isabs(fields["wavDir"])):
                raise ErraSynthError("Use an existing absolute wavDir", "BAD_ARGUMENT")
        if not isinstance(action, str) or action not in required or set(fields) != required[action]:
            raise ErraSynthError("Unexpected or missing fields for modules action", "BAD_ARGUMENT")
        for key in ("moduleId", "position"):
            if key in fields and (type(fields[key]) is not int or fields[key] < int(key == "position")):
                raise ErraSynthError("Invalid " + key, "BAD_ARGUMENT")
        for key in ("key", "address"):
            if key in fields and (not isinstance(fields[key], str) or not fields[key]):
                raise ErraSynthError("Expected nonempty " + key, "BAD_ARGUMENT")
        if "value" in fields:
            if type(fields["value"]) not in (int, float) or not -3.403e38 < fields["value"] < 3.403e38:
                raise ErraSynthError("Expected a finite module value", "BAD_ARGUMENT")
        hello = self.hello()
        if not hello.get("capabilities", {}).get("moduleRack"):
            raise ErraSynthError("This instance has no Agent module rack", "UNSUPPORTED")
        if action == "measure" and not hello["capabilities"].get("moduleMeasure"):
            raise ErraSynthError("Offline module measurement unavailable", "UNSUPPORTED")
        if action != "list" and not instanceId:
            raise ErraSynthError("List modules first and supply instanceId", "BAD_ARGUMENT")
        target = hello.get("instanceId")
        if not target or (instanceId is not None and target != instanceId):
            raise ErraSynthError("List modules again on the intended instance", "STALE_INSTANCE")
        return self.call(cmd="modules", action=action, expectedInstanceId=target, **fields)

    def performance(self, action="read"):
        if action not in ("read", "start", "stop"):
            raise ErraSynthError("Use start, read or stop", "BAD_ARGUMENT")
        if not self.hello().get("capabilities", {}).get("callbackMeter"):
            raise ErraSynthError("This instance has no callback meter", "UNSUPPORTED")
        return self.call(cmd="performance", action=action)

    def batch_reply(self, values: dict, *, strict: bool = False, dry_run: bool = False,
                    preset_edit: bool = False) -> dict:
        """Preview, preset edits and explicit units never fall back to legacy writes."""
        if not all(isinstance(v, bool) for v in (strict, dry_run, preset_edit)):
            raise ErraSynthError("strict, dryRun and presetEdit must be boolean", "BAD_ARGUMENT")
        if not isinstance(values, dict):
            raise ErraSynthError("values must be an object", "BAD_ARGUMENT")
        physical = any(isinstance(v, dict) for v in values.values())
        if strict or physical or dry_run or preset_edit:
            caps = self.hello().get("capabilities", {})
            if preset_edit and caps.get("presetEdit") is not True:
                raise ErraSynthError("Preset edit unavailable. No controls written. Check presetEdit.", "UNSUPPORTED")
            if dry_run and not caps.get("parameterPreview"):
                raise ErraSynthError("Preview unavailable. No controls written.", "UNSUPPORTED")
            if physical and not caps.get("physicalUnits"):
                raise ErraSynthError("Physical units unavailable. No controls written.", "UNSUPPORTED")
            if not caps.get("strictBatch"):
                raise ErraSynthError("Strict batches unavailable. No controls written. Check strictBatch.", "UNSUPPORTED")
            if dry_run:
                if preset_edit:
                    return self.call(cmd="previewParameters", values=values, presetEdit=True)
                return self.call(cmd="previewParameters", values=values)
            strict = True
        cmd = "setPresetParameters" if preset_edit else ("setManyStrict" if strict else "setMany")
        result = self.call(cmd=cmd, values=values)
        if result.get("errors"):
            # Do not let an agent mistake a partial write for complete success.
            details = {"applied": result["applied"], "errors": result["errors"]}
            code = "PARTIAL_WRITE" if details["applied"] else "BAD_ARGUMENT"
            message = ("Batch incomplete. Read back before retrying. " if details["applied"]
                       else "No controls written. Correct the reported fields. ")
            error = ErraSynthError(message + json.dumps(details), code)
            error.details = details
            raise error
        return result

    def apply_parameter_preview(self, preview_id: str, *, allow_stopped_audio: bool = False) -> dict:
        """Apply only the reviewed values held by this VST3 or standalone instrument."""
        if (not isinstance(preview_id, str) or len(preview_id) != 32
                or any(c not in "0123456789abcdef" for c in preview_id)):
            raise ErraSynthError("Use the previewId from a valid preset edit preview.", "BAD_ARGUMENT")
        if not isinstance(allow_stopped_audio, bool):
            raise ErraSynthError("allowStoppedAudio must be a boolean.", "BAD_ARGUMENT")
        capabilities = self.hello().get("capabilities", {})
        if capabilities.get("applyParameterPreview") is not True:
            raise ErraSynthError("Guarded preview unavailable. No controls written.", "UNSUPPORTED")
        if allow_stopped_audio:
            if capabilities.get("previewAudioGuard") is not True:
                raise ErraSynthError("Stopped edit option unavailable on this instance. No controls written.", "UNSUPPORTED")
            return self.call(cmd="applyParameterPreview", previewId=preview_id, allowStoppedAudio=True)
        return self.call(cmd="applyParameterPreview", previewId=preview_id)

    def check_parameter_edit(self, check_id: str) -> dict:
        """Re-read one applied preview on its original instrument. Never apply or retry a write."""
        if (not isinstance(check_id, str) or len(check_id) != 32
                or any(c not in "0123456789abcdef" for c in check_id)):
            raise ErraSynthError("Use the checkId returned by the applied edit.", "BAD_ARGUMENT")
        if self.hello().get("capabilities", {}).get("parameterReadback") is not True:
            raise ErraSynthError("Edit check unavailable. Read the same instrument's parameters by name.", "UNSUPPORTED")
        return self.call(cmd="get", checkId=check_id)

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
        save     write a new .erratheme or update the current personal skin.
                 Use the returned name: saving a current factory file under its
                 own name creates a copy. Classic and Default are reserved.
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
                    author: str | None = None, snapshot: bool = False) -> dict:
        """Write the live state to a file; the extension picks the format.

        An existing file is refused unless `overwrite` is True - the refusal
        names the file so a second, deliberate call can succeed. `note` and
        `style` survive only in .errasynth/.vital (.fxp has no room for them).
        """
        if snapshot:
            if overwrite or any(x is not None for x in (note, style, author)):
                raise ErraSynthError("snapshot cannot overwrite or edit metadata")
            # A distinct command fails closed on older servers.
            return self.call(cmd="saveSnapshot", path=path)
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
        """Return raw and driven values, plus unisonVoices or chorusPairs when
        supported. Counts describe the selected setting even during bypass.
        Raw values retain fractional automation for exact round trips.
        For wave_frame, optional sourceFrame reports the central table
        position before per-voice spread. It does not verify audible output.
        sourceFrameUnavailable may explain missing metadata on newer builds.
        """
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
                velocity: float = 0.8, isolated: bool = False) -> dict:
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
        if isolated and path:
            raise ErraSynthError("isolated analysis measures only the loaded patch", "BAD_ARGUMENT")
        request = {"cmd": "analyzeIsolated" if isolated else "analyze", "seconds": seconds, "note": note, "velocity": velocity}
        if path:
            request["path"] = path
        return self.call(**request)

    def export(self, wav: str, preset: str | None = None, json_path: str | None = None,
               overwrite: bool = False, seconds: float = 2.0, note: int = 60,
               velocity: float = 0.8, genome: dict | None = None) -> dict:
        """Render once and write the three files that make the result portable.

        `wav` is the anchor: it is the file that gets rendered, and the other two
        are named after it unless given. `preset` defaults to the same stem with
        `.vital`, `json_path` to `<stem>.match.json`.

        Why one call and not render-then-save: a wav and a preset produced by two
        separate calls are two chances to differ, and then the pair that was
        delivered is not the pair that was measured. `genome` travels in the
        sidecar because it is the one part of a match the other two files cannot
        carry - a preset stores parameters, not which search produced them.

        An existing file in any of the three is refused before rendering (pass
        `overwrite=True` to replace), because the render is the expensive half.
        The reply is the analysis, with `export` naming the three paths and
        `ok:false` when the preset save failed after the wav landed.
        """
        request: dict = {"cmd": "export", "wav": wav,
                         "seconds": seconds, "note": note, "velocity": velocity}
        if preset:
            request["preset"] = preset
        if json_path:
            request["json"] = json_path
        if overwrite:
            request["overwrite"] = True
        if genome is not None:
            request["genome"] = genome
        return self.call(**request)

    def wavetable_search(self, query="", *, library="errasynth", path=None,
                         offset=0, limit=8, capabilities=None, rank=None):
        """Compact pages, with an explicit unknown total on capped protocol-1 builds."""
        if type(offset) is not int or type(limit) is not int or not (
                0 <= offset <= 2147483647 and 1 <= limit <= 300):
            raise ErraSynthError("offset >= 0, limit 1..300 required", "BAD_ARGUMENT")
        caps = self.hello().get("capabilities", {}) if capabilities is None else capabilities
        if rank:
            if rank not in ("bright", "dark", "moving"):
                raise ErraSynthError("rank must be bright, dark or moving", "BAD_ARGUMENT")
            if not caps.get("waveRank"):
                raise ErraSynthError("this plugin cannot rank by spectrum; use query", "UNSUPPORTED")
            return self.call(cmd="library", action="wavetables", library=library,
                             query=query, rank=rank, offset=offset, limit=limit,
                             **({"path": path} if path else {}))
        if caps.get("wavetableSearch"):
            return self.library("wavetables", library, path, query=query,
                                offset=offset, limit=limit)
        raw = self.library("wavetables", library, path)
        visible = raw["tables"]
        matches = [t for t in visible if query.casefold() in t.casefold()]
        page = matches[offset:offset + limit]
        end = offset + len(page)
        capped = len(visible) >= 300
        result = dict(library=library, tables=page, count=len(page), offset=offset,
                      total=None if capped else len(matches), truncated=capped or end < len(matches))
        if end < len(matches):
            result["nextOffset"] = end
        if capped:
            result["scope"] = "Only first 300 paths searched. Narrow path to a subfolder."
        return result

    def wave_frame(self, oscillator, position, op="get", **options):
        """Inspect, preview or set one Wave Source position. Use the returned revision for set."""
        if type(oscillator) is not int or oscillator not in (1, 2, 3):
            raise ErraSynthError("oscillator must be 1..3", "BAD_ARGUMENT")
        if type(position) is not int or not 0 <= position <= 256:
            raise ErraSynthError("position must be an integer in 0..256", "BAD_ARGUMENT")
        caps = self.hello().get("capabilities", {})
        if position == 256 and caps.get("waveFrame") and not caps.get("waveFrameEndpoint"):
            raise ErraSynthError("this plugin supports wave_frame positions 0..255 only; update for 256", "UNSUPPORTED")
        if not caps.get("waveFrame"):
            raise ErraSynthError("this plugin cannot edit wave frames", "UNSUPPORTED")
        if "recipe" in options and not caps.get("waveRecipe"):
            raise ErraSynthError("This instrument cannot run wave recipes", "UNSUPPORTED")
        allowed = {"group", "revision", "insert", "morph", "firstBin", "bins", "recipe",
                   "includeSamples", "samples", "partials"}
        if options.keys() - allowed:
            raise ErraSynthError("unexpected wave_frame option", "BAD_ARGUMENT")
        return self.call(cmd="library", action="wavetable_frame", slot=oscillator-1,
                         position=position, op=op, **options)

    def generate_harmonics(self, oscillator, harmonics, end_harmonics=None, frames=None, name=None):
        """Replace OSC 1..3 using sine weights. A second spectrum creates a morph.
        frames sets the source keyframe count. Use renderedFrames or
        oscillator_status()[oscillator-1]["frames"] for the scan range.
        """
        if type(oscillator) is not int or oscillator not in (1, 2, 3):
            raise ErraSynthError("oscillator must be 1..3", "BAD_ARGUMENT")
        if not self.hello().get("capabilities", {}).get("harmonics"):
            raise ErraSynthError("this plugin cannot generate harmonics", "UNSUPPORTED")
        options = {"endHarmonics": end_harmonics, "frames": frames, "name": name}
        return self.call(cmd="library", action="wavetable_generate", slot=oscillator-1,
                         harmonics=harmonics, **{k: v for k, v in options.items() if v is not None})

    def lfo_shape(self, lfo, op="get", points=None, smooth=False):
        """Read, preview or set [phase, level, optional outgoing power] points."""
        if not self.hello().get("capabilities", {}).get("lfoShape"):
            raise ErraSynthError("this plugin cannot edit LFO points", "UNSUPPORTED")
        return self.call(cmd="mod", action="lfo_shape", lfo=lfo, op=op,
                         **({"points": points, "smooth": smooth} if op != "get" else {}))

    def oscillator_status(self, capabilities=None):
        """Read only. Parameter values are not proof of audible output."""
        caps = self.hello().get("capabilities", {}) if capabilities is None else capabilities
        if caps.get("oscillators") is False:
            return []
        tables = self.library("wavetable_status")["oscillators"] if caps.get("wavetableStatus") else []
        names = ["osc_%d_%s" % (i, k) for i in range(1, 4)
                 for k in (("on", "level", "wave_frame", "frame_blend", "spectral_morph_type")
                           if caps.get("frameBlend") else ("on", "level", "wave_frame"))]
        values = self.get_many(names)
        rows = []
        for i in range(1, 4):
            row = next((t for t in tables if t["oscillator"] == i), None)
            item = dict(row or {"oscillator": i, "slot": i-1, "name": None})
            item["controls"] = {k: values.get(k) for k in names if k.startswith("osc_%d_" % i)}
            rows.append(item)
        return rows

    def library(self, action: str = "list", library: str = "errasynth",
                path: str | None = None, slot: int | None = None,
                name: str | None = None, *, query=None, offset=None, limit=None) -> dict:
        """The four on-disk libraries: `serum` / `serum2` / `vital` / `errasynth`.

        action=list         folders and files at `path` (default: the root)
        action=wavetables   every table under `path`, relative to the library
                            root, capped at 300 with our own `.errawt` first -
                            the same strings `wavetable_load` takes back
        action=wavetable_status  rendered identities on capable builds
        Use wavetable_search() for compact pages and old-build fallback.
        action=wavetable_load  load `path` (relative to the root) into
                            `slot` 0-2; `.errawt` / `.vitaltable` / `.wav`
                            (2048-sample frames) all read
        action=wavetable_save  write `slot` out as `.errawt` under `name`
                            (default: the table's own name); returns `rel`, the
                            relative form `wavetable_load` consumes
        action=preset_read  a compact summary of one foreign preset

        Paths are resolved piece by piece under the root and `..` is refused,
        so an outside path cannot be named. The absolute path a save returns is
        not loadable; use its `rel`.
        """
        request: dict = {"cmd": "library", "action": action, "library": library}
        for key, value in (("query", query), ("offset", offset), ("limit", limit)):
            if value is not None:
                request[key] = value
        if path is not None:
            request["path"] = path
        if slot is not None:
            request["slot"] = slot
        if name is not None:
            request["name"] = name
        return self.call(**request)

    def sample(self, action: str = "info", path: str | None = None,
               first_key: int | None = None, max_keys: int | None = None,
               sensitivity: float | None = None, force: bool | None = None,
               one_per_sound: bool | None = None,
               sound_merge_db: float | None = None) -> dict:
        """One audio file in, either a measurement or a playable zone kit.

        action=info      level, pitch, length, stereo and the analyser's notes
        action=roots     every sample root the strip offers, with file counts
        action=zones     the zone table as the engine holds it (the read-back
                         that proves a slice landed), plus bank/sample version
        action=slice     cut `path` into a kit starting at `first_key` (36=C1),
                         at most `max_keys` keys; `sensitivity` moves the onset
                         line, `force` is the page's "cut anyway", and
                         `one_per_sound` folds repeated hits onto one key
        action=selftest  run the analyser's own eight cases

        `zones` exists because slice's reply says what it *built*: a writer that
        reports success while publishing nothing looks identical from that side.
        """
        request: dict = {"cmd": "sample", "action": action}
        if path is not None:
            request["path"] = path
        if first_key is not None:
            request["firstKey"] = first_key
        if max_keys is not None:
            request["maxKeys"] = max_keys
        if sensitivity is not None:
            request["sensitivity"] = sensitivity
        if force is not None:
            request["force"] = force
        if one_per_sound is not None:
            request["onePerSound"] = one_per_sound
        if sound_merge_db is not None:
            request["soundMergeDb"] = sound_merge_db
        return self.call(**request)

    def transcribe(self, path: str, bpm: float | None = None,
                   max_seconds: float | None = None,
                   start_seconds: float | None = None,
                   merge_harmonics: bool | None = None,
                   require_onset: bool | None = None,
                   frame_threshold: float | None = None,
                   onset_threshold: float | None = None,
                   clear: bool | None = None) -> dict:
        """Audio file in, notes onto the piano roll.

        The only command that both reads a file from disk and writes the roll,
        and the slowest ordinary one (a 3-minute file is minutes, not seconds),
        so it gets its own read window rather than the 20 s default.

        `clear` (default true on the server) replaces the roll first; pass false
        to add to it. `bpm` anchors the grid, `max_seconds` caps how much source
        is decoded, `start_seconds` moves the read window. The decoder overrides
        (`merge_harmonics`, `require_onset`, `frame_threshold`,
        `onset_threshold`) exist for reproducing the official numbers, not for
        ordinary use.

        The reply counts what landed (`notes`, `droppedOver`, `droppedFull`),
        how long the roll now is (`lengthTicks`), and a capped `preview` of the
        first notes so a caller can sanity-check the decode without a second
        round trip on `pattern get`.
        """
        request: dict = {"cmd": "transcribe", "path": path}
        if bpm is not None:
            request["bpm"] = bpm
        if max_seconds is not None:
            request["maxSeconds"] = max_seconds
        if start_seconds is not None:
            request["startSeconds"] = start_seconds
        if merge_harmonics is not None:
            request["mergeHarmonics"] = merge_harmonics
        if require_onset is not None:
            request["requireOnset"] = require_onset
        if frame_threshold is not None:
            request["frameThreshold"] = frame_threshold
        if onset_threshold is not None:
            request["onsetThreshold"] = onset_threshold
        if clear is not None:
            request["clear"] = clear
        #  Transcription has no upper bound in the protocol, so it does not use
        #  the 20 s window: a long file would time out on a call that is working.
        return self.call(timeout=TRANSCRIBE_TIMEOUT, **request)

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
        [start, pitch, velocity, length]. Fields out of range are clamped.
        `length` runs 1..1024 steps / 1..24576 ticks (64 bars) and defaults to
        64 steps (4 bars); when it is omitted the pattern grows to fit the last
        note (an empty pattern keeps the default). A pattern holds at most 2048
        notes. The reply's `droppedOver` counts notes dropped for starting at or
        past the final length and `droppedFull` counts notes the capacity
        refused - the plugin is the one that decides, not the caller.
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
    def _push_stream(self, request: dict, timeout: float | None):
        """Open a push connection, send one request, yield decoded JSON lines.

        The first line is the command's own reply, so a refusal arrives as a
        dict with ok:false instead of a silent close. One stale-token retry,
        the same as call(). `timeout` bounds the whole stream in seconds; None
        means "until the server closes it".
        """
        token = self.token
        for attempt in (0, 1):
            req = dict(request)
            if self.expected_instance_id:
                req["expectedInstanceId"] = self.expected_instance_id
            if token:
                req["token"] = token
            try:
                sock = socket.create_connection(("127.0.0.1", self.port),
                                                timeout=CONNECT_TIMEOUT)
            except OSError as e:
                raise ErraSynthError("cannot reach port %d: %s" % (self.port, e),
                                     "UNREACHABLE") from e
            sock.settimeout(0.5)
            retry = False
            try:
                sock.sendall((json.dumps(req) + "\n").encode("utf-8"))
                deadline = None if timeout is None else time.time() + timeout
                buf = b""
                first = True
                while deadline is None or time.time() < deadline:
                    try:
                        chunk = sock.recv(65536)
                    except socket.timeout:
                        continue
                    except OSError as e:
                        raise ErraSynthError("connection to port %d failed: %s"
                                             % (self.port, e), "UNREACHABLE") from e
                    if not chunk:
                        break
                    buf += chunk
                    while b"\n" in buf:
                        line, buf = buf.split(b"\n", 1)
                        if not line.strip():
                            continue
                        try:
                            msg = json.loads(line.decode("utf-8"))
                        except (ValueError, UnicodeDecodeError):
                            continue
                        if first:
                            first = False
                            if (attempt == 0 and not msg.get("ok", True)
                                    and msg.get("code") == "UNAUTHORIZED"
                                    and self._refresh_token()):
                                token = self.token
                                retry = True
                                break
                        yield msg
                    if retry:
                        break
            finally:
                sock.close()
            if not retry:
                return

    def watch(self, seconds: float | None = None, hz: float = 30.0, prefix: str | None = None):
        """Yield {'event': 'changed', ...} dicts as controls move."""
        request = {"cmd": "watch", "on": True, "hz": hz}
        if prefix:
            request["prefix"] = prefix
        for msg in self._push_stream(request, timeout=seconds):
            yield msg

    def listen(self, seconds: float = 5.0, hz: float = 20.0, channels: int = 2,
               format: str = "s16le"):
        """Yield the reply and then live-audio events for `seconds`.

        The first dict is the command reply (ok, sampleRate, channels, format);
        then {'event': 'audio', 'seq': .., 'frames': .., 'b64': ..} at `hz`,
        ending with {'event': 'audio_end'}. PCM is interleaved; s16le is what
        listen_to_wav decodes. For a hearing-capable model only.
        """
        request = {"cmd": "listen", "on": True, "seconds": seconds, "hz": hz,
                   "channels": channels, "format": format}
        for msg in self._push_stream(request, timeout=float(seconds) + 10.0):
            yield msg

    def listen_to_wav(self, path: str, seconds: float = 2.0, channels: int = 2,
                      hz: float = 20.0) -> dict:
        """Record the live output for `seconds` into a standard 16-bit WAV.

        Returns the path plus what actually arrived (sampleRate, channels,
        frames, duration, dropped). The file is checked against the same write
        whitelist the plugin uses before anything is opened.
        """
        problem = write_path_problem(path)
        if problem:
            raise ErraSynthError(problem, "PATH_REFUSED")
        full = os.path.abspath(os.path.expanduser(path))
        channels = 1 if int(channels) == 1 else 2
        reply = None
        sample_rate = 0
        frames = 0
        dropped = 0
        events = 0
        end_reason = None
        ended = False
        expected = 0
        peak = silent_frames = 0
        wf = None
        stream = self.listen(seconds=seconds, hz=hz, channels=channels, format="s16le")
        try:
            for msg in stream:
                if reply is None and "event" not in msg:
                    reply = msg
                    if not msg.get("ok", False):
                        message = msg.get("error") or "listen failed"
                        raise ErraSynthError(message, msg.get("code") or classify(message))
                    sample_rate = int(msg.get("sampleRate") or 0)
                    expected = round(float(msg.get("seconds", seconds)) * sample_rate)
                    channels = int(msg.get("channels") or channels)
                    wf = wave.open(full, "wb")
                    wf.setnchannels(channels)
                    wf.setsampwidth(2)
                    wf.setframerate(sample_rate)
                    continue
                event = msg.get("event")
                if event == "audio":
                    events += 1
                    dropped += int(msg.get("dropped") or 0)
                    b64 = msg.get("b64")
                    if b64:
                        raw = base64.b64decode(b64)
                        samples = array.array("h", raw)
                        if sys.byteorder != "little":
                            samples.byteswap()
                        frames += len(samples) // channels
                        peak = max(peak, max(map(abs, samples), default=0))
                        if channels == 1:
                            silent_frames += samples.count(0)
                        else:
                            silent_frames += sum(l == 0 and r == 0
                                                 for l, r in zip(samples[::2], samples[1::2]))
                        wf.writeframes(raw)
                elif event == "audio_end":
                    ended = True
                    expected = msg.get("expectedFrames", expected)
                    end_reason = msg.get("reason")
                    break
        finally:
            try:
                stream.close()
            except Exception:      # noqa: BLE001
                pass
            if wf is not None:
                wf.close()
        if reply is None:
            raise ErraSynthError("port %d closed before replying to listen" % self.port,
                                 "UNREACHABLE")
        duration = frames / sample_rate if sample_rate > 0 else 0.0
        return {"ok": True, "wav": full, "seconds": round(duration, 3),
                "windowSeconds": seconds, "sampleRate": sample_rate,
                "channels": channels, "frames": frames, "events": events,
                "dropped": dropped, "reason": end_reason, "ended": ended,
                "receivedFrames": frames > 0, "signalDetected": peak > 0,
                "peak": peak / 32768.0, "expectedFrames": expected,
                "shortfallFrames": max(0, expected - frames),
                "zeroFrameRatio": silent_frames / frames if frames else None}
