#!/usr/bin/env python3
"""Create or update a Draft release on Gitea using only the Python standard library."""
import argparse
import json
from pathlib import Path
import sys
import urllib.error
import urllib.parse
import urllib.request
import uuid


def api_request(url, token, method="GET", data=None, content_type=None):
    headers = {"Authorization": f"token {token}", "Accept": "application/json"}
    if content_type:
        headers["Content-Type"] = content_type
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            raw = resp.read()
            return resp.status, (json.loads(raw.decode("utf-8")) if raw else None)
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", errors="replace")
        raise RuntimeError(f"Gitea API {method} {url} failed ({exc.code}): {body}") from exc


def multipart_file(field, filename, content):
    boundary = f"----dmuv4r-{uuid.uuid4().hex}"
    parts = [
        f"--{boundary}\r\n".encode("ascii"),
        f'Content-Disposition: form-data; name="{field}"; filename="{filename}"\r\n'.encode("utf-8"),
        b"Content-Type: application/octet-stream\r\n\r\n",
        content,
        f"\r\n--{boundary}--\r\n".encode("ascii"),
    ]
    return b"".join(parts), f"multipart/form-data; boundary={boundary}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True, help="Gitea server URL, e.g. https://gitea.example.com")
    parser.add_argument("--repo", required=True, help="owner/repo")
    parser.add_argument("--token", required=True, help="Gitea API token")
    parser.add_argument("--tag", required=True, help="Release tag name")
    parser.add_argument("--target", required=True, help="Target commitish / SHA")
    parser.add_argument("--title", required=True, help="Release title")
    parser.add_argument("--notes-file", type=Path, required=True, help="Markdown notes file")
    parser.add_argument("assets", nargs="+", type=Path, help="Files to attach")
    args = parser.parse_args()

    base = f"{args.server.rstrip('/')}/api/v1/repos/{args.repo}/releases"
    notes = args.notes_file.read_text(encoding="utf-8")

    _, releases = api_request(f"{base}?limit=100", args.token)
    existing = next((r for r in (releases or []) if r.get("tag_name") == args.tag), None)
    payload = json.dumps({
        "tag_name": args.tag,
        "target_commitish": args.target,
        "name": args.title,
        "body": notes,
        "draft": True,
    }).encode("utf-8")

    if existing:
        if not existing.get("draft"):
            raise RuntimeError(f"Release {args.tag} is already published on Gitea; refusing to overwrite.")
        rel_id = existing["id"]
        api_request(f"{base}/{rel_id}", args.token, method="PATCH", data=payload, content_type="application/json")
        _, current_assets = api_request(f"{base}/{rel_id}/assets", args.token)
        existing_assets = {a["name"]: a["id"] for a in (current_assets or [])}
    else:
        _, created = api_request(base, args.token, method="POST", data=payload, content_type="application/json")
        rel_id = created["id"]
        existing_assets = {}

    for asset in args.assets:
        name = asset.name
        if name in existing_assets:
            api_request(f"{base}/{rel_id}/assets/{existing_assets[name]}", args.token, method="DELETE")
        body, ctype = multipart_file("attachment", name, asset.read_bytes())
        query = urllib.parse.urlencode({"name": name})
        api_request(f"{base}/{rel_id}/assets?{query}", args.token, method="POST", data=body, content_type=ctype)
        print(f"Uploaded Gitea draft asset: {name}")

    print(f"Gitea draft release ready: {args.tag} (id={rel_id})")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError) as exc:
        print(f"gitea-release: {exc}", file=sys.stderr)
        sys.exit(1)
