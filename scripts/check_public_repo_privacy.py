#!/usr/bin/env python3
"""Reject private identities, machine-local data, secrets, and local-only files."""

from __future__ import annotations

import argparse
import os
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys
from typing import Iterable


ROOT = Path(__file__).resolve().parents[1]
ZERO_SHA = "0" * 40

# Hex keeps the scanner itself from containing the strings it is designed to
# reject. The first three entries are private/local identities; the final two
# prevent development-assistant attribution from entering public source/history.
BLOCKED_IDENTIFIERS = (
    ("blocked personal identity", bytes.fromhex("64616e6e79")),
    ("blocked local account name", bytes.fromhex("736b796e6574")),
    ("blocked build-machine account", bytes.fromhex("6275696c646d616368696e65")),
    ("development-assistant attribution", bytes.fromhex("636c61756465")),
    ("development-assistant attribution", bytes.fromhex("636f646578")),
)
ASSISTANT_IDENTIFIERS = {BLOCKED_IDENTIFIERS[-2][1], BLOCKED_IDENTIFIERS[-1][1]}
# The agent-access setup guide names MCP client apps and their setup strings
# (product names, a CLI command, config file and folder names). That is how to
# connect a client, not attribution, so only those phrases, and only in that
# file, are allowed; the word stays blocked everywhere else, including history
# metadata. Hex for the same reason as above.
CLIENT_SETUP_DOC = "docs/AGENT_ACCESS.md"
CLIENT_SETUP_PHRASES = tuple(bytes.fromhex(h) for h in (
    "636c6175646520636f6465",
    "636c61756465206465736b746f70",
    "636c61756465206d637020616464",
    "636c617564655f6465736b746f705f636f6e6669672e6a736f6e",
    "2f636c617564652f",
))
PRIVATE_LAN_PREFIX = bytes.fromhex("3139322e3136382e")

EMAIL = re.compile(
    rb"[A-Z0-9._%+-]{2,}@[A-Z0-9-]{2,}(?:\.[A-Z0-9-]{2,})+",
    re.IGNORECASE,
)
MAC_HOME = re.compile(rb"/" + b"Users" + rb"/([^/\s\x00]+)/", re.IGNORECASE)
LINUX_HOME = re.compile(rb"/" + b"home" + rb"/([^/\s\x00]+)/", re.IGNORECASE)
WINDOWS_HOME = re.compile(rb"[A-Z]:\\" + b"Users" + rb"\\([^\\\s\x00]+)\\", re.IGNORECASE)
PRIVATE_KEY = re.compile(rb"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----")
TOKEN_PATTERNS = (
    re.compile(rb"ghp_[A-Za-z0-9]{36}"),
    re.compile(rb"github_pat_[A-Za-z0-9_]{40,}"),
    re.compile(rb"AKIA[A-Z0-9]{16}"),
    re.compile(rb"sk-[A-Za-z0-9_-]{32,}"),
)

SAFE_PLACEHOLDER_ACCOUNTS = {b"x", b"user", b"username", b"runner"}
ARCHIVE_SUFFIXES = {".7z", ".appimage", ".dmg", ".gz", ".rar", ".tar", ".tgz", ".zip"}
KEY_SUFFIXES = {".key", ".p12", ".pem", ".pfx"}
MAX_FINDINGS = 100


def git(*args: str, input_data: bytes | None = None) -> bytes:
    return subprocess.run(
        ["git", *args],
        cwd=ROOT,
        input=input_data,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=True,
    ).stdout


def split_nul(data: bytes) -> list[str]:
    return [item.decode("utf-8", "surrogateescape") for item in data.split(b"\0") if item]


