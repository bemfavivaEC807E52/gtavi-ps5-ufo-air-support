#!/usr/bin/env python3
"""Restore the app and optional pldmgr host files identified by a UFO 空援 deployment manifest."""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys
import time

sys.dont_write_bytecode = True
if __package__:
    from . import deploy_ufo_airsupport as d
else:
    import deploy_ufo_airsupport as d


def load_backup(manifest: Path) -> tuple[dict, dict]:
    raw = manifest.read_bytes()
    if d.sha(raw) != manifest.with_suffix(".sha256").read_text(encoding="ascii").strip():
        raise ValueError("Manifest checksum mismatch")
    info = json.loads(raw)
    targets = set(info["planned"])
    if (info["schema"] != 1 or info["action"] != "deploy" or info["slug"] != "ufoairsupport"
            or info["version"] != d.VERSION or not set(d.PARTS) <= targets
            or targets - set(d.PARTS) - {d.HOST_BIN, d.HOST_META}
            or (d.HOST_META in targets and d.HOST_BIN not in targets)
            or any(not re.fullmatch("[0-9a-f]{64}", v) for v in info["planned"].values())):
        raise ValueError("Unexpected manifest identity, file list or hashes")
    originals = dict.fromkeys(targets)
    for path, record in info["files"].items():
        filename = record["file"]
        if not re.fullmatch(r"[0-9]+\.bin", filename):
            raise ValueError(f"Invalid backup file reference for {path}")
        data = (manifest.parent / filename).read_bytes()
        if d.sha(data) != record["sha256"] or len(data) != record["size"]:
            raise ValueError(f"Backup checksum mismatch for {path}")
        if path in targets:
            originals[path] = data
    return info, originals


def stop_app(client: d.FileManager, current: dict) -> None:
    # The SDK keeps "owner" after a normal shutdown. Look for a later startup.
    log = current.get(d.LOG, b"").decode("utf-8", "replace")
    if d.OWNER not in current or log.rfind(" start (FruitBasket ") < log.rfind(f"---- {d.NAME} stop"):
        return
    if d.STOP not in current:
        client.upload(d.STOP, b"stop\n")
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        if client.optional(d.STOP) is None and f"---- {d.NAME} stop" in d.fresh(client, current, d.LOG):
            return
        time.sleep(0.3)
    raise RuntimeError("No clean app stop confirmed. Check the app log and stop it in FruitBasket.")


def remove_file(client: d.FileManager, path: str) -> None:
    # Each deletion targets one previously absent file, never a directory.
    client.api("delete", post=True, paths=path)
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        if client.optional(path) is None:
            return
        time.sleep(0.3)
    raise RuntimeError(f"Removal was not confirmed for {path}")


def restore(client: d.FileManager, info: dict, originals: dict, backup_root: Path) -> None:
    _, current = d.snapshot(client, backup_root, "rollback", originals, info["installer_sha256"])
    changes = {}
    for path, data in originals.items():
        live = current.get(path)
        if live == data:
            continue
        if live is None or d.sha(live) != info["planned"][path]:
            raise ValueError(f"File changed independently since deployment: {path}")
        changes[path] = data
    if not changes:
        print("Managed files already match the original snapshot.")
        return
    if changes.keys() & d.PARTS.keys():
        stop_app(client, current)

    # Retire a first install's executable first. Restore a previous executable last.
    order = [d.APP_META, d.ICON, d.HOST_META, d.HOST_BIN]
    if originals[d.APP_BIN] is None:
        order.insert(0, d.APP_BIN)
    else:
        order.append(d.APP_BIN)
    for path in order:
        if path not in changes:
            continue
        if client.optional(path) != current[path]:
            raise RuntimeError(f"File changed during rollback: {path}")
        if changes[path] is None:
            remove_file(client, path)
            print(f"Removed {path}")
        else:
            client.upload(path, changes[path])
            print(f"Restored {path}  SHA256 {d.sha(changes[path])}")
    print("Rollback verified. Logs and preferences were retained. Restored binaries take effect at next launch.")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=Path, help="Deployment manifest.json")
    parser.add_argument("--host", type=d.IPv4Address, help="Optional check against the recorded PS5 address")
    parser.add_argument("--dry-run", action="store_true", help="Verify local backups without connecting")
    args = parser.parse_args()
    info, originals = load_backup(args.manifest)
    client = d.FileManager(info["host"], d.port_number(info["web_port"]))
    if args.host and str(args.host) != client.host:
        parser.error("PS5 address differs from the manifest")
    print(f"Deployment {info['created']} on {client.host}")
    for path, data in sorted(originals.items()):
        print(f"{path}  {'originally absent' if data is None else d.sha(data)}")
    if args.dry_run:
        print("Backup verification passed. No PS5 connection.")
        return
    restore(client, info, originals, args.manifest.resolve().parent.parent)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, KeyError, TypeError, d.http.client.HTTPException) as exc:
        sys.exit(f"Rollback failed: {exc}")
