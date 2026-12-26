#!/usr/bin/env python3
"""Deterministic static checker for the AI Usage Monitor website.

Stdlib only. Run from the website directory:

    python3 check.py

Exits 0 on success with a short summary, non-zero with a list of failures.
"""

from __future__ import annotations

import html
import os
import re
import sys
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parent

REQUIRED_FILES = [
    "index.html",
    "pl/index.html",
    "404.html",
    "robots.txt",
    "_headers",
    "DESIGN.md",
    "logo.svg",
    "favicon.svg",
    "favicon.ico",
    "icon-16.png",
    "icon-32.png",
    "icon-48.png",
    "apple-touch-icon.png",
    "icon-192.png",
    "icon-512.png",
    "og-image.png",
    "install.sh",
    "fonts/inter-latin-ext-wght-normal.woff2",
    "fonts/inter-latin-wght-normal.woff2",
    "fonts/jetbrains-mono-latin-ext-wght-normal.woff2",
    "fonts/jetbrains-mono-latin-wght-normal.woff2",
    "fonts/LICENSE-inter.txt",
    "fonts/LICENSE-jetbrains-mono.txt",
]

HTML_PAGES = ["index.html", "pl/index.html", "404.html"]
EXPECTED_CANONICAL = {
    "index.html": "https://aiusage.atomcode.pl/",
    "pl/index.html": "https://aiusage.atomcode.pl/pl/",
    "404.html": "https://aiusage.atomcode.pl/404.html",
}

ATTR_RE = re.compile(r"""\b(href|src)\s*=\s*(?:"([^"]*)"|'([^']*)')""", re.I)
ID_RE = re.compile(r"""\bid\s*=\s*(?:"([^"]*)"|'([^']*)')""", re.I)
CSS_URL_RE = re.compile(r"""url\(\s*(["']?)([^"')]+)\1\s*\)""", re.I)
SECTION_ID_RE = re.compile(r"""<section\b[^>]*\bid\s*=\s*["']([^"']+)["']""", re.I)
H1_RE = re.compile(r"<h1\b", re.I)
ROBOTS_RE = re.compile(
    r"""<meta\s+name=["']robots["']\s+content=["']noindex,\s*nofollow["']""", re.I
)
LANG_RE = re.compile(r"""<html\b[^>]*\blang\s*=\s*["'](en|pl)["']""", re.I)
CANONICAL_RE = re.compile(
    r"""<link\b[^>]*\brel\s*=\s*["']canonical["'][^>]*\bhref\s*=\s*["']([^"']+)["']""",
    re.I,
)


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def local_target(page_rel: str, raw: str) -> Path | None:
    """Resolve a site-relative or page-relative URL to a filesystem path."""
    raw = html.unescape(raw.strip())
    if not raw:
        return None
    parts = urlsplit(raw)
    if parts.scheme or raw.startswith("//"):
        return None
    path = unquote(parts.path)
    if not path:
        return None
    if path.startswith("/"):
        target = ROOT / path.lstrip("/")
    else:
        target = ROOT / page_rel
        target = target.parent / path
    target = Path(os.path.normpath(str(target)))
    if path.endswith("/") or target.is_dir():
        target = target / "index.html"
    return target


