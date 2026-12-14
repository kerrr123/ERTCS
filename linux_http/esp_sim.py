"""Simple ESP8266 simulator for testing the Linux TCP bridge."""
from __future__ import annotations

import json
import math
import socket
import time
import sys


def main() -> None:
    host = sys.argv[1] if len(sys.argv) > 1 else "127.0.0.1"
    port = int(sys.argv[2]) if len(sys.argv) > 2 else 4999

    with socket.create_connection((host, port), timeout=5) as sock:
        print(f"connected {host}:{port}", flush=True)
        status = {"led": "0", "fan": "0", "buz": "0"}
        seq = 0
        sock.settimeout(0.05)
        buffer = bytearray()
        while True:
            seq += 1
            rtc = {"rtc": {"yea": 2018, "mon": 1, "day": 1, "hou": 0, "min": 0, "sec": seq % 60}}
            adc = {"adc": {"mv": 3291, "temp": 26, "humi": 20, "dht": 1, "lux": 249, "gy30": 1}}
            sock.sendall(json.dumps(rtc, separators=(",", ":")).encode() + b"\r\n")
            sock.sendall(json.dumps(adc, separators=(",", ":")).encode() + b"\r\n")

            # 5 Hz IMU stream with a smooth demo orientation.
            for _ in range(5):
                now = time.monotonic()
                roll = math.radians(28.0 * math.sin(now * 0.8))
                pitch = math.radians(18.0 * math.sin(now * 0.55 + 0.8))
                yaw = math.radians((now * 35.0) % 360.0)

                cr, sr = math.cos(roll / 2), math.sin(roll / 2)
                cp, sp = math.cos(pitch / 2), math.sin(pitch / 2)
                cy, sy = math.cos(yaw / 2), math.sin(yaw / 2)
                qw = cr * cp * cy + sr * sp * sy
                qx = sr * cp * cy - cr * sp * sy
                qy = cr * sp * cy + sr * cp * sy
                qz = cr * cp * sy - sr * sp * cy
                imu = {
                    "imu": {
                        "ok": 1,
                        "roll": math.degrees(roll),
                        "pitch": math.degrees(pitch),
                        "yaw": math.degrees(yaw),
                        "qw": qw,
                        "qx": qx,
                        "qy": qy,
                        "qz": qz,
                        "temp": 31.5,
                        "height": 0.12,
                        "pressure": 100235.0,
                    }
                }
                sock.sendall(json.dumps(imu, separators=(",", ":")).encode() + b"\r\n")

                deadline = time.monotonic() + 0.2
                while time.monotonic() < deadline:
                    try:
                        chunk = sock.recv(1024)
                    except socket.timeout:
                        continue
                    if not chunk:
                        return
                    buffer.extend(chunk)
                    while b"\n" in buffer:
                        line, _, rest = buffer.partition(b"\n")
                        buffer = bytearray(rest)
                        text = line.decode("utf-8", errors="replace").strip()
                        if not text:
                            continue
                        print(f"RX {text}", flush=True)
                        try:
                            obj = json.loads(text)
                        except json.JSONDecodeError:
                            continue
                        for key in ("led", "fan", "buz"):
                            if key in obj:
                                status[key] = str(obj[key])
                        sock.sendall(json.dumps(status, separators=(",", ":")).encode() + b"\r\n")


if __name__ == "__main__":
    main()
