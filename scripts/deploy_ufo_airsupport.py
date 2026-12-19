#!/usr/bin/env python3
"""Install UFO 空援 through FruitBasket's installer. --dry-run is entirely offline."""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import http.client
from ipaddress import IPv4Address
import json
from pathlib import Path
import re
import socket
import struct
import sys
import time
from urllib.parse import quote, urlencode

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
HOST_ELF = ROOT / "third_party/fruitbasket/FruitBasket-v0.3.3.elf"
HOST_SHA = "1a38ee0c5fe0aa7a1df2290325d7062c6080c6c86b9b686898961265cd6a6548"
INSTALLER = "install-ufoairsupport.elf"
APP = "/data/fruitbasket/apps/ufoairsupport"
HOST = "/data/pldmgr/payloads/local/fruitbasket"
HOST_BIN, HOST_META = HOST + "/FruitBasket.elf", HOST + "/meta.json"
APP_BIN, APP_META, ICON = APP + "/app.elf", APP + "/app.json", APP + "/icon.bc7"
PARTS = {APP_BIN: "ufoairsupport.elf", APP_META: "app.json", ICON: "icon.bc7"}
LOG, INSTALL_LOG, OWNER, STOP = (APP + "/" + name for name in
                                 ("ufoairsupport.log", "install.log", "owner", "stop"))
NAME, VERSION = "UFO 空援", "1.0.0"


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def json_bytes(obj: dict) -> bytes:
    return (json.dumps(obj, ensure_ascii=False, indent=2) + "\n").encode()


def check_elf(data: bytes, embedded: bytes = b"") -> None:
    if len(data) < 64 or data[:7] != b"\x7fELF\x02\x01\x01":
        raise ValueError("Expected little-endian ELF64")
    kind, machine, _, entry, table = struct.unpack_from("<HHIQQ", data, 16)
    size, count = struct.unpack_from("<HH", data, 54)
    if kind not in (2, 3) or machine != 62 or size != 56 or table < 64 or table + size * count > len(data):
        raise ValueError("Invalid x86-64 program header table")
    executable = contains = False
    for i in range(count):
        kind, flags, offset, va, _, length, mem, _ = struct.unpack_from("<II6Q", data, table + i * size)
        if kind == 1:
            if length > mem or offset + length > len(data):
                raise ValueError("Truncated ELF segment")
            executable |= bool(flags & 1 and va <= entry < va + length)
            contains |= embedded in data[offset:offset + length]
    if not executable or not contains:
        raise ValueError("Invalid entry point or embedded FruitBasket package")


def package(install_host: bool) -> tuple[bytes, dict[str, bytes]]:
    files = {name: (BUILD / name).read_bytes() for name in (*PARTS.values(), INSTALLER)}
    sums = sorted((BUILD / "SHA256SUMS").read_text(encoding="ascii").splitlines())
    if sums != sorted(f"{sha(data)}  build/{name}" for name, data in files.items()):
        raise ValueError("Build hashes differ from SHA256SUMS. Repeat the full build.")
    plan = {path: files[name] for path, name in PARTS.items()}
    meta = json.loads(plan[APP_META])
    expected = dict(slug="ufoairsupport", name=NAME, version=VERSION, sdk="0.3.3", game="01.002.001")
    if any(meta.get(k) != v for k, v in expected.items()) or meta.get("kind", "app") != "app":
        raise ValueError("Wrong app identity, SDK or game version")
    if len(plan[ICON]) != 128 * 128:
        raise ValueError("Incorrect BC7 store icon size")
    check_elf(plan[APP_BIN])

    # SDK v0.3.3 tools/repo.py, FBAPP v1. Verify the embedded bytes without an SDK at deploy time.
    directory = struct.pack("<8sII", b"FBAPP\0\r\n", 1, len(plan))
    entry = struct.Struct("<IQQ32s")
    offset = len(directory) + entry.size * len(plan)
    for index, data in enumerate(plan.values(), 1):
        directory += entry.pack(index, offset, len(data), hashlib.sha256(data).digest())
        offset += len(data) + 1
    check_elf(files[INSTALLER], directory + b"".join(data + b"\0" for data in plan.values()))
    if install_host:
        plan[HOST_BIN] = HOST_ELF.read_bytes()
        if sha(plan[HOST_BIN]) != HOST_SHA:
            raise ValueError("Unexpected FruitBasket v0.3.3 release SHA-256")
        plan[HOST_META] = json_bytes(dict(schema=2, kind="local", filename="FruitBasket.elf",
                                         installed_at=datetime.now().astimezone().strftime("%Y-%m-%dT%H:%M:%S%z"),
                                         origin="local", origin_detail=HOST_BIN))
    return files[INSTALLER], plan


