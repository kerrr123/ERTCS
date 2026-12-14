from __future__ import annotations

import socket
from typing import Any, Dict, Tuple

from flask import Flask, Response, jsonify, render_template, request

from serial_manager import ALLOWED_VALUES, SerialError, SerialManager

app = Flask(__name__)
app.config["TEMPLATES_AUTO_RELOAD"] = True
serial_manager = SerialManager()


def _execute_command(command: Dict[str, str]) -> Tuple[Response, int]:
    """发送命令并比较回显状态，判断是否成功下发。"""
    try:
        result = serial_manager.send_command(command)
    except SerialError as exc:
        return (
            jsonify({"ok": False, "error": str(exc), "sent": command}),
            503,
        )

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


@app.get("/api/ports")
def api_ports() -> Response:
    return jsonify(
        {
            "ok": True,
            "ports": serial_manager.list_ports(),
            "connected": serial_manager.is_connected,
            "port": serial_manager.port,
            "baudrate": serial_manager.baudrate,
        }
    )


@app.post("/api/connect")
def api_connect() -> Tuple[Response, int]:
    data: Any = request.get_json(silent=True) or {}
    if not isinstance(data, dict):
        return jsonify({"ok": False, "error": "请求体必须是 JSON 对象"}), 400

    port = str(data.get("port", "")).strip()
    try:
        baudrate = int(data.get("baudrate", 19200))
    except (TypeError, ValueError):
        return jsonify({"ok": False, "error": "波特率必须是整数"}), 400

    try:
        serial_manager.connect(port, baudrate)
    except SerialError as exc:
        return jsonify({"ok": False, "error": str(exc)}), 503

    return (
        jsonify(
            {
                "ok": True,
                "port": serial_manager.port,
                "baudrate": serial_manager.baudrate,
            }
        ),
        200,
    )


@app.post("/api/disconnect")
def api_disconnect() -> Response:
    serial_manager.disconnect()
    return jsonify({"ok": True})


@app.get("/api/status")
def api_status() -> Tuple[Response, int]:
    # 固件收到 "{}" 后不修改任何输出，只回显当前状态。
    return _execute_command({})


@app.get("/api/time")
def api_time() -> Tuple[Response, int]:
    """返回后台串口线程最近收到的 RTC 时间。"""
    try:
        result = serial_manager.get_latest_time()
    except SerialError as exc:
        return jsonify({"ok": False, "error": str(exc)}), 503

    return jsonify({"ok": True, **result}), 200


@app.get("/api/adc")
def api_adc() -> Tuple[Response, int]:
    """返回后台串口线程最近收到的 PB0 电压、PB3 温湿度与 GY-30 光照。"""
    try:
        result = serial_manager.get_latest_adc()
    except SerialError as exc:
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
            return (
                jsonify({"ok": False, "error": f"{key} 只能是 {allowed}"}),
                400,
            )

        command[key] = value

    if not command:
        return (
            jsonify({"ok": False, "error": "至少需要 led、fan、buz 中的一个字段"}),
            400,
        )

    return _execute_command(command)


def _get_local_ip() -> str:
    """获取用于局域网访问的本机 IPv4 地址。"""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(("8.8.8.8", 80))
        return str(sock.getsockname()[0])
    except OSError:
        return "127.0.0.1"
    finally:
        sock.close()


if __name__ == "__main__":
    local_ip = _get_local_ip()
    print("=" * 64)
    print("STM32 远程控制服务已启动")
    print("本机访问    : http://127.0.0.1:5050")
    print(f"局域网访问  : http://{local_ip}:5050")
    print("=" * 64)
    app.run(
        host="0.0.0.0",
        port=5050,
        debug=False,
        threaded=True,
        use_reloader=False,
    )