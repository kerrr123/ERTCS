from __future__ import annotations

import json
import os
import queue
from typing import Any, Dict, Generator, Tuple

from flask import Flask, Response, jsonify, render_template, request, stream_with_context

from mqtt_bridge import ALLOWED_VALUES, MqttBridge, MqttError

app = Flask(__name__)
app.config["TEMPLATES_AUTO_RELOAD"] = True

bridge = MqttBridge(
    host=os.environ.get("ERTCS_MQTT_HOST", "127.0.0.1"),
    port=int(os.environ.get("ERTCS_MQTT_PORT", "1883")),
    prefix=os.environ.get("ERTCS_TOPIC_PREFIX", "ertcs/v3"),
    username=os.environ.get("ERTCS_MQTT_USER") or None,
    password=os.environ.get("ERTCS_MQTT_PASS") or None,
)


def _execute_command(command: Dict[str, str]) -> Tuple[Response, int]:
    try:
        result = bridge.publish_command(command)
    except MqttError as exc:
        return jsonify({"ok": False, "error": str(exc), "sent": command}), 503

    status = result["status"]
    mismatch: Dict[str, Dict[str, str]] = {}
    for key, requested in command.items():
        if status.get(key) != requested:
            mismatch[key] = {
                "requested": requested,
                "actual": status.get(key, ""),
            }

    ok = not mismatch
    if command:
        message = "下发成功，回显状态一致" if ok else "设备已响应，但回显状态与指令不一致"
    else:
        message = "读取状态成功"

    return (
        jsonify(
            {
                "ok": ok,
                "sent": command,
                "echo": result["raw"],
                "status": status,
                "mismatch": mismatch,
                "message": message,
            }
        ),
        200,
    )


@app.get("/")
def index() -> str:
    return render_template("index.html")


@app.get("/api/state")
def api_state() -> Response:
    return jsonify({"ok": True, **bridge.snapshot()})


@app.get("/api/link")
def api_link() -> Response:
    return jsonify({"ok": True, **bridge.snapshot()["link"]})


@app.get("/api/stream")
def api_stream() -> Response:
    def generate() -> Generator[str, None, None]:
        listener = bridge.add_listener()
        try:
            # Push the current snapshot immediately (one-shot initial state).
            first = {"ok": True, **bridge.snapshot()}
            yield "event: state\ndata: " + json.dumps(first, ensure_ascii=False) + "\n\n"
            while True:
                try:
                    snapshot = listener.get(timeout=15)
                except queue.Empty:
                    yield ": keep-alive\n\n"
                    continue
                payload = {"ok": True, **snapshot}
                yield "event: state\ndata: " + json.dumps(payload, ensure_ascii=False) + "\n\n"
        finally:
            bridge.remove_listener(listener)

    headers = {
        "Cache-Control": "no-cache",
        "X-Accel-Buffering": "no",
        "Connection": "keep-alive",
    }
    return Response(
        stream_with_context(generate()),
        mimetype="text/event-stream",
        headers=headers,
    )


@app.post("/api/command")
def api_command() -> Tuple[Response, int]:
    data: Any = request.get_json(silent=True)
    if not isinstance(data, dict):
        return jsonify({"ok": False, "error": "请求体必须是 JSON 对象"}), 400

    command: Dict[str, str] = {}
    for key in ("led", "fan", "buz"):
        if key not in data:
            continue
        value = str(data[key]).strip()
        if value not in ALLOWED_VALUES[key]:
            allowed = "/".join(sorted(ALLOWED_VALUES[key]))
            return jsonify({"ok": False, "error": f"{key} 只能是 {allowed}"}), 400
        command[key] = value

    if not command:
        return jsonify({"ok": False, "error": "至少需要 led、fan、buz 中的一个字段"}), 400

    return _execute_command(command)
