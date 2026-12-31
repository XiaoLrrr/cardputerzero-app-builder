#!/usr/bin/env python3
"""Resolve apps.json into a GitHub Actions matrix payload."""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
from pathlib import Path

ID_RE = re.compile(r"^[A-Za-z0-9._-]+$")
VALID_MODES = {"auto", "docker-deb", "deb-script", "cmake-preset", "meta-env", "scons", "quick-deb", "custom"}


def load_apps(manifest_path: Path) -> list[dict]:
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    raw_apps = data.get("apps")
    if not isinstance(raw_apps, list):
        raise ValueError(f"{manifest_path}: top-level 'apps' must be a JSON array")

    normalized: list[dict] = []
    seen_ids: set[str] = set()
    for idx, entry in enumerate(raw_apps):
        if not isinstance(entry, dict):
            raise ValueError(f"{manifest_path}: apps[{idx}] must be an object")

        app_id = str(entry.get("id", "")).strip()
        repo_url = str(entry.get("repo_url", "")).strip()
        if not app_id or not ID_RE.match(app_id):
            raise ValueError(
                f"{manifest_path}: apps[{idx}].id={app_id!r} must match {ID_RE.pattern}"
            )
        if app_id in seen_ids:
            raise ValueError(f"{manifest_path}: duplicate app id {app_id!r}")
        seen_ids.add(app_id)

        if not repo_url:
            raise ValueError(f"{manifest_path}: apps[{idx}] ({app_id}) missing repo_url")

        build_mode = str(entry.get("build_mode", "auto") or "auto").strip()
        if build_mode not in VALID_MODES:
            raise ValueError(
                f"{manifest_path}: apps[{idx}] ({app_id}) invalid build_mode={build_mode!r}; "
                f"expected one of {sorted(VALID_MODES)}"
            )

        normalized.append(
            {
                "id": app_id,
                "name": str(entry.get("name", app_id) or app_id).strip(),
                "repo_url": repo_url,
                "ref": str(entry.get("ref", "") or "").strip(),
                "subdir": str(entry.get("subdir", "") or "").strip(),
                "build_mode": build_mode,
                "bsp_version": str(entry.get("bsp_version", "v0.0.4") or "v0.0.4").strip(),
                "extra_apt_packages": str(entry.get("extra_apt_packages", "") or "").strip(),
                "cmake_args": str(entry.get("cmake_args", "") or "").strip(),
                "custom_command": str(entry.get("custom_command", "") or "").strip(),
                "quick_entry": str(entry.get("quick_entry", "") or "").strip(),
                "quick_sudo": "1" if entry.get("quick_sudo", False) else "0",
                "enabled": bool(entry.get("enabled", True)),
            }
        )

    return normalized


def filter_apps(apps: list[dict], raw_filter: str) -> list[dict]:
    selector = raw_filter.strip()
    if not selector:
        return [a for a in apps if a["enabled"]]

    if selector.lower() in {"all", "*"}:
        return list(apps)

    wanted = [item.strip() for item in selector.split(",") if item.strip()]
    by_id = {a["id"]: a for a in apps}
    missing = [w for w in wanted if w not in by_id]
    if missing:
        available = ", ".join(sorted(by_id))
        raise ValueError(
            f"Unknown app id(s): {', '.join(missing)}. Available in apps.json: {available}"
        )

    seen: set[str] = set()
    selected: list[dict] = []
    for w in wanted:
        if w not in seen:
            selected.append(by_id[w])
            seen.add(w)
    return selected


def main() -> int:
    parser = argparse.ArgumentParser(description="Resolve apps.json for GitHub Actions matrix")
    parser.add_argument("--manifest", default="apps.json", help="Path to apps.json")
    parser.add_argument(
        "--filter",
        default=os.environ.get("APPS_FILTER", ""),
        help="Comma-separated app IDs, 'all', or empty for enabled apps",
    )
    args = parser.parse_args()

    manifest_path = Path(args.manifest)
    if not manifest_path.is_file():
        print(f"Manifest not found: {manifest_path}", file=sys.stderr)
        return 1

    try:
        apps = load_apps(manifest_path)
        selected = filter_apps(apps, args.filter)
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    if not selected:
        print(
            "ERROR: No apps selected. Enable at least one entry in apps.json or pass an explicit filter.",
            file=sys.stderr,
        )
        return 1

    matrix_obj = {"include": selected}
    matrix_json = json.dumps(matrix_obj, ensure_ascii=False, separators=(",", ":"))

    print(f"Selected {len(selected)} app(s):")
    for app in selected:
        ref_label = f"@{app['ref']}" if app["ref"] else ""
        subdir_label = f" ({app['subdir']})" if app["subdir"] else ""
        print(f"  - {app['id']}: {app['repo_url']}{ref_label}{subdir_label} [mode={app['build_mode']}]")

    gh_output = os.environ.get("GITHUB_OUTPUT", "")
    if gh_output:
        with open(gh_output, "a", encoding="utf-8") as fh:
            fh.write(f"matrix={matrix_json}\n")
            fh.write(f"count={len(selected)}\n")
    else:
        print(f"matrix={matrix_json}")
        print(f"count={len(selected)}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