class FileManager:
    def __init__(self, host: str, port: int):
        self.host = str(IPv4Address(host))
        self.port = port

    def request(self, url: str, data=None, headers=None) -> bytes:
        conn = http.client.HTTPConnection(self.host, self.port, timeout=20)
        try:
            conn.request("GET" if data is None else "POST", url, data, headers or {})
            response = conn.getresponse()
            if response.status != 200:
                raise RuntimeError(f"web-file-mgr HTTP {response.status} on {url}")
            return response.read()
        finally:
            conn.close()

    def api(self, action: str, *, post=False, **fields) -> dict:
        params = urlencode(fields)
        url = "/api/" + action
        if post:
            raw = self.request(url, params.encode(), {"Content-Type": "application/x-www-form-urlencoded"})
        else:
            raw = self.request(url + "?" + params)
        reply = json.loads(raw)
        if not reply.get("ok"):
            raise RuntimeError(f"web-file-mgr {action} failed: {reply}")
        return reply

    def listing(self, path: str) -> dict[str, str]:
        reply = self.api("list", path=path)
        if reply.get("path", path).rstrip("/") != path:
            raise RuntimeError(f"Unexpected listing for {path}")
        names = {}
        for entry in reply["entries"]:
            name = entry["name"]
            if not name or name in (".", "..") or re.search(r"[/\\\x00-\x1f]", name) or name in names:
                raise RuntimeError(f"Invalid or duplicate filename in {path}: {name!r}")
            names[name] = entry["type"]
        return names

    def directory(self, path: str, create=False) -> bool:
        # An absent subdirectory must be proved by its parent's successful listing.
        parent = "/data"
        for name in path.removeprefix("/data/").split("/"):
            kind = self.listing(parent).get(name)
            if kind is None:
                if not create:
                    return False
                self.api("mkdir", path=parent, name=name)
                kind = self.listing(parent).get(name)
            if kind != "d":
                raise RuntimeError(f"Expected a directory at {parent}/{name}")
            parent += "/" + name
        return True

    def read(self, path: str) -> bytes:
        return self.request("/fs?" + urlencode({"path": path}))

    def optional(self, path: str) -> bytes | None:
        parent, name = path.rsplit("/", 1)
        kind = self.listing(parent).get(name)
        if kind is None:
            return None
        if kind != "-":
            raise RuntimeError(f"Expected a regular file at {path}")
        return self.read(path)

    def walk(self, folder: str):
        for name, kind in self.listing(folder).items():
            path = folder + "/" + name
            if kind == "d":
                yield from self.walk(path)
            elif kind == "-":
                yield path, self.read(path)
            else:
                raise RuntimeError(f"Unsupported file type {kind} at {path}")

    def upload(self, path: str, data: bytes) -> None:
        parent, name = path.rsplit("/", 1)
        n = len(data)
        prep = self.api("upload/prepare", post=True, path=parent, src=name, total=n, count=1,
                        rels=name, sizes=n, overwrite="1")
        tid = prep.get("task_id") or prep.get("id") or (prep.get("task") or {}).get("id")
        if tid is None:
            raise RuntimeError(f"Missing upload task for {path}")
        self.request("/api/upload-file", data, {
            "Content-Type": "application/octet-stream", "X-WFM-Task-ID": str(tid),
            "X-WFM-Path": quote(parent, safe=""), "X-WFM-Rel": quote(name, safe=""),
            "X-WFM-Size": str(n), "X-WFM-Overwrite": "1",
        })
        self.api("upload/finish", task_id=tid)
        # client.c consumes /stop immediately, so the caller verifies the shutdown in the log.
        if path != STOP and self.read(path) != data:
            raise RuntimeError(f"Read-back mismatch for {path}")


def snapshot(client: FileManager, root: Path, action: str, plan: dict, installer_sha: str) -> tuple[Path, dict]:
    now = datetime.now(timezone.utc)
    folder = root / (action + now.strftime("-%Y%m%dT%H%M%S.%fZ"))
    folder.mkdir(parents=True, exist_ok=False)
    records, before = {}, {}
    for base in (APP, HOST):
        if client.directory(base):
            for path, data in client.walk(base):
                # Sequential names keep case-sensitive PS5 paths distinct on Windows.
                filename = f"{len(records):06}.bin"
                local = folder / filename
                local.write_bytes(data)
                if local.read_bytes() != data:
                    raise OSError(f"Backup verification failed for {path}")
                records[path] = dict(file=filename, size=len(data), sha256=sha(data))
                before[path] = data
    if action == "deploy" and HOST_META in plan and HOST_META in before:
        if json.loads(before[HOST_META]).get("filename") != "FruitBasket.elf":
            raise ValueError(f"{HOST_META} refers to a different host binary")
        plan.pop(HOST_META)  # Keep the existing payload manager settings intact.
    manifest = folder / "manifest.json"
    raw = json_bytes(dict(schema=1, action=action, slug="ufoairsupport", version=VERSION,
                          host=client.host, web_port=client.port, created=now.isoformat(),
                          files=records, installer_sha256=installer_sha,
                          planned={p: sha(b) if b is not None else None for p, b in plan.items()}))
    manifest.write_bytes(raw)
    manifest.with_suffix(".sha256").write_text(sha(raw) + "\n", encoding="ascii")
    if sha(manifest.read_bytes()) != manifest.with_suffix(".sha256").read_text().strip():
        raise OSError(f"Backup manifest verification failed for {manifest}")
    print(f"Saved {len(records)} files and checksums in {manifest}", flush=True)
    return manifest, before