def main() -> int:
    errors: list[str] = []

    # 1. Required files.
    for rel in REQUIRED_FILES:
        if not (ROOT / rel).is_file():
            errors.append(f"missing required file: {rel}")

    html_files = [p for p in HTML_PAGES if (ROOT / p).is_file()]
    contents = {p: read(ROOT / p) for p in html_files}

    # Per-page checks: metadata, anchors, local resources, forbidden CSS.
    section_ids: dict[str, set[str]] = {}
    link_count = 0
    for rel, text in contents.items():
        ids = {m.group(1) or m.group(2) for m in ID_RE.finditer(text)}
        section_ids[rel] = set(SECTION_ID_RE.findall(text))

        if not ROBOTS_RE.search(text):
            errors.append(f"{rel}: missing or invalid noindex, nofollow robots meta")
        if not LANG_RE.search(text):
            errors.append(f"{rel}: missing html lang attribute (en/pl)")
        canon = CANONICAL_RE.search(text)
        expected = EXPECTED_CANONICAL.get(rel)
        if not canon:
            errors.append(f"{rel}: missing canonical link")
        elif canon.group(1).rstrip("/") != expected.rstrip("/"):
            errors.append(
                f"{rel}: canonical is {canon.group(1)!r}, expected {expected!r}"
            )
        h1s = len(H1_RE.findall(text))
        if h1s != 1:
            errors.append(f"{rel}: expected exactly one <h1>, found {h1s}")
        if not re.search(r"--color-bg\s*:\s*#101214", text, re.I):
            errors.append(f"{rel}: missing shared token block (--color-bg:#101214)")
        for lang in ("en", "pl", "x-default"):
            if not re.search(
                r"""<link\b[^>]*\brel\s*=\s*["']alternate["'][^>]*\bhreflang\s*=\s*["']"""
                + re.escape(lang)
                + r"""["']""",
                text,
                re.I,
            ):
                errors.append(f"{rel}: missing hreflang alternate for {lang}")
        if rel in ("index.html", "pl/index.html"):
            if not re.search(
                r"""<meta\s+property=["']og:image["']\s+content=["']https://aiusage\.atomcode\.pl/og-image\.png["']""",
                text,
                re.I,
            ):
                errors.append(f"{rel}: missing og:image metadata")
            if not re.search(
                r"""<meta\s+name=["']twitter:image["']\s+content=["']https://aiusage\.atomcode\.pl/og-image\.png["']""",
                text,
                re.I,
            ):
                errors.append(f"{rel}: missing twitter:image metadata")
            if not (ROOT / "og-image.png").is_file():
                errors.append("og-image.png missing")

        # 2. Anchors and local href/src resolution.
        for match in ATTR_RE.finditer(text):
            attr = match.group(1).lower()
            raw = match.group(2) if match.group(2) is not None else match.group(3)
            raw = html.unescape(raw.strip())
            if attr == "src":
                if re.match(r"^(?:https?:)?//", raw, re.I) or re.match(
                    r"^data:", raw, re.I
                ):
                    if re.match(r"^(?:https?:)?//", raw, re.I):
                        errors.append(f"{rel}: external src not allowed: {raw}")
                    continue
            else:
                link_count += 1
                if re.match(r"^(?:https?:|mailto:|tel:)", raw, re.I) or raw.startswith("//"):
                    continue
            parts = urlsplit(raw)
            if parts.fragment and (not parts.path or parts.scheme):
                if not parts.path and parts.fragment not in ids:
                    errors.append(
                        f"{rel}: anchor #{parts.fragment} has no matching id"
                    )
                continue
            if parts.fragment and not parts.scheme:
                target = local_target(rel, raw)
                if target is not None and target.resolve() == (ROOT / rel).resolve():
                    if parts.fragment not in ids:
                        errors.append(
                            f"{rel}: anchor #{parts.fragment} has no matching id"
                        )
                    continue
            target = local_target(rel, raw)
            if target is None:
                continue
            try:
                target.resolve().relative_to(ROOT)
            except ValueError:
                errors.append(f"{rel}: local reference escapes website/: {raw}")
                continue
            if not target.is_file():
                errors.append(f"{rel}: local reference does not resolve: {raw}")

        # CSS url() references (inline styles) must resolve locally.
        for match in CSS_URL_RE.finditer(text):
            raw = match.group(2).strip()
            if raw.startswith("data:") or raw.startswith("#"):
                continue
            if re.match(r"^(?:https?:)?//", raw, re.I):
                errors.append(f"{rel}: external CSS url() not allowed: {raw}")
                continue
            target = local_target(rel, raw)
            if target is not None and not target.is_file():
                errors.append(f"{rel}: CSS url() does not resolve: {raw}")

        # 5. No external resources / no external stylesheets or scripts.
        if re.search(r"<script\b[^>]*\bsrc\s*=", text, re.I):
            errors.append(f"{rel}: external/separate script src not allowed (inline JS only)")
        if re.search(
            r"<link\b[^>]*\brel\s*=\s*[\"']stylesheet[\"']", text, re.I
        ):
            errors.append(f"{rel}: stylesheet link not allowed (inline CSS only)")
        if re.search(r"<link\b[^>]*\bhref\s*=\s*[\"'](?:https?:)?//", text, re.I):
            for m in re.finditer(r"<link\b[^>]*>", text, re.I):
                tag = m.group(0)
                if re.search(r"\bhref\s*=\s*[\"'](?:https?:)?//", tag, re.I):
                    rel_match = re.search(r"\brel\s*=\s*[\"']([^\"']+)[\"']", tag, re.I)
                    rel_val = rel_match.group(1).lower() if rel_match else ""
                    if rel_val not in ("canonical", "alternate"):
                        errors.append(
                            f"{rel}: external <link> resource not allowed: {tag[:90]}"
                        )
        if "@import" in text.lower():
            errors.append(f"{rel}: @import is not allowed")
        if re.search(r"<img\b[^>]*\bsrc\s*=\s*[\"'](?:https?:)?//", text, re.I):
            errors.append(f"{rel}: external image not allowed")
        if re.search(r"url\(\s*[\"']?(?:https?:)?//", text, re.I):
            errors.append(f"{rel}: external CSS resource not allowed")

        # 6. Forbidden styling patterns.
        lower = text.lower()
        if "backdrop-filter" in lower:
            errors.append(f"{rel}: backdrop-filter is not allowed")
        if "linear-gradient" in lower or "radial-gradient" in lower:
            errors.append(f"{rel}: gradients are not allowed")
        if re.search(r"border-radius\s*:\s*(?:999|9999)px", lower):
            errors.append(f"{rel}: pill border-radius (999px) is not allowed")
        for m in re.finditer(r"box-shadow\s*:\s*([^;}\"']+)", lower):
            value = m.group(1)
            if any(
                token in value
                for token in ("#9384d6", "#b2a6e8", "var(--color-accent", "rgb(147")
            ):
                errors.append(f"{rel}: accent-coloured box-shadow is not allowed")

    # 4. EN and PL section ids must match.
    if "index.html" in section_ids and "pl/index.html" in section_ids:
        en_ids = section_ids["index.html"]
        pl_ids = section_ids["pl/index.html"]
        if en_ids != pl_ids:
            missing_in_pl = sorted(en_ids - pl_ids)
            missing_in_en = sorted(pl_ids - en_ids)
            errors.append(
                f"section id mismatch: missing in pl {missing_in_pl}, missing in en {missing_in_en}"
            )

    # 7. robots.txt and _headers.
    robots = ROOT / "robots.txt"
    if robots.is_file():
        rtext = read(robots)
        if not re.search(r"^\s*User-agent:\s*\*\s*$", rtext, re.M | re.I):
            errors.append("robots.txt: missing 'User-agent: *'")
        if not re.search(r"^\s*Disallow:\s*/\s*$", rtext, re.M | re.I):
            errors.append("robots.txt: missing 'Disallow: /'")
    headers = ROOT / "_headers"
    if headers.is_file():
        htext = read(headers)
        if "Content-Security-Policy:" not in htext:
            errors.append("_headers: missing Content-Security-Policy")
        if "default-src 'self'" not in htext:
            errors.append("_headers: CSP must include default-src 'self'")

    if errors:
        print(f"FAILED ({len(errors)} error(s)):")
        for err in errors:
            print(f"  - {err}")
        return 1

    # 8. Summary.
    files = [p for p in ROOT.rglob("*") if p.is_file() and ".git" not in p.parts]
    total_bytes = sum(p.stat().st_size for p in files)
    shots = sorted(p.name for p in (ROOT / "shots").glob("*.png")) if (ROOT / "shots").is_dir() else []
    print("OK — AI Usage Monitor website passed all checks")
    print(f"  pages checked: {len(html_files)} ({', '.join(html_files)})")
    print(f"  local href/src links checked: {link_count}")
    print(f"  section ids: {', '.join(sorted(section_ids.get('index.html', set())))}")
    print(f"  screenshots present: {len(shots)} ({', '.join(shots)})")
    print(f"  files: {len(files)}, total size: {total_bytes / 1024:.1f} KiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())