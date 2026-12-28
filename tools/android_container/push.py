#!/usr/bin/env python3
"""Push the Android trial kernel's slot (kpack.sh's output) with own_os_push.py: push.py TRIAL_DIR HOST [--slot a] [--reboot]"""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import own_os_push  # noqa: E402

own_os_push.BUILD = Path(sys.argv.pop(1)).resolve()
if '--uboot' in sys.argv:
    raise SystemExit('The trial does not touch the boot loader.')
sys.exit(own_os_push.main())
