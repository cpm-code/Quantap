#!/usr/bin/env python3
"""Flag unguarded signed-capacity casts in Quantap/Audio/Native/.

Usage:
  scripts/check-signed-cap-casts.py
  scripts/check-signed-cap-casts.py --self-test
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

from gate_lib import (
    ROOT,
    iter_tree_files,
    line_of,
    rel_posix,
    run_gate_main,
    strip_cpp_preserve_offsets,
)

NATIVE_ROOT = ROOT / "Quantap" / "Audio" / "Native"
NATIVE_SUFFIXES = frozenset({".c", ".cpp", ".h", ".hpp", ".m", ".mm"})

CAP_PARAM_NAMES = r"(?:cap|out_cap|outCap|buf_cap|bufCap|max_len|maxLen|destCap|dstCap|capacity)"
FUNC_SIG_RE = re.compile(
    r"(?:^|[;\n{}])\s*(?:extern\s+\"C\"\s+)?(?:static\s+|inline\s+|constexpr\s+|consteval\s+|__attribute__\s*\(\([^)]*\)\)\s*)*"
    r"[A-Za-z_][A-Za-z0-9_:\s*&<>]*?\b([A-Za-z_][A-Za-z0-9_]*)\s*\(([^;{}]*?)\)\s*(?:const\s+|noexcept\s+|QUANTAP_RT\s+)*(?:\[\[[^\]]*\]\]\s*)?\{"
)
CAP_PARAM_RE = re.compile(
    rf"\b(?:const\s+)?(?:std::)?(?:int|int32_t)\s+({CAP_PARAM_NAMES})\b(?!\s*[=\[])"
)
SAFE_WRAPPER_RE = re.compile(
    r"\b(?:copyCStrSigned|copyCStrViewSigned|formatIntoSigned|formatIntoCheckedSigned|copyCStrNeed|copyBytesNeed)\s*\("
)
CONTROL_KEYWORDS = frozenset({"if", "for", "while", "switch", "catch", "else"})


def _find_matching_brace(text: str, open_idx: int) -> int:
    depth = 0
    for i in range(open_idx, len(text)):
        ch = text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _build_use_patterns(param: str) -> list[tuple[str, re.Pattern[str]]]:
    p = re.escape(param)
    expr = rf"{p}(?:\s*-\s*[1-9]\d*)?"
    return [
        ("static_cast<size_t>", re.compile(rf"\bstatic_cast\s*<\s*(?:std::)?size_t\s*>\s*\(\s*{expr}\s*\)")),
        ("size_t()", re.compile(rf"(?<!\w)(?:std::)?size_t\s*\(\s*{expr}\s*\)")),
        ("(size_t)", re.compile(rf"\(\s*(?:std::)?size_t\s*\)\s*(?:{p}\b|\(\s*{expr}\s*\))")),
        ("std::span", re.compile(rf"\bstd::span\s*(?:<[^>]*>)?(?:\s+[A-Za-z_][A-Za-z0-9_]*)?\s*[({{][^;{{}}]*,\s*{expr}\s*[)}}]")),
        ("snprintf", re.compile(rf"\bsnprintf\s*\([^,]+,\s*{expr}\s*,")),
        ("vsnprintf", re.compile(rf"\bvsnprintf\s*\([^,]+,\s*{expr}\s*,")),
        ("memcpy", re.compile(rf"\bmemcpy\s*\([^,]+,[^,]+,\s*{expr}\s*\)")),
        ("memset", re.compile(rf"\bmemset\s*\([^,]+,[^,]+,\s*{expr}\s*\)")),
        ("memmove", re.compile(rf"\bmemmove\s*\([^,]+,[^,]+,\s*{expr}\s*\)")),
        ("memcmp", re.compile(rf"\bmemcmp\s*\([^,]+,[^,]+,\s*{expr}\s*\)")),
        ("strncpy", re.compile(rf"\bstrncpy\s*\([^,]+,[^,]+,\s*{expr}\s*\)")),
    ]


def _build_neg_guard_pattern(param: str) -> re.Pattern[str]:
    p = re.escape(param)
    return re.compile(rf"(?:\b{p}\s*(<=|<)\s*(\d+)\b|\b(\d+)\s*(>=|>)\s*{p}\b)")


def _build_pos_guard_pattern(param: str) -> re.Pattern[str]:
    p = re.escape(param)
    return re.compile(rf"(?:\b{p}\s*(>|>=)\s*(\d+)\b|\b(\d+)\s*(<|<=)\s*{p}\b)")


def _matches_neg_guard(cond: str, neg_re: re.Pattern[str], min_sub: int) -> bool:
    for m in neg_re.finditer(cond):
        if m.group(1) is not None:
            op, bound = m.group(1), int(m.group(2))
            if op == "<=" and bound >= min_sub - 1:
                return True
            if op == "<" and bound >= min_sub:
                return True
        else:
            bound, op = int(m.group(3)), m.group(4)
            if op == ">=" and bound >= min_sub - 1:
                return True
            if op == ">" and bound >= min_sub:
                return True
    return False


def _matches_pos_guard(cond: str, pos_re: re.Pattern[str], min_sub: int) -> bool:
    for m in pos_re.finditer(cond):
        if m.group(1) is not None:
            op, bound = m.group(1), int(m.group(2))
            if op == ">" and bound >= min_sub - 1:
                return True
            if op == ">=" and bound >= min_sub:
                return True
        else:
            bound, op = int(m.group(3)), m.group(4)
            if op == "<" and bound >= min_sub - 1:
                return True
            if op == "<=" and bound >= min_sub:
                return True
    return False


def _has_top_level_exit(block_text: str, exit_re: re.Pattern[str]) -> bool:
    """True only when block_text contains an unconditional top-level exit statement."""
    brace_depth = 0
    paren_depth = 0
    stmt_start = 0
    for i, ch in enumerate(block_text):
        if ch == "(":
            paren_depth += 1
        elif ch == ")" and paren_depth > 0:
            paren_depth -= 1
        elif ch == "{":
            brace_depth += 1
        elif ch == "}" and brace_depth > 0:
            brace_depth -= 1
            if brace_depth == 0 and not exit_re.match(block_text[stmt_start:i].lstrip()):
                stmt_start = i + 1
        elif ch == ";" and brace_depth == 0 and paren_depth == 0:
            stmt = block_text[stmt_start:i].lstrip()
            if exit_re.match(stmt):
                return True
            stmt_start = i + 1
    if brace_depth == 0 and paren_depth == 0:
        tail = block_text[stmt_start:].lstrip()
        if exit_re.match(tail):
            return True
    return False


def _match_paren_forward(text: str, open_idx: int) -> int:
    depth = 0
    for i in range(open_idx, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _has_dominating_guard(body: str, pos: int, param: str, min_sub: int = 0) -> bool:
    neg_re = _build_neg_guard_pattern(param)
    pos_re = _build_pos_guard_pattern(param)
    exit_re = re.compile(r"\b(?:return|continue|break|throw|goto)\b")
    if_re = re.compile(r"\bif\s*\(")

    # Track open scopes as (open_brace_idx, is_pos_guard_for_param).
    # Negative early-exit guards only dominate `pos` when located at an enclosing
    # scope whose sibling execution falls through directly to `pos`.
    depths: list[tuple[int, bool]] = [(0, False)]
    # Pending `if (cond)` header that hasn't opened `{` yet: (cond, cond_end, scope_depth).
    pending_ifs: list[tuple[str, int, int]] = []
    # Positions where a completed `if (neg_guard) { ... exit; }` finished at depth d.
    dominating_exits: set[int] = set()

    i = 0
    n = min(pos, len(body))
    while i < n:
        ch = body[i]
        if ch == "{":
            is_pos = False
            if pending_ifs and pending_ifs[-1][2] == len(depths):
                cond, _, _ = pending_ifs.pop()
                # Check if this `{ ... }` block closes before `pos` with an exit.
                close_idx = _find_matching_brace(body, i)
                if close_idx != -1 and close_idx < pos:
                    block_text = body[i + 1 : close_idx]
                    if (
                        _matches_neg_guard(cond, neg_re, min_sub)
                        and "&&" not in cond
                        and _has_top_level_exit(block_text, exit_re)
                        and not re.match(r"\s*else\b", body[close_idx + 1 :])
                    ):
                        dominating_exits.add(len(depths))
                elif close_idx != -1 and close_idx >= pos and _matches_pos_guard(cond, pos_re, min_sub) and "||" not in cond:
                    is_pos = True
            depths.append((i, is_pos))
            i += 1
            continue
        if ch == "}":
            if len(depths) > 1:
                depths.pop()
            # Drop any dominating exit recorded at a deeper closed scope.
            dominating_exits = {d for d in dominating_exits if d <= len(depths)}
            i += 1
            continue
        m = if_re.match(body, i)
        if m and (i == 0 or not (body[i - 1].isalnum() or body[i - 1] == "_")):
            open_p = m.end() - 1
            close_p = _match_paren_forward(body, open_p)
            if close_p != -1 and close_p < pos:
                cond = body[open_p + 1 : close_p]
                after = body[close_p + 1 :]
                after_stripped = after.lstrip()
                ws_len = len(after) - len(after_stripped)
                stmt_start = close_p + 1 + ws_len
                if after_stripped.startswith("{"):
                    pending_ifs.append((cond, close_p, len(depths)))
                else:
                    semi = body.find(";", stmt_start)
                    if semi != -1 and semi < pos:
                        stmt = body[stmt_start : semi + 1]
                        if _matches_neg_guard(cond, neg_re, min_sub) and "&&" not in cond and exit_re.match(stmt.lstrip()):
                            dominating_exits.add(len(depths))
                    elif (semi == -1 or semi >= pos) and _matches_pos_guard(cond, pos_re, min_sub) and "||" not in cond:
                        return True
                i = close_p + 1
                continue
        # Handle `if (cap <= 0) { ... } else { ... pos ... }` by scanning `else` right after a closing brace.
        if ch == "e" and body.startswith("else", i) and (i == 0 or not (body[i - 1].isalnum() or body[i - 1] == "_")):
            prev = body[:i].rstrip()
            if prev.endswith("}"):
                open_b = _find_matching_brace_back(body, len(prev) - 1)
                if open_b != -1:
                    cond_hdr = body[:open_b].rstrip()
                    if cond_hdr.endswith(")"):
                        open_p = _match_paren_back(cond_hdr, len(cond_hdr) - 1)
                        if open_p != -1 and re.search(r"\bif\s*$", cond_hdr[:open_p]):
                            cond = cond_hdr[open_p + 1 : -1]
                            after = body[i + 4 :]
                            after_ws = after.lstrip()
                            if after_ws.startswith("{"):
                                else_open = i + 4 + (len(after) - len(after_ws))
                                else_close = _find_matching_brace(body, else_open)
                                if else_close >= pos and _matches_neg_guard(cond, neg_re, min_sub) and "&&" not in cond:
                                    return True
        i += 1

    if any(is_pos for _, is_pos in depths):
        return True
    return bool(dominating_exits)


def _find_matching_brace_back(text: str, close_idx: int) -> int:
    depth = 0
    for i in range(close_idx, -1, -1):
        if text[i] == "}":
            depth += 1
        elif text[i] == "{":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _match_paren_back(text: str, close_idx: int) -> int:
    depth = 0
    for i in range(close_idx, -1, -1):
        if text[i] == ")":
            depth += 1
        elif text[i] == "(":
            depth -= 1
            if depth == 0:
                return i
    return -1


def _enclosing_stmt_uses_safe_wrapper(body: str, pos: int) -> bool:
    line_start = body.rfind("\n", 0, pos) + 1
    stmt_start = max(body.rfind(";", 0, pos) + 1, line_start)
    prefix = body[stmt_start:pos]
    return SAFE_WRAPPER_RE.search(prefix) is not None


def _has_earlier_guard(body: str, pos: int, param: str, min_sub: int = 0) -> bool:
    if _has_dominating_guard(body, pos, param, min_sub=min_sub):
        return True
    prefix = body[:pos]
    p = re.escape(param)
    ternary_re = re.compile(rf"\b{p}\s*>\s*(\d+)\s*\?[^;]*$")
    tm = ternary_re.search(prefix)
    if tm and int(tm.group(1)) >= min_sub - 1:
        return True
    return _enclosing_stmt_uses_safe_wrapper(body, pos)


def scan_text(rel: str, text: str) -> list[str]:
    errors: list[str] = []
    stripped = strip_cpp_preserve_offsets(text)
    for m in FUNC_SIG_RE.finditer(stripped):
        fn_name = m.group(1)
        if fn_name in CONTROL_KEYWORDS:
            continue
        params_text = m.group(2)
        cap_params = [pm.group(1) for pm in CAP_PARAM_RE.finditer(params_text)]
        if not cap_params:
            continue
        open_brace = m.end() - 1
        close_brace = _find_matching_brace(stripped, open_brace)
        if close_brace < 0:
            continue
        body = stripped[open_brace : close_brace + 1]
        for param in dict.fromkeys(cap_params):
            sub_re = re.compile(rf"\b{re.escape(param)}\s*-\s*([1-9]\d*)\b")
            for kind, use_re in _build_use_patterns(param):
                for um in use_re.finditer(body):
                    sub_m = sub_re.search(um.group(0))
                    min_sub = int(sub_m.group(1)) if sub_m else 0
                    if not _has_earlier_guard(body, um.start(), param, min_sub=min_sub):
                        abs_idx = open_brace + um.start()
                        errors.append(
                            f"{rel}:{line_of(text, abs_idx)}: unguarded signed cap '{param}' in {kind} inside {fn_name}()"
                        )
    return errors


def scan(files: list[Path] | None = None) -> list[str]:
    errors: list[str] = []
    if files is None:
        paths = [
            p
            for p in sorted(iter_tree_files(("Quantap/Audio/Native",), suffixes=NATIVE_SUFFIXES, skip_dot_components=True))
            if "/NativeTests/" not in f"/{rel_posix(p)}/" and "/ThirdParty/" not in f"/{rel_posix(p)}/"
        ]
    else:
        paths = files
    for path in paths:
        rel = rel_posix(path)
        text = path.read_text(encoding="utf-8", errors="replace")
        errors.extend(scan_text(rel, text))
    return errors


def self_test() -> int:
    bad_cast = """
