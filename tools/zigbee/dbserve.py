#!/usr/bin/env python3
"""dbserve.py - name used in docs/ZIGBEE_INTERFACES.md §7; the program is libserver.py."""
import os
import runpy
import sys

runpy.run_path(os.path.join(os.path.dirname(os.path.abspath(__file__)), "libserver.py"), run_name="__main__")
