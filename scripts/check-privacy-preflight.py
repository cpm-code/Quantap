#!/usr/bin/env python3
"""Fail-closed privacy and identity preflight before commit, push, or PR creation.

No private hostnames, usernames, or paths are stored in this file: local machine
and user identifiers are queried dynamically from the OS at runtime, and matched
values are redacted in diagnostic output so logs never echo sensitive tokens.
"""

from __future__ import annotations

import argparse
import os
import pwd
import re
import socket
import subprocess
import sys
from pathlib import Path

REQUIRED_GIT_IDENTITY = "cpm <162544069+cpm-code@users.noreply.github.com>"
GITHUB_WEB_FLOW_COMMITTER = "GitHub <noreply@github.com>"
ZERO_OID = "0" * 40

ALLOWED_USERS_SEGMENTS = {"someone", "shared"}
ALLOWED_VAR_FOLDERS_SEGMENTS = {"xx", "work"}
GENERIC_HOST_TOKENS = {"localhost", "local", "macbook", "imac", "macmini", "macstudio", "macpro"}

USERS_PATH_RE = re.compile(r"/Users/([A-Za-z0-9._-]+)")
VOLUMES_PATH_RE = re.compile(r"/Volumes/([A-Za-z0-9._-]+)")
VAR_FOLDERS_RE = re.compile(r"/private/var/folders/([A-Za-z0-9._-]+)")
DEV_TEAM_RE = re.compile(r"\bDEVELOPMENT_TEAM\s*=\s*([A-Za-z0-9]{4,})\b")
TRAILER_RE = re.compile(
    r"^\s*(Co-authored-by|Signed-off-by|Made-with|authorized_by)\s*:",
    re.IGNORECASE,
)
BOT_IDENTITY_RE = re.compile(r"\b(cursoragent@cursor\.com|cursor\[bot\])\b", re.IGNORECASE)


def run_git(repo: Path, args: list[str], check: bool = True) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["/usr/bin/git", *args],
        cwd=repo,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=check,
    )


def discover_dynamic_patterns() -> list[tuple[str, re.Pattern[str]]]:
    patterns: list[tuple[str, re.Pattern[str]]] = []
    home = os.environ.get("HOME", "").strip()
    if home and home != "/":
        patterns.append(("local $HOME path", re.compile(re.escape(home), re.IGNORECASE)))

    user = ""
    try:
        pw = pwd.getpwuid(os.getuid())
        user = pw.pw_name.strip()
    except KeyError:
        user = os.environ.get("USER", "").strip()
    if user and len(user) >= 3:
        patterns.append(
            ("local account email/login prefix", re.compile(re.escape(user) + r"@[A-Za-z0-9.-]+", re.IGNORECASE))
        )

    host_candidates: list[tuple[str, str]] = []
    short_host = socket.gethostname().split(".")[0].strip()
    if short_host:
        host_candidates.append(("local hostname", short_host))
    if sys.platform == "darwin" and Path("/usr/sbin/scutil").is_file():
        for key in ("ComputerName", "LocalHostName", "HostName"):
            proc = subprocess.run(
                ["/usr/sbin/scutil", "--get", key],
                text=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                check=False,
            )
            val = proc.stdout.strip().split(".")[0].strip()
            if val:
                host_candidates.append((f"local {key}", val))

    seen_hosts: set[str] = set()
    for label, token in host_candidates:
        norm = token.lower()
        if len(norm) < 4 or norm in GENERIC_HOST_TOKENS or norm in seen_hosts:
            continue
        seen_hosts.add(norm)
        patterns.append((label, re.compile(r"\b" + re.escape(token) + r"\b", re.IGNORECASE)))

    extra_file = os.environ.get("QUANTAP_PRIVACY_BANNED_REGEX_FILE", "").strip()
    if extra_file and Path(extra_file).is_file():
        for idx, raw in enumerate(Path(extra_file).read_text(encoding="utf-8").splitlines(), start=1):
            stripped = raw.strip()
            if not stripped or stripped.startswith("#"):
                continue
            patterns.append((f"external banned pattern #{idx}", re.compile(stripped, re.IGNORECASE)))

    return patterns


def scan_line(
    line: str,
    *,
    check_trailers: bool,
    dynamic_patterns: list[tuple[str, re.Pattern[str]]],
) -> str | None:
    if check_trailers and TRAILER_RE.search(line):
        return "forbidden commit/PR trailer (Co-authored-by / Signed-off-by / Made-with)"
    if check_trailers and BOT_IDENTITY_RE.search(line):
        return "forbidden bot identity"
    for match in USERS_PATH_RE.finditer(line):
        if match.group(1).lower() not in ALLOWED_USERS_SEGMENTS:
            return "personal /Users/<redacted> path"
    if VOLUMES_PATH_RE.search(line):
        return "personal /Volumes/<redacted> path"
    for match in VAR_FOLDERS_RE.finditer(line):
        if match.group(1).lower() not in ALLOWED_VAR_FOLDERS_SEGMENTS:
            return "personal /private/var/folders/<redacted> path"
    if DEV_TEAM_RE.search(line):
        return "non-empty DEVELOPMENT_TEAM assignment"
    for label, pat in dynamic_patterns:
        if pat.search(line):
            return f"matched {label} (<redacted>)"
    return None