int foo(char* out, int cap) {
    return snprintf(out, static_cast<std::size_t>(cap), "hi");
}
"""
    assert len(scan_text("bad.cpp", bad_cast)) == 1

    bad_span = """
void bar(char* out, int32_t outCap) {
    std::span<char> s(out, outCap);
    (void)s;
}
"""
    assert len(scan_text("bad_span.cpp", bad_span)) == 1

    bad_memcpy = """
void baz(void* dst, const void* src, int max_len) {
    std::memcpy(dst, src, max_len);
}
"""
    assert len(scan_text("bad_memcpy.cpp", bad_memcpy)) == 1

    bad_late_guard = """
int late(char* out, int cap) {
    const int n = snprintf(out, cap, "hi");
    if (cap <= 0) return -1;
    return n;
}
"""
    assert len(scan_text("late.cpp", bad_late_guard)) == 1

    bad_eq_zero_guard = """
int eq_zero(char* out, int cap) {
    if (cap == 0) return -1;
    return snprintf(out, static_cast<size_t>(cap), "hi");
}
"""
    assert len(scan_text("eq_zero.cpp", bad_eq_zero_guard)) == 1

    good_guard = """
int ok(char* out, int cap) {
    if (out == nullptr || cap <= 0) return -1;
    return snprintf(out, static_cast<size_t>(cap), "hi");
}
"""
    assert not scan_text("ok.cpp", good_guard)

    good_if = """
