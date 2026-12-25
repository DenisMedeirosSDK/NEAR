"""The Python the tools need. Nothing else: they use only the standard library, so there is no requirements.txt.

near.py reads this before importing the rest, so it has to run on a Python that is too old.
"""

import sys

# The oldest version the tools are tested with, not the oldest that could work.
MINIMUM = (3, 11)


def problem(version=None, executable=None):
    """Why this Python cannot run the tools and what to do about it, or "" when it can."""
    version = tuple(version or sys.version_info)[:3]
    if version >= MINIMUM:
        return ""
    return ("NEAR needs Python %d.%d or newer, and this is %s (%s). " % (
                MINIMUM + (".".join(map(str, version)), executable or sys.executable))
            + "Install it from https://www.python.org/downloads and open the terminal again. "
              "If it is already installed, the older one comes first in PATH.")
