"""Tiny TCP JSON client for the Editor McpHost (newline-delimited JSON)."""

from __future__ import annotations

import json
import os
import socket
from typing import Any


# Keep DEFAULT_CALL_TIMEOUT_S slightly above Editor McpHost::kWaitTimeout (7s).
# Documented together in docs/editor-mcp.md.
DEFAULT_CALL_TIMEOUT_S = 8.0


class EditorNotConnected(RuntimeError):
    """Raised when the Editor listener is not reachable on loopback."""

    def __init__(self, message: str = "not_connected") -> None:
        super().__init__(message)


class EditorTimeout(RuntimeError):
    """Raised when the Editor accepted the TCP connection but did not finish in time."""

    def __init__(self, message: str = "editor_timeout") -> None:
        super().__init__(message)


def editor_endpoint() -> tuple[str, int]:
    host = os.environ.get("MH_EDITOR_HOST", "127.0.0.1")
    port = int(os.environ.get("MH_EDITOR_PORT", "1313"))
    if host not in ("127.0.0.1", "localhost", "::1"):
        # Refuse non-loopback by default — matches Editor bind policy.
        raise EditorNotConnected("refused_non_loopback_host")
    return host, port


def call_editor(
    command_type: str,
    params: dict[str, Any] | None = None,
    *,
    timeout: float = DEFAULT_CALL_TIMEOUT_S,
) -> dict[str, Any]:
    """Send one command to the Editor and return the parsed JSON response.

    Connect failure (refused or connect timeout) → not_connected quickly (no hang).
    Connected but response wait exceeded → editor_timeout (Editor up / wrong service).
    """
    host, port = editor_endpoint()
    request = {
        "id": f"mcp-{command_type}",
        "type": command_type,
        "params": params or {},
    }
    payload = (json.dumps(request, separators=(",", ":")) + "\n").encode("utf-8")

    try:
        sock = socket.create_connection((host, port), timeout=timeout)
    except TimeoutError as exc:
        # Some Windows setups black-hole closed ports (timeout, not refused).
        raise EditorNotConnected(f"not_connected: connect_timeout: {exc}") from exc
    except OSError as exc:
        raise EditorNotConnected(f"not_connected: {exc}") from exc

    try:
        with sock:
            sock.settimeout(timeout)
            sock.sendall(payload)
            chunks: list[bytes] = []
            while True:
                data = sock.recv(4096)
                if not data:
                    break
                chunks.append(data)
                if b"\n" in data:
                    break
    except TimeoutError as exc:
        raise EditorTimeout(f"editor_timeout: {exc}") from exc
    except socket.timeout as exc:  # pragma: no cover - alias of TimeoutError on 3.10+
        raise EditorTimeout(f"editor_timeout: {exc}") from exc
    except OSError as exc:
        raise EditorNotConnected(f"not_connected: {exc}") from exc

    raw = b"".join(chunks).decode("utf-8", errors="replace")
    line = raw.split("\n", 1)[0].strip()
    if not line:
        raise EditorNotConnected("not_connected: empty_response")
    try:
        response = json.loads(line)
    except json.JSONDecodeError as exc:
        raise EditorNotConnected(f"bad_response: {exc}") from exc
    if not isinstance(response, dict):
        raise EditorNotConnected("bad_response: not_object")
    return response


def tool_result(response: dict[str, Any]) -> str:
    """Format an Editor response as MCP tool text."""
    if response.get("status") == "ok":
        return json.dumps(response.get("result", {}), indent=2)
    message = response.get("message") or response.get("error") or "error"
    return json.dumps({"error": message, "raw": response}, indent=2)