void ok_if(char* out, int out_cap) {
    if (out_cap > 0) {
        std::memset(out, 0, static_cast<std::size_t>(out_cap));
    }
}
"""
    assert not scan_text("ok_if.cpp", good_if)

    good_ternary = """
size_t ok_tern(int cap) {
    return cap > 0 ? static_cast<size_t>(cap) : 0;
}
"""
    assert not scan_text("ok_tern.cpp", good_ternary)

    good_wrapper = """
void ok_wrap(char* out, int cap) {
    copyCStrSigned(out, cap, "hi");
}
"""
    assert not scan_text("ok_wrap.cpp", good_wrapper)

    good_unsigned = """
int ok_unsigned(char* out, size_t cap) {
    return snprintf(out, cap, "hi");
}
"""
    assert not scan_text("ok_unsigned.cpp", good_unsigned)

    bad_rt_memset = """
void rt_zero(char* out, int destCap) QUANTAP_RT {
    std::memset(out, 0, destCap);
}
"""
    assert len(scan_text("bad_rt.cpp", bad_rt_memset)) == 1

    bad_vsnprintf = """
int fmt_v(char* out, int capacity, const char* fmt, va_list ap) {
    return vsnprintf(out, capacity, fmt, ap);
}
"""
    assert len(scan_text("bad_vsn.cpp", bad_vsnprintf)) == 1

    bad_sub_cast = """
