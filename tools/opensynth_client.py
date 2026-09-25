"""Backward-compat shim: the client moved to errasynth_client.py.

External callers (WorkBuddy's MCP config, old scripts) may still import
opensynth_client; every name it had lives in the new module. The one
renamed exception is OpenSynthError, now ErraSynthError - a thin alias
keeps even that import working.
"""
from errasynth_client import *          # noqa: F401,F403
from errasynth_client import (          # noqa: F401
    Client,
    ErraSynthError as OpenSynthError,
    Instance,
    NotFound,
    connect,
    discover,
)
