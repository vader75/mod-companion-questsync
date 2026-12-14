"""Ship the CompanionSync addon to the client, from the toc, with no hand copies.

The toc is the single place a version is written down. This script:

  1. rewrites Version.lua from the toc (the addon's own build string, because the client
     caches addon metadata at login and can keep reporting an older version after /reload),
  2. copies every .lua the toc lists, plus the toc and README, into the client,
  3. re-reads both sides and fails loudly if any file differs.

Usage:  python tools/ship_addon.py [--client <dir>] [--dry-run]
"""

import argparse
import hashlib
import pathlib
import sys

DEFAULT_CLIENT = pathlib.Path(r"D:\Applications\Private WoW Client\Interface\AddOns\CompanionSync")
ADDON = pathlib.Path(__file__).resolve().parents[1] / "addon" / "CompanionSync"

VERSION_LUA = """-- Written by tools/ship_addon.py from CompanionSync.toc. The client's own addon metadata is
-- cached when it builds its addon list, so /reload can keep reporting the version the
-- client saw at login; a .lua file is re-read every time.
local addonName, G = ...

G.BUILD = "{version}"
"""


def toc_text() -> str:
    return (ADDON / "CompanionSync.toc").read_bytes().decode("utf-8").replace("\r\n", "\n")


def toc_version(text: str) -> str:
    versions = [line.split(":", 1)[1].strip() for line in text.split("\n") if line.startswith("## Version:")]
    if len(versions) != 1:
        sys.exit(f"the toc must declare exactly one ## Version, found {versions}")
    return versions[0]


def files_listed(text: str) -> list:
    body = text.partition("\n\n")[2]
    return [line.strip() for line in body.split("\n") if line.strip().endswith(".lua")]


def sha(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--client", default=str(DEFAULT_CLIENT))
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    client = pathlib.Path(args.client)
    if not client.is_dir():
        sys.exit(f"no addon directory at {client}")

    text = toc_text()
    version = toc_version(text)
    lua_files = files_listed(text)
    if not lua_files or lua_files[0] != "Version.lua":
        sys.exit(f"the toc must load Version.lua first, it lists {lua_files}")

    print(f"shipping {version} -> {client}")
    if not args.dry_run:
        (ADDON / "Version.lua").write_text(VERSION_LUA.format(version=version), encoding="utf-8", newline="\r\n")

    shipped = lua_files + ["CompanionSync.toc"]
    for name in shipped:
        src = ADDON / name
        if not src.is_file():
            sys.exit(f"the toc lists {name}, which does not exist")
        if not args.dry_run:
            (client / name).write_bytes(src.read_bytes())

    if not args.dry_run:
        readme = ADDON.parents[1] / "README.md"
        if readme.is_file():
            (client / "README.md").write_bytes(readme.read_bytes())

    bad = []
    for name in shipped:
        src, dst = ADDON / name, client / name
        if not dst.is_file() or sha(src) != sha(dst):
            bad.append(name)
    print(f"  files {len(shipped)}  verified {len(shipped) - len(bad)}")
    for name in shipped:
        print(f"  {'ok ' if name not in bad else 'BAD'} {name:22} {(sha(ADDON / name) if (ADDON / name).is_file() else '')[:16]}")
    if bad:
        sys.exit(f"landed wrong: {', '.join(bad)}")

    # the client re-reads .lua files on every /reload; the toc version above is what a restart reports
    print(f"done - /reload now, /csversion to confirm build {version}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