void sub_cast(char* dst, const char* src, int cap) {
    std::strncpy(dst, src, static_cast<size_t>(cap - 1));
}
"""
    assert len(scan_text("bad_sub_cast.cpp", bad_sub_cast)) == 1

    bad_sub_snprintf = """
int sub_sn(char* out, int cap) {
    return snprintf(out, cap - 1, "hi");
}
"""
    assert len(scan_text("bad_sub_sn.cpp", bad_sub_snprintf)) == 1

    bad_sub_memcpy = """
void sub_mc(void* dst, const void* src, int cap) {
    std::memcpy(dst, src, cap - 1);
}
"""
    assert len(scan_text("bad_sub_mc.cpp", bad_sub_memcpy)) == 1

    bad_nondom_branch = """
int nondom(char* out, int cap, int flag) {
    if (flag) {
        if (cap <= 0) return -1;
    }
    return snprintf(out, cap, "hi");
}
"""
    assert len(scan_text("nondom.cpp", bad_nondom_branch)) == 1

    bad_nondom_pos = """
int nondom_pos(char* out, int cap) {
    if (cap > 0) {
        out[0] = 0;
    }
    return snprintf(out, cap, "hi");
}
"""
    assert len(scan_text("nondom_pos.cpp", bad_nondom_pos)) == 1

    good_else_branch = """
