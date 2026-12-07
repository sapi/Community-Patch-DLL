"""The VP64 rename retry for the Python tests: the two numbers of 64bit/common/include/vp64_rename_retry.h (the one place
they are defined; the installer #includes the same file), read from its #define lines. Not a test module."""
from __future__ import annotations

import re
from pathlib import Path

HEADER = Path(__file__).resolve().parents[3] / 'common' / 'include' / 'vp64_rename_retry.h'


def read(path: Path = HEADER) -> tuple[int, int]:
    """(retries, wait_ms) of the header's VP64_RENAME_RETRIES and VP64_RENAME_WAIT_MS; ValueError when either is not
    defined exactly once as a plain decimal integer."""
    text = path.read_text(encoding='utf-8')
    out = []
    for name in ('VP64_RENAME_RETRIES', 'VP64_RENAME_WAIT_MS'):
        found = re.findall(r'^#define[ \t]+' + name + r'[ \t]+(\S+)[ \t]*$', text, re.M)
        if len(found) != 1 or not found[0].isdigit():
            raise ValueError(f'{path}: {name} must be #defined exactly once as a decimal integer, found {found}')
        out.append(int(found[0]))
    return out[0], out[1]


RETRIES, WAIT_MS = read()