def scan_text(
    text: str,
    source_label: str,
    *,
    check_trailers: bool,
    dynamic_patterns: list[tuple[str, re.Pattern[str]]],
) -> list[str]:
    errors: list[str] = []
    for lineno, line in enumerate(text.splitlines(), start=1):
        reason = scan_line(line, check_trailers=check_trailers, dynamic_patterns=dynamic_patterns)
        if reason is not None:
            errors.append(f"{source_label}:{lineno}: {reason}")
    return errors


def scan_diff_text(
    diff_text: str,
    label_prefix: str,
    dynamic_patterns: list[tuple[str, re.Pattern[str]]],
) -> list[str]:
    errors: list[str] = []
    current_file = "<diff>"
    for raw in diff_text.splitlines():
        if raw.startswith("+++ b/"):
            current_file = raw[6:]
            continue
        if not raw.startswith("+") or raw.startswith("+++"):
            continue
        added = raw[1:]
        reason = scan_line(added, check_trailers=False, dynamic_patterns=dynamic_patterns)
        if reason is not None:
            errors.append(f"{label_prefix}{current_file}: {reason}")
    return errors


def is_allowed_committer(committer: str, *, allow_github: bool) -> bool:
    return committer == REQUIRED_GIT_IDENTITY or (allow_github and committer == GITHUB_WEB_FLOW_COMMITTER)


def check_commit_range(
    repo: Path,
    rev_args: list[str],
    *,
    require_signature: bool,
    dynamic_patterns: list[tuple[str, re.Pattern[str]]],
) -> list[str]:
    errors: list[str] = []
    revs = run_git(repo, ["rev-list", *rev_args], check=False)
    if revs.returncode != 0:
        return errors
    for sha in [s.strip() for s in revs.stdout.splitlines() if s.strip()]:
        short = sha[:10]
        meta = run_git(repo, ["log", "-1", "--format=%an <%ae>|%cn <%ce>", sha]).stdout.strip()
        parts = meta.split("|", 1)
        author = parts[0] if parts else ""
        committer = parts[1] if len(parts) > 1 else ""
        if author != REQUIRED_GIT_IDENTITY:
            errors.append(f"commit {short}: author must be '{REQUIRED_GIT_IDENTITY}'")
        if not is_allowed_committer(committer, allow_github=not require_signature):
            errors.append(f"commit {short}: committer must be '{REQUIRED_GIT_IDENTITY}'")
        if require_signature:
            raw_commit = run_git(repo, ["cat-file", "commit", sha]).stdout
            if not any(line.startswith("gpgsig ") for line in raw_commit.splitlines()):
                errors.append(f"commit {short}: missing SSH gpgsig signature")
        body = run_git(repo, ["log", "-1", "--format=%B", sha]).stdout
        errors.extend(
            scan_text(body, f"commit {short} message", check_trailers=True, dynamic_patterns=dynamic_patterns)
        )
        diff = run_git(repo, ["show", "--format=", "-U0", sha]).stdout
        errors.extend(scan_diff_text(diff, f"commit {short}:", dynamic_patterns))
    return errors


def check_repo(repo: Path, dynamic_patterns: list[tuple[str, re.Pattern[str]]]) -> list[str]:
    errors: list[str] = []
    tracked = run_git(repo, ["ls-files", "-z"]).stdout.split("\0")
    for rel in tracked:
        if not rel:
            continue
        path = repo / rel
        if not path.is_file():
            continue
        try:
            text = path.read_text(encoding="utf-8")
        except UnicodeDecodeError:
            continue
        errors.extend(scan_text(text, rel, check_trailers=False, dynamic_patterns=dynamic_patterns))

    for diff_args in (["diff", "--cached", "-U0"], ["diff", "-U0"]):
        diff_out = run_git(repo, diff_args, check=False).stdout
        errors.extend(scan_diff_text(diff_out, "working-tree:", dynamic_patterns))

    has_origin_main = run_git(repo, ["rev-parse", "--verify", "origin/main"], check=False).returncode == 0
    if has_origin_main:
        errors.extend(
            check_commit_range(
                repo,
                ["origin/main..HEAD"],
                require_signature=False,
                dynamic_patterns=dynamic_patterns,
            )
        )
    return errors


