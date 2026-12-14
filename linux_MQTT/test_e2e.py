#!/usr/bin/env python3
"""End-to-end verification for linux_MQTT.

It talks to the running web service only through HTTP + SSE and uses the
simulator (sim_device.py) as the "device".  No Arduino / STM32 hardware is
needed.

Checks:
  1. /api/state receives telemetry from MQTT (adc / soil / rtc).
  2. /api/link reports online (retained link + fresh telemetry).
  3. POST /api/command publishes MQTT cmd and waits for the echo.
  4. Invalid command values are rejected with 400.
  5. /api/stream pushes an SSE "state" event (no polling).
"""
from __future__ import annotations

import argparse
import json
import sys
import time
import urllib.error
import urllib.request
from typing import Any, Dict, Tuple


def request_json(url: str, timeout: float = 3.0) -> Tuple[int, Dict[str, Any]]:
    with urllib.request.urlopen(url, timeout=timeout) as response:
        return response.status, json.loads(response.read().decode("utf-8"))


def post_json(url: str, data: Any, timeout: float = 5.0) -> Tuple[int, Dict[str, Any]]:
    request = urllib.request.Request(
        url,
        data=json.dumps(data).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return response.status, json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        body = exc.read().decode("utf-8", errors="replace")
        try:
            return exc.code, json.loads(body)
        except json.JSONDecodeError:
            return exc.code, {"raw": body}


def wait_for(predicate, timeout: float, label: str) -> Any:
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        try:
            value = predicate()
            last = value
            if value:
                return value
        except Exception as exc:  # noqa: BLE001 - report last error
            last = exc
        time.sleep(0.3)
    raise AssertionError(f"timeout waiting for {label}; last={last!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description="ERTCS V3 linux_MQTT E2E test")
    parser.add_argument("--http", default="http://127.0.0.1:5051")
    parser.add_argument("--timeout", type=float, default=15.0)
    args = parser.parse_args()
    base = args.http.rstrip("/")
    passed: list = []

    def check(condition: bool, label: str, detail: str = "") -> None:
        if not condition:
            raise AssertionError(f"FAIL {label}: {detail}")
        passed.append(label)
        print(f"PASS {label}" + (f" ({detail})" if detail else ""), flush=True)

    # 1. MQTT telemetry reaches the bridge cache.
    state = wait_for(
        lambda: (
            lambda body: body
            if body.get("link", {}).get("mqtt_connected")
            and body.get("adc", {}).get("value", {}).get("mv") is not None
            and body.get("soil", {}).get("value", {}).get("pct") is not None
            and body.get("rtc", {}).get("value") is not None
            else None
        )(request_json(f"{base}/api/state")[1]),
        args.timeout,
        "telemetry from MQTT simulator",
    )
    check(True, "telemetry cached", f"mv={state['adc']['value']['mv']} soil={state['soil']['value']['pct']}%")

    # 2. Link online (LWT online + fresh telemetry).
    check(state["link"]["online"] is True, "link online", str(state["link"]["broker"]))

    # 3. Command -> MQTT publish -> simulator echo -> HTTP result.
    status, body = post_json(f"{base}/api/command", {"led": "1"})
    check(status == 200 and body.get("ok") is True, "command led=1 accepted", str(status))
    check(body.get("status", {}).get("led") == "1", "command led=1 echoed", str(body.get("status")))

    status, body = post_json(f"{base}/api/command", {"fan": "2"})
    check(status == 200 and body.get("status", {}).get("fan") == "2", "command fan=2 echoed", str(body.get("status")))

    status, body = post_json(f"{base}/api/command", {"led": "9"})
    check(status == 400 and body.get("ok") is False, "invalid command rejected", str(status))

    # 4. SSE pushes a state event without polling.
    got_state = False
    with urllib.request.urlopen(f"{base}/api/stream", timeout=5) as response:
        for raw_line in response:
            line = raw_line.decode("utf-8", errors="replace").strip()
            if line.startswith("data:"):
                payload = json.loads(line[len("data:"):].strip())
                if "link" in payload and "adc" in payload:
                    got_state = True
                    break
    check(got_state, "SSE state event pushed")

    print(f"ALL {len(passed)} CHECKS PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print(str(exc), file=sys.stderr)
        sys.exit(1)