def fresh(client: FileManager, before: dict, path: str) -> str:
    raw = client.optional(path) or b""
    return raw.removeprefix(before.get(path, b"")).decode("utf-8", "replace")


def verify_install(client: FileManager, plan: dict, before: dict) -> None:
    deadline = time.monotonic() + 20
    registered_by = None
    found_app = False
    while time.monotonic() < deadline:
        time.sleep(0.4)
        found_app = found_app or client.directory(APP)
        if not found_app:
            continue
        install = fresh(client, before, INSTALL_LOG)
        if "install failed" in install or "not started" in install:
            raise RuntimeError(install.strip())
        if f"{NAME} {VERSION} installed" not in install:
            continue
        log = fresh(client, before, LOG)
        owner = client.optional(OWNER)
        if f"---- {NAME} {VERSION} start " not in log or not owner or owner == before.get(OWNER):
            continue
        if "no socket" in log or f"---- {NAME} stop" in log:
            raise RuntimeError(f"App did not remain running: {log.strip()}")
        if "registered with the host" not in log:
            # client.c creates its owner token before binding a socket or registering.
            if registered_by is None:
                registered_by = min(deadline - 1, time.monotonic() + 3)
            if time.monotonic() < registered_by:
                continue
            print("App started. Registration with FruitBasket has not been confirmed.", file=sys.stderr)
        print(install.strip())
        print(log.strip())
        for path in PARTS:
            if client.read(path) != plan[path]:
                raise RuntimeError(f"Installed file differs from build: {path}")
        return
    raise RuntimeError(f"Missing fresh install, startup or owner evidence. Check {INSTALL_LOG} and {LOG}.")


def deploy(client: FileManager, port: int, installer: bytes, plan: dict, backup_root: Path,
           *, replace_host: bool = False) -> None:
    manifest, before = snapshot(client, backup_root, "deploy", plan, sha(installer))
    if HOST_BIN in plan and HOST_BIN in before and not replace_host:
        existing = sha(before[HOST_BIN])
        if existing != HOST_SHA:
            raise ValueError(f"Existing {HOST_BIN} SHA-256 {existing} differs from {HOST_SHA}. "
                             "Use --install-host --replace-host to replace it explicitly.")
    if APP + "/disabled" in before or STOP in before:
        raise RuntimeError("App disabled or a stop is pending. Resolve it in FruitBasket first.")
    found_app = client.directory(APP)
    for path in (*PARTS, APP + "/disabled", STOP):
        if (client.optional(path) if found_app else None) != before.get(path):
            raise RuntimeError(f"File changed after backup: {path}")
    print(f'Rollback with rollback_ufo_airsupport.py --manifest "{manifest}"', flush=True)
    # A probe connection would itself be an empty ELF transfer. Connect once, after backup.
    with socket.create_connection((client.host, port), timeout=10) as connection:
        connection.sendall(installer)
    verify_install(client, plan, before)
    if HOST_BIN in plan:
        client.directory(HOST, create=True)
        for path in (HOST_BIN, HOST_META):
            if path not in plan:
                continue
            if client.optional(path) != before.get(path):
                raise RuntimeError(f"File changed after backup: {path}")
            if before.get(path) != plan[path]:
                client.upload(path, plan[path])
        print("FruitBasket v0.3.3 saved for pldmgr. The running host was left alone.")
    print("Verified all installed app files and a new FruitBasket app startup.")


def port_number(text: str) -> int:
    value = int(text)
    if not 1 <= value <= 65535:
        raise ValueError("Port outside 1..65535")
    return value


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=IPv4Address, help="PS5 IPv4 address (required for deployment)")
    parser.add_argument("--web-port", type=port_number, default=8888)
    parser.add_argument("--elfldr-port", "--elf-port", type=port_number, default=9021,
                        help="The installer itself always starts the app through local port 9021")
    parser.add_argument("--install-host", action="store_true",
                        help="Also save FruitBasket v0.3.3 to pldmgr's local library without restarting it")
    parser.add_argument("--replace-host", action="store_true",
                        help="Allow --install-host to replace a different FruitBasket.elf after backup")
    parser.add_argument("--backup-root", type=Path, default=ROOT / "backups")
    parser.add_argument("--dry-run", action="store_true", help="Verify the package offline and exit")
    args = parser.parse_args()
    if args.replace_host and not args.install_host:
        parser.error("--replace-host requires --install-host")
    if not args.dry_run and not args.host:
        parser.error("provide --host or use --dry-run")
    installer, plan = package(args.install_host)
    print(f"{INSTALLER}  SHA256 {sha(installer)}")
    for path, data in plan.items():
        print(f"{path}  SHA256 {sha(data)}")
    if args.dry_run:
        print("Local verification passed. No PS5 connection.")
        return
    deploy(FileManager(str(args.host), args.web_port), args.elfldr_port, installer, plan, args.backup_root,
           replace_host=args.replace_host)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, KeyError, TypeError, http.client.HTTPException) as exc:
        sys.exit(f"Deployment failed: {exc}")