def check_pre_push(repo: Path, dynamic_patterns: list[tuple[str, re.Pattern[str]]]) -> list[str]:
    errors: list[str] = []
    has_origin_main = run_git(repo, ["rev-parse", "--verify", "origin/main"], check=False).returncode == 0
    for line in sys.stdin.read().splitlines():
        fields = line.strip().split()
        if len(fields) != 4:
            continue
        _local_ref, local_oid, _remote_ref, remote_oid = fields
        if local_oid == ZERO_OID:
            continue
        if remote_oid != ZERO_OID:
            rev_args = [local_oid, f"^{remote_oid}"]
            if has_origin_main:
                rev_args.append("^origin/main")
        elif has_origin_main:
            mb = run_git(repo, ["merge-base", "origin/main", local_oid], check=False)
            base = mb.stdout.strip() if mb.returncode == 0 else ""
            rev_args = [f"{base}..{local_oid}"] if base else [local_oid]
        else:
            rev_args = [f"{local_oid}~1..{local_oid}"]
        errors.extend(
            check_commit_range(
                repo,
                rev_args,
                require_signature=True,
                dynamic_patterns=dynamic_patterns,
            )
        )
    return errors


def run_self_test() -> None:
    synth_dynamic = [("synth hostname", re.compile(r"\bPrivateBox42\b", re.IGNORECASE))]
    assert scan_line("clean text ~/path/to/Quantap", check_trailers=True, dynamic_patterns=synth_dynamic) is None
    assert scan_line("fixture /Users/someone/src", check_trailers=False, dynamic_patterns=synth_dynamic) is None
    assert scan_line("rule `/Users/<name>/…` and `/Volumes/…`", check_trailers=False, dynamic_patterns=synth_dynamic) is None
    assert scan_line("fixture /private/var/folders/xx", check_trailers=False, dynamic_patterns=synth_dynamic) is None
    assert scan_line("DEVELOPMENT_TEAM = ", check_trailers=False, dynamic_patterns=synth_dynamic) is None

    assert scan_line("path /" + "Users/alice/Quantap", check_trailers=False, dynamic_patterns=synth_dynamic) is not None
    assert (
        scan_line("mount /" + "Volumes/ExternalSSD/Quantap", check_trailers=False, dynamic_patterns=synth_dynamic)
        is not None
    )
    assert (
        scan_line("tmp /private/var/" + "folders/rz/abcd", check_trailers=False, dynamic_patterns=synth_dynamic)
        is not None
    )
    assert (
        scan_line("DEVELOPMENT_TEAM = " + "99ZZXX1122", check_trailers=False, dynamic_patterns=synth_dynamic)
        is not None
    )
    assert scan_line("Co-authored-by: Bot <bot@example.com>", check_trailers=True, dynamic_patterns=synth_dynamic) is not None
    assert scan_line("Signed-off-by: Someone <s@example.com>", check_trailers=True, dynamic_patterns=synth_dynamic) is not None
    assert scan_line("Made-with: Cursor", check_trailers=True, dynamic_patterns=synth_dynamic) is not None
    assert scan_line("host PrivateBox42 test", check_trailers=False, dynamic_patterns=synth_dynamic) is not None
    assert is_allowed_committer(REQUIRED_GIT_IDENTITY, allow_github=False)
    assert is_allowed_committer(GITHUB_WEB_FLOW_COMMITTER, allow_github=True)
    assert not is_allowed_committer(GITHUB_WEB_FLOW_COMMITTER, allow_github=False)
    assert not is_allowed_committer("Other <other@example.com>", allow_github=True)


def main() -> int:
    parser = argparse.ArgumentParser(description="Quantap fail-closed privacy & identity preflight")
    parser.add_argument("--commit-msg", help="Validate a git commit-msg file")
    parser.add_argument("--text-file", help="Validate a draft PR body/title text file before publishing")
    parser.add_argument("--stdin", action="store_true", help="Validate draft PR body/title text from stdin")
    parser.add_argument("--pre-push", action="store_true", help="Git pre-push hook mode (reads ref updates on stdin)")
    args, _unknown = parser.parse_known_args()

    run_self_test()
    repo = Path(__file__).resolve().parent.parent
    dynamic_patterns = discover_dynamic_patterns()

    if args.commit_msg:
        text = Path(args.commit_msg).read_text(encoding="utf-8")
        errors = scan_text(text, args.commit_msg, check_trailers=True, dynamic_patterns=dynamic_patterns)
    elif args.text_file:
        text = Path(args.text_file).read_text(encoding="utf-8")
        errors = scan_text(text, args.text_file, check_trailers=True, dynamic_patterns=dynamic_patterns)
    elif args.stdin:
        text = sys.stdin.read()
        errors = scan_text(text, "<stdin>", check_trailers=True, dynamic_patterns=dynamic_patterns)
    elif args.pre_push:
        errors = check_pre_push(repo, dynamic_patterns)
    else:
        print("privacy-preflight self-test: OK")
        errors = check_repo(repo, dynamic_patterns)
        if not errors:
            print("privacy-preflight: OK")

    if errors:
        for err in errors[:25]:
            print(f"privacy-preflight FAIL: {err}", file=sys.stderr)
        if len(errors) > 25:
            print(f"privacy-preflight FAIL: ... and {len(errors) - 25} more violation(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
