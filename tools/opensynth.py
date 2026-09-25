"""Backward-compat shim: the command line client moved to errasynth.py."""
import sys

from errasynth import main

if __name__ == "__main__":
    sys.exit(main())
