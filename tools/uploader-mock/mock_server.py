#!/usr/bin/env python3
"""PhotoOrb HTTP & Storage Mock Server (Python stdlib only).

Implements the exact HTTP API, 2-digit code auth + lockout, and PORB binary
frame validation defined in docs/apps/photo/SPEC.md for device-less testing.
"""

from __future__ import annotations

import argparse
import json
import re
import secrets
import struct
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any

MAX_META_BYTES = 2048
MAX_JPEG_BYTES = 262144  # 256 KB
MAX_PHOTOS = 500
STORAGE_TOTAL_BYTES = 24 * 1024 * 1024
RESERVE_BYTES = 512 * 1024
TOKEN_TTL_SEC = 600
MAX_FAILS = 5
LOCKOUT_SEC = 30
VALID_DIMS = (466, 520)

ID_PATTERN = re.compile(r"^[0-9a-fA-F]{8}$")
CODE_PATTERN = re.compile(r"^\d{2}$")


def sanitize_ascii(value: Any, max_len: int) -> str:
    """Clamp string values to printable ASCII (0x20..0x7E) matching v1 firmware."""
    if not isinstance(value, str):
        return ""
    cleaned = "".join(ch if 0x20 <= ord(ch) <= 0x7E else ("?" if ord(ch) > 0x7E else "") for ch in value)
    return cleaned.strip()[:max_len]


def inspect_jpeg(data: bytes) -> tuple[bool, str]:
    """Verify SOI/EOI and SOF0 baseline 520x520 (or legacy 466x466) dimensions; reject progressive SOF2."""
    if len(data) < 4 or data[:2] != b"\xff\xd8" or data[-2:] != b"\xff\xd9":
        return False, "invalid_jpeg_markers"

    idx = 2
    n = len(data)
    while idx + 2 <= n:
        # Skip padding 0xFF bytes
        while idx < n and data[idx] != 0xFF:
            idx += 1
        while idx < n and data[idx] == 0xFF:
            idx += 1
        if idx >= n:
            break
        marker = data[idx]
        idx += 1

        if marker in (0xD8, 0xD9, 0x00) or (0xD0 <= marker <= 0xD7):
            continue
        if marker == 0xDA:  # Start of Scan without SOF
            break
        if idx + 2 > n:
            return False, "truncated_jpeg_segment"

        seg_len = struct.unpack(">H", data[idx : idx + 2])[0]
        if seg_len < 2 or idx + seg_len > n:
            return False, "invalid_jpeg_segment_length"

        if marker == 0xC2:  # SOF2 (Progressive)
            return False, "progressive_jpeg_unsupported"
        if marker == 0xC0:  # SOF0 (Baseline DCT)
            if seg_len < 7:
                return False, "invalid_sof0"
            height, width = struct.unpack(">HH", data[idx + 3 : idx + 7])
            if width != height or width not in VALID_DIMS:
                return False, f"invalid_dimensions_{width}x{height}"
            return True, "ok"

        idx += seg_len

    return False, "missing_sof0_baseline"


