#!/usr/bin/env python3
"""A module docstring.

With a gap inside it.
"""

from __future__ import annotations

import os
import sys

from typing import (
    Any,
    Optional,
)


LIMIT = 10


def decorator(fn):
    return fn


@decorator
@decorator
def decorated(
    first: int,
    second: Optional[Any] = None,
) -> int:
    """Docstring."""

    if first:

        return first
    return 0


class Outer:
    class Inner:
        def method(self): return 1

    async def later(self):
        pass
    # a trailing comment inside the class

if __name__ == "__main__":
    sys.exit(decorated(len(os.sep)))
