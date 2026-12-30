#!/usr/bin/env python3
"""reader.py FILE - read a file, with a SIGTERM handler installed.

Teaches why a handler matters on a hard mount: the wait is TASK_KILLABLE, so only
a signal that kills the process ends it. A signal with a handler stays pending.

SPDX-License-Identifier: GPL-2.0-only
"""
import signal
import sys

signal.signal(signal.SIGTERM, lambda *_: sys.exit("clean exit"))
with open(sys.argv[1], encoding="ascii") as f:
    f.read()
