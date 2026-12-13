# SPDX-License-Identifier: GPL-3.0-or-later
# Adapted in part from ChanseyIsTheBest/peggle2-nx (GPL-3.0).
"""Entry point documented in README.md; forwards all arguments to build.py."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from build import main  # noqa: E402

if __name__ == '__main__':
    sys.exit(main())
