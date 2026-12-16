#!/usr/bin/env python3
"""
Bump the project version everywhere it is written. Bump on EVERY code change (enforced by
.githooks/pre-commit), so the web UI footer shows whether page and firmware are current.

  python3 tools/bump_version.py            # patch: 0.1.0 -> 0.1.1
  python3 tools/bump_version.py minor      # 0.1.1 -> 0.2.0
  python3 tools/bump_version.py major
  python3 tools/bump_version.py 1.4.2      # explicit
  python3 tools/bump_version.py --check    # exit 1 unless every copy equals VERSION

Copies: web/gateway-ui.js (UI_VERSION), esphome/huawei-gateway.yaml (substitution `version`).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COPIES = [
    (ROOT / "web" / "gateway-ui.js", re.compile(r'(const UI_VERSION = ")([^"]+)(";)')),
    (ROOT / "esphome" / "huawei-gateway.yaml", re.compile(r'(^  version: ")([^"]+)(")', re.M)),
]
SEMVER = re.compile(r"^\d+\.\d+\.\d+$")


def current():
    return (ROOT / "VERSION").read_text().strip()


def check():
    v, ok = current(), True
    for path, rx in COPIES:
        m = rx.search(path.read_text())
        found = m.group(2) if m else None
        if found != v:
            print(f"{path.relative_to(ROOT)}: {found!r} != VERSION {v!r}")
            ok = False
    return ok


def bump(arg):
    major, minor, patch = map(int, current().split("."))
    if arg == "major":
        new = f"{major + 1}.0.0"
    elif arg == "minor":
        new = f"{major}.{minor + 1}.0"
    elif arg == "patch":
        new = f"{major}.{minor}.{patch + 1}"
    elif SEMVER.match(arg):
        new = arg
    else:
        sys.exit(__doc__)
    (ROOT / "VERSION").write_text(new + "\n")
    for path, rx in COPIES:
        text, n = rx.subn(lambda m: m.group(1) + new + m.group(3), path.read_text(), count=1)
        if n != 1:
            sys.exit(f"version marker not found in {path}")
        path.write_text(text)
    print(new)


if __name__ == "__main__":
    a = sys.argv[1] if len(sys.argv) > 1 else "patch"
    if a == "--check":
        sys.exit(0 if check() else 1)
    bump(a)
