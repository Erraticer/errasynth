"""Backward-compat shim: the MCP server moved to errasynth_mcp.py.

WorkBuddy / Claude configs that still point at tools/opensynth_mcp.py
keep working; new configs should name tools/errasynth_mcp.py and the
server name "errasynth".
"""
import sys

from errasynth_mcp import main

if __name__ == "__main__":
    sys.exit(main())
