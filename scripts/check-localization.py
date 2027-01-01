#!/usr/bin/env python3
"""Verify Quantap/Localizable.xcstrings stays valid, unstale, and en-GB complete.

Checks:
  1. Valid JSON with a ``strings`` mapping.
  2. Zero keys marked ``extractionState == "stale"``.
  3. Every translatable key defines a ``translated`` ``en-GB`` stringUnit with
     a non-empty value (unless the key itself is empty).

Usage:
  scripts/check-localization.py
  scripts/check-localization.py --catalog <path>
  scripts/check-localization.py --self-test
"""

from __future__ import annotations

import argparse
import json
import sys
import tempfile
from pathlib import Path

from gate_lib import ROOT

DEFAULT_CATALOG = ROOT / "Quantap" / "Localizable.xcstrings"
REQUIRED_LOCALE = "en-GB"


def check_catalog(path: Path) -> tuple[int, list[str]]:
    """Return (key_count, errors)."""
    if not path.is_file():
        return 0, [f"catalog not found: {path}"]
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        return 0, [f"invalid JSON in {path}: {exc}"]
    if not isinstance(data, dict) or not isinstance(data.get("strings"), dict):
        return 0, [f"missing top-level 'strings' object in {path}"]

    strings: dict[str, object] = data["strings"]
    stale: list[str] = []
    missing_locale: list[str] = []
    untranslated: list[str] = []
    empty_value: list[str] = []

    for key, entry in strings.items():
        if not isinstance(entry, dict):
            missing_locale.append(key)
            continue
        if entry.get("extractionState") == "stale":
            stale.append(key)
        if entry.get("shouldTranslate") is False:
            continue
        locs = entry.get("localizations")
        loc_entry = locs.get(REQUIRED_LOCALE) if isinstance(locs, dict) else None
        unit = loc_entry.get("stringUnit") if isinstance(loc_entry, dict) else None
        if not isinstance(unit, dict) or not isinstance(unit.get("value"), str):
            missing_locale.append(key)
            continue
        if unit.get("state") != "translated":
            untranslated.append(key)
        elif key != "" and unit["value"] == "":
            empty_value.append(key)

    errors: list[str] = []
    if stale:
        sample = ", ".join(repr(k) for k in stale[:5])
        errors.append(f"{len(stale)} stale key(s) in {path.name}: {sample}")
    if missing_locale:
        sample = ", ".join(repr(k) for k in missing_locale[:5])
        errors.append(
            f"{len(missing_locale)} key(s) missing {REQUIRED_LOCALE} localization: {sample}"
        )
    if untranslated:
        sample = ", ".join(repr(k) for k in untranslated[:5])
        errors.append(
            f"{len(untranslated)} key(s) with non-translated {REQUIRED_LOCALE} state: {sample}"
        )
    if empty_value:
        sample = ", ".join(repr(k) for k in empty_value[:5])
        errors.append(
            f"{len(empty_value)} key(s) with empty {REQUIRED_LOCALE} value: {sample}"
        )
    return len(strings), errors


def self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)

        good = root / "good.xcstrings"
        good.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {
                        "Hello": {
                            "localizations": {
                                "en-GB": {
                                    "stringUnit": {"state": "translated", "value": "Hello"}
                                }
                            }
                        }
                    },
                }
            ),
            encoding="utf-8",
        )
        count, errs = check_catalog(good)
        assert count == 1 and not errs, f"expected pass, got {errs}"

        stale = root / "stale.xcstrings"
        stale.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {
                        "Old": {
                            "extractionState": "stale",
                            "localizations": {
                                "en-GB": {
                                    "stringUnit": {"state": "translated", "value": "Old"}
                                }
                            },
                        }
                    },
                }
            ),
            encoding="utf-8",
        )
        _, errs = check_catalog(stale)
        assert len(errs) == 1 and "stale" in errs[0], f"expected stale error, got {errs}"

        missing = root / "missing.xcstrings"
        missing.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {"Untranslated": {}},
                }
            ),
            encoding="utf-8",
        )
        _, errs = check_catalog(missing)
        assert len(errs) == 1 and REQUIRED_LOCALE in errs[0], (
            f"expected missing {REQUIRED_LOCALE} error, got {errs}"
        )

        bad_json = root / "bad.xcstrings"
        bad_json.write_text("{not json", encoding="utf-8")
        _, errs = check_catalog(bad_json)
        assert len(errs) == 1 and "invalid JSON" in errs[0], f"expected JSON error, got {errs}"

        needs_review = root / "review.xcstrings"
        needs_review.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {
                        "Draft": {
                            "localizations": {
                                "en-GB": {
                                    "stringUnit": {"state": "needs_review", "value": "Draft"}
                                }
                            }
                        }
                    },
                }
            ),
            encoding="utf-8",
        )
        _, errs = check_catalog(needs_review)
        assert len(errs) == 1 and "non-translated" in errs[0], (
            f"expected state error, got {errs}"
        )

        empty_val = root / "empty.xcstrings"
        empty_val.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {
                        "Blank": {
                            "localizations": {
                                "en-GB": {
                                    "stringUnit": {"state": "translated", "value": ""}
                                }
                            }
                        }
                    },
                }
            ),
            encoding="utf-8",
        )
        _, errs = check_catalog(empty_val)
        assert len(errs) == 1 and "empty" in errs[0], f"expected empty value error, got {errs}"

        skip_translate = root / "skip.xcstrings"
        skip_translate.write_text(
            json.dumps(
                {
                    "sourceLanguage": "en",
                    "version": "1.0",
                    "strings": {
                        "%@": {"shouldTranslate": False},
                    },
                }
            ),
            encoding="utf-8",
        )
        count, errs = check_catalog(skip_translate)
        assert count == 1 and not errs, f"expected shouldTranslate=false pass, got {errs}"

    print("check-localization: self-test OK")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args(argv)

    if args.self_test:
        return self_test()

    count, errors = check_catalog(args.catalog)
    if errors:
        for err in errors:
            print(f"check-localization: FAIL: {err}", file=sys.stderr)
        return 1
    print(f"check-localization: OK ({count} keys, 0 stale, 100% {REQUIRED_LOCALE})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