class MockDeviceState:
    """Thread-safe mock of PhotoOrb ESP32 transfer + LittleFS state."""

    def __init__(self, fixed_code: str | None = None, storage_dir: Path | None = None) -> None:
        self.lock = threading.Lock()
        self.fixed_code = fixed_code
        self.code = fixed_code if fixed_code is not None else f"{secrets.randbelow(100):02d}"
        self.ssid = "PhotoOrb-MOCK"
        self.token = ""
        self.token_expires_at = 0.0
        self.failed_attempts = 0
        self.locked_until = 0.0
        self.next_id = 1
        self.storage_dir = storage_dir
        self.album_url = ""
        self.photos: dict[str, dict[str, Any]] = {}
        self.images: dict[str, bytes] = {}
        if self.storage_dir is not None:
            self.storage_dir.mkdir(parents=True, exist_ok=True)
            self._load_disk()

    def _load_disk(self) -> None:
        assert self.storage_dir is not None
        for json_path in sorted(self.storage_dir.glob("*.json")):
            pid = json_path.stem
            jpg_path = self.storage_dir / f"{pid}.jpg"
            if ID_PATTERN.match(pid) and jpg_path.is_file():
                meta = json.loads(json_path.read_text(encoding="utf-8"))
                jpg = jpg_path.read_bytes()
                self.photos[pid] = meta
                self.images[pid] = jpg
                self.next_id = max(self.next_id, int(pid, 16) + 1)

    def _refresh_lockout(self, now: float) -> None:
        if self.locked_until > 0 and now >= self.locked_until:
            self.locked_until = 0.0
            self.failed_attempts = 0
            if self.fixed_code is None:
                self.code = f"{secrets.randbelow(100):02d}"
                print(f"[PhotoOrb] Lockout expired. Regenerated 2-digit code: {self.code}")

    def is_authenticated(self, header_token: str | None, now: float | None = None) -> bool:
        now = time.monotonic() if now is None else now
        if not header_token or not self.token:
            return False
        if now >= self.token_expires_at:
            self.token = ""
            return False
        if secrets.compare_digest(header_token, self.token):
            self.token_expires_at = now + TOKEN_TTL_SEC
            return True
        return False

    def used_bytes(self) -> int:
        return sum(len(img) + 400 for img in self.images.values())


