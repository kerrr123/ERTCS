from __future__ import annotations

from typing import Any, Dict, Tuple

from flask import Flask, Response, jsonify, render_template, request

from tcp_bridge import ALLOWED_VALUES, TcpBridge, TcpError

app = Flask(__name__)
app.config["TEMPLATES_AUTO_RELOAD"] = True

bridge = TcpBridge(host="0.0.0.0", port=4999)


def _execute_command(command: Dict[str, str]) -> Tuple[Response, int]:
    try:
        result = bridge.send_command(command)
    except TcpError as exc:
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


@app.get("/api/link")
def api_link() -> Response:
    return jsonify({"ok": True, **bridge.get_link_status()})


@app.get("/api/status")
def api_status() -> Tuple[Response, int]:
    return _execute_command({})


@app.get("/api/time")
def api_time() -> Tuple[Response, int]:
    try:
        result = bridge.get_latest_time()
    except TcpError as exc:
        return jsonify({"ok": False, "error": str(exc)}), 503

    return jsonify({"ok": True, **result}), 200


@app.get("/api/adc")
def api_adc() -> Tuple[Response, int]:
    try:
        result = bridge.get_latest_adc()
    except TcpError as exc:
        return jsonify({"ok": False, "error": str(exc)}), 503

    return jsonify({"ok": True, **result}), 200


@app.get("/api/imu")
def api_imu() -> Tuple[Response, int]:
    try:
        result = bridge.get_latest_imu()
    except TcpError as exc:
        return jsonify({"ok": False, "error": str(exc)}), 503

    return jsonify({"ok": True, **result}), 200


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
