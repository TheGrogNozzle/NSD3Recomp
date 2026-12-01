# SPDX-License-Identifier: GPL-3.0-or-later
"""Exit successfully only when a PS4 pack has the full no-Switch marker."""

from pathlib import Path
import sys


def has_marker(manifest):
    # No stripping: a real TAB and the complete line are part of the contract.
    try:
        with manifest.open("rb") as stream:
            return any(line in (b"#pack\tno-switch\n", b"#pack\tno-switch\r\n",
                                b"#pack\tno-switch") for line in stream)
    except OSError:
        return False


if __name__ == "__main__":
    raise SystemExit(0 if has_marker(Path(sys.argv[1])) else 1)