def make_handler(state: MockDeviceState, html_path: Path):
    """Create HTTP request handler bound to shared MockDeviceState."""

    class PhotoOrbHandler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args: Any) -> None:
            print(f"[HTTP] {self.address_string()} - {fmt % args}")

        def _send_json(self, code: int, payload: Any) -> None:
            body = json.dumps(payload, ensure_ascii=True).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _send_bytes(self, code: int, content_type: str, body: bytes) -> None:
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _read_body(self, max_len: int) -> tuple[bytes | None, int]:
            raw_len = self.headers.get("Content-Length")
            if raw_len is None:
                return None, HTTPStatus.LENGTH_REQUIRED
            try:
                length = int(raw_len)
            except ValueError:
                return None, HTTPStatus.BAD_REQUEST
            if length < 0 or length > max_len:
                return None, HTTPStatus.REQUEST_ENTITY_TOO_LARGE
            data = self.rfile.read(length)
            if len(data) != length:
                return None, HTTPStatus.BAD_REQUEST
            return data, HTTPStatus.OK

        def _require_auth(self) -> bool:
            token = self.headers.get("X-Auth-Token")
            with state.lock:
                ok = state.is_authenticated(token)
            if not ok:
                self._send_json(HTTPStatus.UNAUTHORIZED, {"error": "unauthorized"})
                return False
            return True

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/" or path == "/index.html":
                if not html_path.is_file():
                    self._send_json(HTTPStatus.NOT_FOUND, {"error": "index_missing"})
                    return
                self._send_bytes(HTTPStatus.OK, "text/html; charset=utf-8", html_path.read_bytes())
                return

            if path == "/api/status":
                now = time.monotonic()
                token = self.headers.get("X-Auth-Token")
                with state.lock:
                    state._refresh_lockout(now)
                    locked = state.locked_until > now
                    retry = int(max(0, round(state.locked_until - now))) if locked else 0
                    used = state.used_bytes()
                    payload = {
                        "device": "PhotoOrb",
                        "ssid": state.ssid,
                        "authenticated": state.is_authenticated(token, now),
                        "locked": locked,
                        "retry_after_sec": retry,
                        "photo_count": len(state.photos),
                        "max_photos": MAX_PHOTOS,
                        "free_bytes": max(0, STORAGE_TOTAL_BYTES - used),
                        "total_bytes": STORAGE_TOTAL_BYTES,
                    }
                self._send_json(HTTPStatus.OK, payload)
                return

            if path == "/api/album-url":
                if not self._require_auth():
                    return
                with state.lock:
                    url = state.album_url
                self._send_json(HTTPStatus.OK, {"url": url, "has_default": False})
                return

            if path == "/api/photos":
                if not self._require_auth():
                    return
                with state.lock:
                    used = state.used_bytes()
                    payload = {
                        "photos": list(state.photos.values()),
                        "photo_count": len(state.photos),
                        "max_photos": MAX_PHOTOS,
                        "free_bytes": max(0, STORAGE_TOTAL_BYTES - used),
                        "total_bytes": STORAGE_TOTAL_BYTES,
                    }
                self._send_json(HTTPStatus.OK, payload)
                return

            m = re.match(r"^/api/photos/([^/]+)/image$", path)
            if m:
                if not self._require_auth():
                    return
                pid = m.group(1)
                if not ID_PATTERN.match(pid):
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_id"})
                    return
                with state.lock:
                    img = state.images.get(pid)
                if img is None:
                    self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})
                    return
                self._send_bytes(HTTPStatus.OK, "image/jpeg", img)
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})

        def do_POST(self) -> None:
            path = self.path.split("?", 1)[0]
            if path == "/api/auth":
                body, status = self._read_body(1024)
                if body is None:
                    self._send_json(status, {"error": "bad_request"})
                    return
                try:
                    req = json.loads(body.decode("utf-8"))
                    code = str(req.get("code", ""))
                except Exception:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_json"})
                    return

                if not CODE_PATTERN.match(code):
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_format"})
                    return

                now = time.monotonic()
                with state.lock:
                    state._refresh_lockout(now)
                    if state.locked_until > now:
                        retry = max(1, int(round(state.locked_until - now)))
                        self._send_json(HTTPStatus.TOO_MANY_REQUESTS, {"error": "locked", "retry_after_sec": retry})
                        return

                    if secrets.compare_digest(code, state.code):
                        state.failed_attempts = 0
                        state.token = secrets.token_hex(16)
                        state.token_expires_at = now + TOKEN_TTL_SEC
                        print("[PhotoOrb] Auth succeeded; issued single-session token.")
                        self._send_json(HTTPStatus.OK, {"token": state.token, "expires_in_sec": TOKEN_TTL_SEC})
                        return

                    state.failed_attempts += 1
                    if state.failed_attempts >= MAX_FAILS:
                        state.locked_until = now + LOCKOUT_SEC
                        print(f"[PhotoOrb] 5 failed attempts -> locked for {LOCKOUT_SEC}s.")
                        self._send_json(HTTPStatus.TOO_MANY_REQUESTS, {"error": "locked", "retry_after_sec": LOCKOUT_SEC})
                        return

                    remaining = MAX_FAILS - state.failed_attempts
                    print(f"[PhotoOrb] Auth failed ({remaining} attempts remaining).")
                    self._send_json(
                        HTTPStatus.UNAUTHORIZED,
                        {"error": "invalid_code", "attempts_remaining": remaining},
                    )
                return

            if path == "/api/album-url":
                if not self._require_auth():
                    return
                with state.lock:
                    url = state.album_url
                self._send_json(HTTPStatus.OK, {"url": url, "has_default": False})
                return

            if path == "/api/photos":
                if not self._require_auth():
                    return
                max_frame = 8 + MAX_META_BYTES + MAX_JPEG_BYTES
                body, status = self._read_body(max_frame)
                if body is None:
                    self._send_json(status, {"error": "payload_error"})
                    return

                if len(body) < 10 or body[:4] != b"PORB":
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_magic"})
                    return

                meta_len = struct.unpack("<I", body[4:8])[0]
                if meta_len < 2 or meta_len > MAX_META_BYTES or 8 + meta_len >= len(body):
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_meta_len"})
                    return

                try:
                    raw_meta = json.loads(body[8 : 8 + meta_len].decode("utf-8"))
                    if not isinstance(raw_meta, dict):
                        raise ValueError("meta must be object")
                except Exception:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_meta_json"})
                    return

                jpeg_data = body[8 + meta_len :]
                if len(jpeg_data) > MAX_JPEG_BYTES:
                    self._send_json(HTTPStatus.REQUEST_ENTITY_TOO_LARGE, {"error": "jpeg_too_large"})
                    return

                ok_jpg, jpg_reason = inspect_jpeg(jpeg_data)
                if not ok_jpg:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": jpg_reason})
                    return

                with state.lock:
                    if len(state.photos) >= MAX_PHOTOS:
                        self._send_json(HTTPStatus.INSUFFICIENT_STORAGE, {"error": "photo_limit_reached"})
                        return
                    free_bytes = STORAGE_TOTAL_BYTES - state.used_bytes()
                    if free_bytes < len(jpeg_data) + meta_len + RESERVE_BYTES:
                        self._send_json(HTTPStatus.INSUFFICIENT_STORAGE, {"error": "insufficient_storage"})
                        return

                    pid = f"{state.next_id:08x}"
                    state.next_id += 1
                    fade_raw = raw_meta.get("fade_percent", 0)
                    fade_val = int(fade_raw) if isinstance(fade_raw, (int, float)) else 0
                    fade_val = max(0, min(100, fade_val))

                    saved_meta = {
                        "schema_version": 1,
                        "id": pid,
                        "created_at": int(time.time()),
                        "camera": sanitize_ascii(raw_meta.get("camera", ""), 48),
                        "lens": sanitize_ascii(raw_meta.get("lens", ""), 64),
                        "focal_length": sanitize_ascii(raw_meta.get("focal_length", ""), 16),
                        "aperture": sanitize_ascii(raw_meta.get("aperture", ""), 16),
                        "shutter": sanitize_ascii(raw_meta.get("shutter", ""), 16),
                        "iso": sanitize_ascii(raw_meta.get("iso", ""), 16),
                        "date": sanitize_ascii(raw_meta.get("date", ""), 24),
                        "memo": sanitize_ascii(raw_meta.get("memo", ""), 80),
                        "fade_percent": fade_val,
                        "jpeg_bytes": len(jpeg_data),
                    }
                    state.photos[pid] = saved_meta
                    state.images[pid] = jpeg_data
                    if state.storage_dir is not None:
                        (state.storage_dir / f"{pid}.jpg").write_bytes(jpeg_data)
                        (state.storage_dir / f"{pid}.json").write_text(
                            json.dumps(saved_meta, ensure_ascii=True, indent=2),
                            encoding="utf-8",
                        )

                print(f"[PhotoOrb] Stored photo {pid} ({len(jpeg_data)} B JPEG, fade={fade_val}%).")
                self._send_json(HTTPStatus.CREATED, saved_meta)
                return

            if path == "/api/album-url":
                if not self._require_auth():
                    return
                body, status = self._read_body(1024)
                if body is None:
                    self._send_json(status, {"error": "bad_request"})
                    return
                try:
                    req = json.loads(body.decode("utf-8"))
                    url = str(req.get("url", "")).strip()
                except Exception:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_json"})
                    return
                if len(url) > 256:
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "url_too_long"})
                    return
                if url and not (
                    url.startswith("https://photos.app.goo.gl/")
                    or url.startswith("https://photos.google.com/share/")
                ):
                    self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_album_url"})
                    return
                with state.lock:
                    state.album_url = url
                print(f"[PhotoOrb] Saved Google Photos album URL: {url or '(cleared)'}")
                self._send_json(HTTPStatus.OK, {"url": url, "saved": True})
                return

            if path == "/api/transfer/stop":
                if not self._require_auth():
                    return
                with state.lock:
                    state.token = ""
                    if state.fixed_code is None:
                        state.code = f"{secrets.randbelow(100):02d}"
                    next_code = state.code
                print(f"[PhotoOrb] Transfer stop requested (mock stays alive; next code: {next_code}).")
                self._send_json(HTTPStatus.OK, {"stopping": True})
                return

            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})

        def do_PUT(self) -> None:
            path = self.path.split("?", 1)[0]
            m = re.match(r"^/api/photos/([^/]+)/meta$", path)
            if not m:
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})
                return
            if not self._require_auth():
                return

            pid = m.group(1)
            if not ID_PATTERN.match(pid):
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_id"})
                return

            body, status = self._read_body(MAX_META_BYTES)
            if body is None:
                self._send_json(status, {"error": "bad_request"})
                return

            try:
                patch = json.loads(body.decode("utf-8"))
                if not isinstance(patch, dict):
                    raise ValueError("must be object")
            except Exception:
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_json"})
                return

            limits = {
                "camera": 48,
                "lens": 64,
                "focal_length": 16,
                "aperture": 16,
                "shutter": 16,
                "iso": 16,
                "date": 24,
                "memo": 80,
            }
            with state.lock:
                meta = state.photos.get(pid)
                if meta is None:
                    self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})
                    return
                for key, limit in limits.items():
                    if key in patch:
                        meta[key] = sanitize_ascii(patch[key], limit)
                if state.storage_dir is not None:
                    (state.storage_dir / f"{pid}.json").write_text(
                        json.dumps(meta, ensure_ascii=True, indent=2),
                        encoding="utf-8",
                    )
                updated = dict(meta)
            self._send_json(HTTPStatus.OK, updated)

        def do_DELETE(self) -> None:
            path = self.path.split("?", 1)[0]
            m = re.match(r"^/api/photos/([^/]+)$", path)
            if not m:
                self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})
                return
            if not self._require_auth():
                return

            pid = m.group(1)
            if not ID_PATTERN.match(pid):
                self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid_id"})
                return

            with state.lock:
                if pid not in state.photos:
                    self._send_json(HTTPStatus.NOT_FOUND, {"error": "not_found"})
                    return
                del state.photos[pid]
                del state.images[pid]
                if state.storage_dir is not None:
                    for ext in (".jpg", ".json"):
                        p = state.storage_dir / f"{pid}{ext}"
                        if p.exists():
                            p.unlink()
                count = len(state.photos)

            print(f"[PhotoOrb] Deleted photo {pid} ({count} remaining).")
            self._send_json(HTTPStatus.OK, {"deleted": pid, "photo_count": count})

    return PhotoOrbHandler


def main() -> None:
    parser = argparse.ArgumentParser(description="PhotoOrb device-less HTTP mock server")
    parser.add_argument("--host", default="127.0.0.1", help="Bind address (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=8080, help="Bind port (default: 8080)")
    parser.add_argument("--code", default=None, help="Optional fixed 2-digit auth code (00-99)")
    parser.add_argument("--storage-dir", type=Path, default=None, help="Optional directory to persist mock files")
    args = parser.parse_args()

    if args.code is not None and not CODE_PATTERN.match(args.code):
        raise SystemExit("--code must be a 2-digit string (00-99)")

    html_path = Path(__file__).resolve().parent / "index.html"
    state = MockDeviceState(fixed_code=args.code, storage_dir=args.storage_dir)
    server = ThreadingHTTPServer((args.host, args.port), make_handler(state, html_path))

    print("=" * 56)
    print("PhotoOrb Mock Transfer Server")
    print(f"  URL          : http://{args.host}:{server.server_port}/")
    print(f"  SSID (mock)  : {state.ssid}")
    print(f"  2-Digit Code : {state.code}")
    print(f"  Storage      : {args.storage_dir if args.storage_dir else 'In-Memory (24 MB quota)'}")
    print("=" * 56)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down mock server.")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
