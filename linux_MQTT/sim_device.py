#!/usr/bin/env python3
"""Simulate the ERTCS V3 STM32 firmware over MQTT.

The real device publishes one JSON line per MQTT PUBLISH to
``<prefix>/telemetry``, subscribes to ``<prefix>/cmd`` and echoes the full
``{"led","fan","buz"}`` state after every command.  This simulator behaves
the same way so the cloud service and the web page can be tested without
hardware.
"""
from __future__ import annotations

import argparse
import json
import math
import time
from typing import Any, Dict, Optional

import paho.mqtt.client as mqtt

ALLOWED = {
    "led": {"0", "1"},
    "fan": {"0", "1", "2"},
    "buz": {"0", "1"},
}


def make_client(client_id: str) -> mqtt.Client:
    try:
        return mqtt.Client(
            mqtt.CallbackAPIVersion.VERSION2,
            client_id=client_id,
            protocol=mqtt.MQTTv311,
        )
    except AttributeError:
        return mqtt.Client(client_id=client_id, protocol=mqtt.MQTTv311)


def reason_ok(reason_code: Any) -> bool:
    if hasattr(reason_code, "is_failure"):
        return not bool(reason_code.is_failure)
    try:
        return int(reason_code) == 0
    except (TypeError, ValueError):
        return str(reason_code).lower() in ("success", "0")


class DeviceSimulator:
    def __init__(
        self,
        host: str,
        port: int,
        prefix: str,
        client_id: str,
        username: Optional[str],
        password: Optional[str],
        interval: float,
    ) -> None:
        self.host = host
        self.port = port
        self.prefix = prefix.rstrip("/")
        self.client_id = client_id
        self.interval = interval
        self.status: Dict[str, str] = {"led": "0", "fan": "0", "buz": "0"}

        self.topics = {
            "telemetry": f"{self.prefix}/telemetry",
            "cmd": f"{self.prefix}/cmd",
            "link": f"{self.prefix}/link",
        }

        self.client = make_client(client_id)
        if username:
            self.client.username_pw_set(username, password or None)
        # Same Last-Will topic as the firmware CONNECT packet.
        self.client.will_set(self.topics["link"], "offline", qos=0, retain=True)
        self.client.on_connect = self.on_connect
        self.client.on_message = self.on_message

    def on_connect(self, client, userdata, flags, reason_code, *args) -> None:
        if not reason_ok(reason_code):
            print(f"[sim] connect refused: {reason_code}", flush=True)
            return
        client.subscribe(self.topics["cmd"], qos=0)
        client.publish(self.topics["link"], "online", qos=0, retain=True)
        print(
            f"[sim] connected {self.host}:{self.port} id={self.client_id} "
            f"subscribed={self.topics['cmd']}",
            flush=True,
        )

    def publish_json(self, obj: Dict[str, Any]) -> None:
        payload = json.dumps(obj, ensure_ascii=False, separators=(",", ":"))
        self.client.publish(self.topics["telemetry"], payload, qos=0)

    def on_message(self, client, userdata, msg) -> None:
        if msg.topic != self.topics["cmd"]:
            return
        text = msg.payload.decode("utf-8", errors="replace").strip()
        print(f"[sim] RX cmd {text}", flush=True)
        try:
            obj = json.loads(text)
        except json.JSONDecodeError:
            return
        if not isinstance(obj, dict):
            return
        for key in ("led", "fan", "buz"):
            if key not in obj:
                continue
            value = str(obj[key]).strip()
            if value in ALLOWED[key]:
                self.status[key] = value
        # Echo the complete state, exactly like Json_CommandProcess().
        self.publish_json(dict(self.status))

    def run(self) -> None:
        self.client.connect(self.host, self.port, keepalive=30)
        self.client.loop_start()
        seq = 0
        last_slow = 0.0
        try:
            while True:
                now = time.monotonic()

                # 5 Hz IMU stream (same rate as the firmware IMU_Poll()).
                roll = 28.0 * math.sin(now * 0.8)
                pitch = 18.0 * math.sin(now * 0.55 + 0.8)
                yaw = (now * 35.0) % 360.0
                cr, sr = math.cos(math.radians(roll) / 2), math.sin(math.radians(roll) / 2)
                cp, sp = math.cos(math.radians(pitch) / 2), math.sin(math.radians(pitch) / 2)
                cy, sy = math.cos(math.radians(yaw) / 2), math.sin(math.radians(yaw) / 2)
                qw = cr * cp * cy + sr * sp * sy
                qx = sr * cp * cy - cr * sp * sy
                qy = cr * sp * cy + sr * cp * sy
                qz = cr * cp * sy - sr * sp * cy
                self.publish_json(
                    {
                        "imu": {
                            "ok": 1,
                            "roll": round(roll, 2),
                            "pitch": round(pitch, 2),
                            "yaw": round(yaw, 2),
                            "qw": round(qw, 4),
                            "qx": round(qx, 4),
                            "qy": round(qy, 4),
                            "qz": round(qz, 4),
                            "temp": 31.5,
                            "height": 0.12,
                            "pressure": 100235.0,
                        }
                    }
                )

                if now - last_slow >= self.interval:
                    last_slow = now
                    seq += 1
                    self.publish_json(
                        {
                            "rtc": {
                                "yea": 2026,
                                "mon": 12,
                                "day": 14,
                                "hou": 20,
                                "min": 40,
                                "sec": seq % 60,
                            }
                        }
                    )
                    self.publish_json(
                        {
                            "adc": {
                                "mv": 3291,
                                "temp": 26,
                                "humi": 20,
                                "dht": 1,
                                "lux": 249,
                                "gy30": 1,
                            }
                        }
                    )
                    soil_pct = int(50 + 40 * math.sin(now * 0.2))
                    self.publish_json(
                        {
                            "soil": {
                                "raw": 2800 - soil_pct * 16,
                                "pct": soil_pct,
                                "do": 1 if soil_pct >= 40 else 0,
                                "ok": 1,
                            }
                        }
                    )

                time.sleep(0.2)
        finally:
            try:
                self.client.publish(self.topics["link"], "offline", qos=0, retain=True)
                self.client.disconnect()
                self.client.loop_stop()
            except Exception:
                pass


def main() -> None:
    parser = argparse.ArgumentParser(description="ERTCS V3 MQTT device simulator")
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--prefix", default="ertcs/v3")
    parser.add_argument("--client-id", default="ertcs-v3-sim")
    parser.add_argument("--interval", type=float, default=1.0)
    parser.add_argument("--user", default=None)
    parser.add_argument("--password", default=None)
    args = parser.parse_args()

    simulator = DeviceSimulator(
        host=args.host,
        port=args.port,
        prefix=args.prefix,
        client_id=args.client_id,
        username=args.user,
        password=args.password,
        interval=args.interval,
    )
    try:
        simulator.run()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