def blocked_path_reason(path: str) -> str | None:
    posix = PurePosixPath(path)
    components = [part.casefold() for part in posix.parts]
    name = posix.name.casefold()

    assistant_dirs = {
        bytes.fromhex("2e636c61756465").decode(),
        bytes.fromhex("2e636f646578").decode(),
        ".agents",
    }
    assistant_files = {
        bytes.fromhex("636c617564652e6d64").decode(),
        bytes.fromhex("636c617564652e6c6f63616c2e6d64").decode(),
        bytes.fromhex("636f6465782e6d64").decode(),
        "agents.md",
        "agents.local.md",
    }
    if any(part in assistant_dirs for part in components) or name in assistant_files:
        return "local development-assistant file"
    if name == ".ds_store" or "__pycache__" in components or name.endswith((".pyc", ".pyo")):
        return "generated local metadata/cache"
    if components and (components[0] == "build" or components[0].startswith("build-")
                       or components[0].startswith("cmake-build-") or components[0] == "_deps"):
        return "build output"
    if name == ".env" or (name.startswith(".env.") and name != ".env.example"):
        return "local environment file"
    if posix.suffix.casefold() in KEY_SUFFIXES:
        return "credential/signing-key file"
    if posix.suffix.casefold() in ARCHIVE_SUFFIXES:
        return "archive or packaged binary"
    return None


def email_is_public_noreply(address: bytes) -> bool:
    address = address.lower()
    return address.endswith(b"@users.noreply.github.com") or address == b"noreply@github.com"


def scan_blob(path: str, data: bytes, source: str, findings: list[str]) -> None:
    reason = blocked_path_reason(path)
    if reason:
        findings.append(f"{source}: {path}: {reason}")

    lowered = data.lower()
    # Compressed media can coincidentally contain short email-shaped byte runs.
    # For structured/binary files, inspect printable metadata-sized strings for
    # paths and addresses while still checking all raw bytes for exact blocked
    # identifiers, LAN addresses, keys, and credential tokens.
    textual_data = data
    if b"\0" in data[:8192]:
        textual_data = b"\n".join(re.findall(rb"[\x20-\x7e]{8,}", data))
    for label, identifier in BLOCKED_IDENTIFIERS:
        if identifier not in lowered:
            continue
        if path == ".gitignore" and identifier in ASSISTANT_IDENTIFIERS:
            continue
        if path == CLIENT_SETUP_DOC and identifier in ASSISTANT_IDENTIFIERS:
            remaining = lowered
            for phrase in CLIENT_SETUP_PHRASES:
                remaining = remaining.replace(phrase, b"")
            if identifier not in remaining:
                continue
        findings.append(f"{source}: {path}: {label}")

    if PRIVATE_LAN_PREFIX in lowered:
        findings.append(f"{source}: {path}: private LAN address")

    for regex, platform in ((MAC_HOME, "macOS"), (LINUX_HOME, "Linux"),
                            (WINDOWS_HOME, "Windows")):
        for match in regex.finditer(textual_data):
            if match.group(1).lower() not in SAFE_PLACEHOLDER_ACCOUNTS:
                findings.append(f"{source}: {path}: personal {platform} home path")

    for match in EMAIL.finditer(textual_data):
        if not email_is_public_noreply(match.group(0)):
            findings.append(f"{source}: {path}: non-noreply email address")

    if PRIVATE_KEY.search(data):
        findings.append(f"{source}: {path}: private key material")
    for pattern in TOKEN_PATTERNS:
        if pattern.search(data):
            findings.append(f"{source}: {path}: credential-shaped token")


def scan_worktree(tracked_only: bool) -> tuple[int, list[str]]:
    args = ["ls-files", "--cached", "-z"]
    if not tracked_only:
        args = ["ls-files", "--cached", "--others", "--exclude-standard", "-z"]
    paths = split_nul(git(*args))
    findings: list[str] = []
    count = 0
    for relative in paths:
        candidate = ROOT / relative
        if not candidate.exists() and not candidate.is_symlink():
            continue
        data = os.readlink(candidate).encode("utf-8", "surrogateescape") if candidate.is_symlink() else candidate.read_bytes()
        scan_blob(relative, data, "working tree", findings)
        count += 1
    return count, findings