int else_ok(char* out, int cap) {
    if (cap <= 0) {
        return -1;
    } else {
        return snprintf(out, static_cast<size_t>(cap - 1), "hi");
    }
}
"""
    assert not scan_text("else_ok.cpp", good_else_branch)

    bad_sub_lt_zero = """
int sub_lt_zero(char* out, int cap) {
    if (cap < 0) return -1;
    return snprintf(out, static_cast<size_t>(cap - 1), "hi");
}
"""
    assert len(scan_text("sub_lt_zero.cpp", bad_sub_lt_zero)) == 1

    bad_sub_ge_zero = """
int sub_ge_zero(char* out, int cap) {
    if (cap >= 0) {
        return snprintf(out, static_cast<size_t>(cap - 1), "hi");
    }
    return -1;
}
"""
    assert len(scan_text("sub_ge_zero.cpp", bad_sub_ge_zero)) == 1

    good_sub_gt_zero = """
int sub_gt_zero(char* out, int cap) {
    if (cap > 0) {
        return snprintf(out, static_cast<size_t>(cap - 1), "hi");
    }
    return -1;
}
"""
    assert not scan_text("sub_gt_zero.cpp", good_sub_gt_zero)

    bad_nested_exit_if = """
int nested_if(char* out, int cap, int flag) {
    if (cap <= 0) {
        if (flag) return -1;
    }
    return snprintf(out, static_cast<size_t>(cap), "hi");
}
"""
    assert len(scan_text("nested_if.cpp", bad_nested_exit_if)) == 1

    bad_nested_exit_loop = """
int nested_loop(char* out, int cap, int n) {
    if (cap <= 0) {
        for (int i = 0; i < n; ++i) break;
    }
    return snprintf(out, static_cast<size_t>(cap), "hi");
}
"""
    assert len(scan_text("nested_loop.cpp", bad_nested_exit_loop)) == 1

    good_top_level_exit = """
int top_exit(char* out, int cap, int flag) {
    if (cap <= 0) {
        if (flag) {
            out[0] = 0;
        }
        return -1;
    }
    return snprintf(out, static_cast<size_t>(cap), "hi");
}
"""
    assert not scan_text("top_exit.cpp", good_top_level_exit)

    good_brace_init_return = """
struct R {};
R brace_ret(char* out, int cap) {
    if (cap <= 0) {
        return R{};
    }
    (void)snprintf(out, static_cast<size_t>(cap), "hi");
    return R{};
}
"""
    assert not scan_text("brace_ret.cpp", good_brace_init_return)

    return 0


def main() -> int:
    return run_gate_main(
        "check-signed-cap-casts",
        scan,
        self_test_fn=self_test,
        description=__doc__,
        supports_list=True,
    )


if __name__ == "__main__":
    sys.exit(main())