def scan_staged() -> tuple[int, list[str]]:
    paths = split_nul(git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z"))
    findings: list[str] = []
    count = 0
    for path in paths:
        try:
            data = git("show", f":{path}")
        except subprocess.CalledProcessError:
            continue
        scan_blob(path, data, "staged", findings)
        count += 1
    return count, findings


def changed_paths(commit: str) -> list[str]:
    return split_nul(git("diff-tree", "--root", "--no-commit-id", "--name-only", "-r", "-z", commit))


def scan_commits(commits: Iterable[str], stop_on_first: bool = False) -> tuple[int, list[str]]:
    findings: list[str] = []
    scanned_blobs: set[str] = set()
    commit_count = 0
    for commit in commits:
        commit_count += 1
        metadata = git("show", "-s", "--format=%an%n%ae%n%cn%n%ce%n%B", commit)
        scan_blob("(commit metadata)", metadata, commit, findings)
        if findings and stop_on_first:
            return commit_count, findings
        for path in changed_paths(commit):
            try:
                object_id = git("rev-parse", f"{commit}:{path}").decode().strip()
                if object_id in scanned_blobs:
                    continue
                data = git("cat-file", "blob", object_id)
            except subprocess.CalledProcessError:
                continue
            scanned_blobs.add(object_id)
            scan_blob(path, data, commit, findings)
            if findings and stop_on_first:
                return commit_count, findings
            if len(findings) >= MAX_FINDINGS:
                return commit_count, findings
    return commit_count, findings


def scan_history(revision: str | None = None) -> tuple[int, list[str]]:
    args = ("rev-list", "--reverse", revision) if revision else ("rev-list", "--reverse", "--all")
    commits = git(*args).decode().splitlines()
    return scan_commits(commits)


def scan_pre_push() -> tuple[int, list[str]]:
    commits: list[str] = []
    seen: set[str] = set()
    for line in sys.stdin:
        fields = line.split()
        if len(fields) != 4:
            continue
        _local_ref, local_sha, _remote_ref, remote_sha = fields
        if local_sha == ZERO_SHA:
            continue
        revision = local_sha if remote_sha == ZERO_SHA else f"{remote_sha}..{local_sha}"
        for commit in git("rev-list", "--reverse", revision).decode().splitlines():
            if commit not in seen:
                seen.add(commit)
                commits.append(commit)
    return scan_commits(commits, stop_on_first=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--tracked", action="store_true", help="scan the tracked working tree")
    mode.add_argument("--staged", action="store_true", help="scan staged additions and modifications")
    mode.add_argument("--history", action="store_true", help="scan every reachable commit and changed blob")
    mode.add_argument("--history-ref", metavar="REVISION", help="scan one branch or revision's history")
    mode.add_argument("--pre-push", action="store_true", help="scan commits described on standard input")
    args = parser.parse_args()

    try:
        if args.staged:
            count, findings = scan_staged()
            subject = f"{count} staged files"
        elif args.history:
            count, findings = scan_history()
            subject = f"{count} commits"
        elif args.history_ref:
            count, findings = scan_history(args.history_ref)
            subject = f"{count} commits reachable from {args.history_ref}"
        elif args.pre_push:
            count, findings = scan_pre_push()
            subject = f"{count} outgoing commits"
        else:
            count, findings = scan_worktree(args.tracked)
            subject = f"{count} files"
    except subprocess.CalledProcessError as error:
        sys.stderr.write(error.stderr.decode("utf-8", "replace"))
        return 2

    if findings:
        print("Public-repository privacy check failed:", file=sys.stderr)
        for finding in sorted(set(findings)):
            print(f"  - {finding}", file=sys.stderr)
        return 1

    print(f"Public-repository privacy check passed ({subject}).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
