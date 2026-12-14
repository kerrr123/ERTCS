"""MQTT bridge between the ERTCS V3 device and the web console.

Topics (prefix defaults to ``ertcs/v3``):

* ``<prefix>/telemetry`` -- device -> cloud, JSON frames (rtc / adc / imu /
  soil / control echo), published by the STM32 firmware.
* ``<prefix>/cmd``       -- cloud -> device, JSON control command.
* ``<prefix>/link``      -- device -> cloud, retained ``online`` / ``offline``
  (the offline message is the MQTT Last-Will).

The bridge caches the latest telemetry and pushes every update to SSE
subscribers, so the web page never polls the device or the server.
"""
from __future__ import annotations

import json
import logging
import math
import queue
import threading
import time
from typing import Any, Dict, List, Optional, Tuple

import paho.mqtt.client as mqtt

LOGGER = logging.getLogger("ertcs.mqtt")

ALLOWED_VALUES: Dict[str, set] = {
    "led": {"0", "1"},
    "fan": {"0", "1", "2"},
    "buz": {"0", "1"},
}

RTC_FIELD_ALIASES: Dict[str, Tuple[str, ...]] = {
    "year": ("yea", "year"),
    "month": ("mon", "month"),
    "day": ("day",),
    "hour": ("hou", "hour"),
    "minute": ("min", "minute"),
    "second": ("sec", "second"),
}

# A live device publishes rtc/adc/soil every second.  Treat the link as
# offline when no telemetry arrived for this long.
LINK_STALE_SECONDS = 15.0


class MqttError(RuntimeError):
    """MQTT 链路操作失败。"""


def _reason_ok(reason_code: Any) -> bool:
    """Accept both paho 1.x (int rc) and 2.x (ReasonCode) values."""
    if hasattr(reason_code, "is_failure"):
        return not bool(reason_code.is_failure)
    try:
        return int(reason_code) == 0
    except (TypeError, ValueError):
        return str(reason_code).lower() in ("success", "0")


def _make_client(client_id: str) -> mqtt.Client:
    try:
        return mqtt.Client(
            mqtt.CallbackAPIVersion.VERSION2,
            client_id=client_id,
            protocol=mqtt.MQTTv311,
        )
    except AttributeError:  # paho-mqtt 1.x
        return mqtt.Client(client_id=client_id, protocol=mqtt.MQTTv311)


class MqttBridge:
    """Subscribe to device telemetry, publish commands, fan out SSE updates."""

    def __init__(
        self,
        host: str = "127.0.0.1",
        port: int = 1883,
        prefix: str = "ertcs/v3",
        username: Optional[str] = None,
        password: Optional[str] = None,
        command_timeout: float = 1.5,
        client_id: str = "ertcs-cloud-bridge",
    ) -> None:
        self._host = host
        self._port = port
        self._prefix = prefix.rstrip("/")
        self._command_timeout = command_timeout
        self._client_id = client_id
        self._username = username
        self._password = password

        self.topics = {
            "telemetry": f"{self._prefix}/telemetry",
            "cmd": f"{self._prefix}/cmd",
            "link": f"{self._prefix}/link",
        }

        self._lock = threading.RLock()
        self._cond = threading.Condition(self._lock)
        self._cmd_lock = threading.Lock()
        self._listeners: List[queue.Queue] = []
        self._client: Optional[mqtt.Client] = None
        self._started = False

        self._mqtt_connected = False
        self._link_online = False
        self._last_seen: Optional[float] = None

        self._rtc: Optional[Dict[str, int]] = None
        self._rtc_at: Optional[float] = None
        self._rtc_raw: Optional[str] = None

        self._adc: Optional[Dict[str, Any]] = None
        self._adc_at: Optional[float] = None
        self._adc_raw: Optional[str] = None

        self._imu: Optional[Dict[str, Any]] = None
        self._imu_at: Optional[float] = None
        self._imu_raw: Optional[str] = None

        self._soil: Optional[Dict[str, Any]] = None
        self._soil_at: Optional[float] = None
        self._soil_raw: Optional[str] = None

        self._control: Optional[Dict[str, str]] = None
        self._control_at: Optional[float] = None
        self._control_raw: Optional[str] = None

    # ---------------------------------------------------------------- lifecycle

    def start(self) -> None:
        with self._lock:
            if self._started:
                return
            self._started = True

        client = _make_client(self._client_id)
        if self._username:
            client.username_pw_set(self._username, self._password or None)
        client.reconnect_delay_set(min_delay=1, max_delay=10)
        client.on_connect = self._on_connect
        client.on_disconnect = self._on_disconnect
        client.on_message = self._on_message
        self._client = client

        # connect_async + loop_start keeps retrying while the broker is down.
        client.connect_async(self._host, self._port, keepalive=30)
        client.loop_start()
        LOGGER.info(
            "MQTT bridge connecting to %s:%s prefix=%s",
            self._host,
            self._port,
            self._prefix,
        )

    def stop(self) -> None:
        with self._lock:
            client = self._client
            self._client = None
            self._started = False
            self._mqtt_connected = False
        if client is not None:
            try:
                client.disconnect()
                client.loop_stop()
            except Exception:  # pragma: no cover - best effort
                pass

    # ---------------------------------------------------------------- listeners

    def add_listener(self) -> queue.Queue:
        listener: queue.Queue = queue.Queue(maxsize=50)
        with self._lock:
            self._listeners.append(listener)
        return listener

    def remove_listener(self, listener: queue.Queue) -> None:
        with self._lock:
            if listener in self._listeners:
                self._listeners.remove(listener)

    def _broadcast(self) -> None:
        snapshot = self.snapshot()
        with self._lock:
            listeners = list(self._listeners)
        for listener in listeners:
            try:
                listener.put_nowait(snapshot)
            except queue.Full:
                try:
                    listener.get_nowait()
                    listener.put_nowait(snapshot)
                except (queue.Empty, queue.Full):
                    pass

    # ------------------------------------------------------------ paho callbacks

    def _on_connect(self, client, userdata, flags, reason_code, *args) -> None:
        ok = _reason_ok(reason_code)
        with self._lock:
            self._mqtt_connected = ok
        if not ok:
            LOGGER.warning("MQTT connect refused: %s", reason_code)
            return
        LOGGER.info("MQTT connected to %s:%s, subscribing telemetry/link", self._host, self._port)
        try:
            client.subscribe(
                [
                    (self.topics["telemetry"], 0),
                    (self.topics["link"], 0),
                ]
            )
        except Exception as exc:  # pragma: no cover
            LOGGER.warning("MQTT subscribe failed: %s", exc)
        self._broadcast()

    def _on_disconnect(self, client, userdata, *args) -> None:
        with self._lock:
            self._mqtt_connected = False
        LOGGER.warning("MQTT disconnected")
        self._broadcast()

    def _on_message(self, client, userdata, msg) -> None:
        topic = msg.topic
        text = msg.payload.decode("utf-8", errors="replace").strip()
        now = time.monotonic()

        if topic == self.topics["link"]:
            online = text.lower() == "online"
            with self._lock:
                self._link_online = online
                if online:
                    self._last_seen = now
            LOGGER.info("device link -> %s", "online" if online else "offline")
            self._broadcast()
            return

        if topic != self.topics["telemetry"]:
            return

        try:
            obj = json.loads(text)
        except json.JSONDecodeError:
            LOGGER.debug("ignored non-JSON telemetry: %s", text)
            return
        if not isinstance(obj, dict):
            return

        if not self._apply_telemetry(obj, text, now):
            return

        with self._lock:
            self._link_online = True
            self._last_seen = now
            self._cond.notify_all()
        self._broadcast()

    def _apply_telemetry(self, obj: Dict[str, Any], text: str, now: float) -> bool:
        if isinstance(obj.get("rtc"), dict):
            rtc = self._normalize_rtc(obj["rtc"])
            if rtc is not None:
                with self._lock:
                    self._rtc = rtc
                    self._rtc_raw = text
                    self._rtc_at = now
                return True
            return False

        if isinstance(obj.get("adc"), dict):
            adc = self._normalize_adc(obj["adc"])
            if adc is not None:
                with self._lock:
                    self._adc = adc
                    self._adc_raw = text
                    self._adc_at = now
                return True
            return False

        if isinstance(obj.get("imu"), dict):
            imu = self._normalize_imu(obj["imu"])
            if imu is not None:
                with self._lock:
                    self._imu = imu
                    self._imu_raw = text
                    self._imu_at = now
                return True
            return False

        if isinstance(obj.get("soil"), dict):
            soil = self._normalize_soil(obj["soil"])
            if soil is not None:
                with self._lock:
                    self._soil = soil
                    self._soil_raw = text
                    self._soil_at = now
                return True
            return False

        if all(key in obj for key in ("led", "fan", "buz")):
            status = self._normalize_control(obj)
            if status is not None:
                with self._lock:
                    self._control = status
                    self._control_raw = text
                    self._control_at = now
                return True
        return False

    # -------------------------------------------------------------- normalizers

    @staticmethod
    def _normalize_control(obj: Dict[str, Any]) -> Optional[Dict[str, str]]:
        status: Dict[str, str] = {}
        for key in ("led", "fan", "buz"):
            value = obj.get(key)
            if isinstance(value, bool):
                return None
            text = str(value).strip()
            if text not in ALLOWED_VALUES[key]:
                return None
            status[key] = text
        return status

    @staticmethod
    def _normalize_rtc(obj: Dict[str, Any]) -> Optional[Dict[str, int]]:
        rtc: Dict[str, int] = {}
        for canonical, aliases in RTC_FIELD_ALIASES.items():
            value = None
            for alias in aliases:
                if alias in obj:
                    value = obj[alias]
                    break
            if value is None:
                return None
            try:
                rtc[canonical] = int(value)
            except (TypeError, ValueError):
                return None

        if not (1970 <= rtc["year"] <= 2099):
            return None
        if not (1 <= rtc["month"] <= 12):
            return None
        if not (1 <= rtc["day"] <= 31):
            return None
        if not (0 <= rtc["hour"] <= 23):
            return None
        if not (0 <= rtc["minute"] <= 59):
            return None
        if not (0 <= rtc["second"] <= 59):
            return None
        return rtc

    @staticmethod
    def _normalize_adc(obj: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        if "mv" not in obj:
            return None
        try:
            mv = int(obj["mv"])
        except (TypeError, ValueError):
            return None
        if not (0 <= mv <= 5000):
            return None

        result: Dict[str, Any] = {
            "mv": mv,
            "temp": None,
            "humi": None,
            "dht": None,
            "lux": None,
            "gy30": None,
        }

        for key, high in (("temp", 100), ("humi", 100), ("lux", 100000)):
            if key not in obj:
                continue
            try:
                value = int(obj[key])
            except (TypeError, ValueError):
                return None
            if not (0 <= value <= high):
                return None
            result[key] = value

        for key in ("dht", "gy30"):
            if key not in obj:
                continue
            try:
                value = int(obj[key])
            except (TypeError, ValueError):
                return None
            if value not in (0, 1):
                return None
            result[key] = value

        return result

    @staticmethod
    def _normalize_imu(obj: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        if "ok" not in obj:
            return None
        try:
            ok = int(obj["ok"])
        except (TypeError, ValueError):
            return None
        if ok not in (0, 1):
            return None

        result: Dict[str, Any] = {
            "ok": ok,
            "roll": None,
            "pitch": None,
            "yaw": None,
            "qw": None,
            "qx": None,
            "qy": None,
            "qz": None,
            "temp": None,
            "height": None,
            "pressure": None,
        }
        if ok == 0:
            return result

        ranges: Dict[str, Tuple[float, float]] = {
            "roll": (-720.0, 720.0),
            "pitch": (-720.0, 720.0),
            "yaw": (-720.0, 720.0),
            "qw": (-2.0, 2.0),
            "qx": (-2.0, 2.0),
            "qy": (-2.0, 2.0),
            "qz": (-2.0, 2.0),
            "temp": (-40.0, 125.0),
            "height": (-1000.0, 10000.0),
            "pressure": (0.0, 200000.0),
        }
        for key, (low, high) in ranges.items():
            if key not in obj:
                continue
            try:
                value = float(obj[key])
            except (TypeError, ValueError):
                return None
            if not math.isfinite(value) or not (low <= value <= high):
                return None
            result[key] = value

        if result["roll"] is None and result["qw"] is None:
            return None
        return result

    @staticmethod
    def _normalize_soil(obj: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        if "pct" not in obj:
            return None
        result: Dict[str, Any] = {
            "raw": None,
            "pct": None,
            "do": None,
            "ok": None,
        }

        if "raw" in obj:
            try:
                raw = int(obj["raw"])
            except (TypeError, ValueError):
                return None
            if not (0 <= raw <= 4095):
                return None
            result["raw"] = raw

        try:
            pct = int(obj["pct"])
        except (TypeError, ValueError):
            return None
        if not (0 <= pct <= 100):
            return None
        result["pct"] = pct

        for key in ("do", "ok"):
            if key not in obj:
                continue
            try:
                value = int(obj[key])
            except (TypeError, ValueError):
                return None
            if value not in (0, 1):
                return None
            result[key] = value

        return result

    # ------------------------------------------------------------------ snapshot

    @staticmethod
    def _pack(now: float, value: Any, at: Optional[float], raw: Optional[str]) -> Dict[str, Any]:
        if value is None:
            return {"value": None, "age": None, "raw": None}
        if isinstance(value, dict):
            value = dict(value)
        age = round(max(0.0, now - at), 2) if at is not None else None
        return {"value": value, "age": age, "raw": raw}

    def snapshot(self) -> Dict[str, Any]:
        with self._lock:
            now = time.monotonic()
            link_online = (
                self._link_online
                and self._last_seen is not None
                and (now - self._last_seen) <= LINK_STALE_SECONDS
            )
            return {
                "link": {
                    "online": link_online,
                    "mqtt_connected": self._mqtt_connected,
                    "broker": f"{self._host}:{self._port}",
                    "prefix": self._prefix,
                    "topics": dict(self.topics),
                    "last_seen_age": (
                        round(max(0.0, now - self._last_seen), 2)
                        if self._last_seen is not None
                        else None
                    ),
                },
                "rtc": self._pack(now, self._rtc, self._rtc_at, self._rtc_raw),
                "adc": self._pack(now, self._adc, self._adc_at, self._adc_raw),
                "imu": self._pack(now, self._imu, self._imu_at, self._imu_raw),
                "soil": self._pack(now, self._soil, self._soil_at, self._soil_raw),
                "control": self._pack(now, self._control, self._control_at, self._control_raw),
                "server_time": time.time(),
            }

    # ------------------------------------------------------------------ commands

    def publish_command(self, command: Dict[str, str]) -> Dict[str, Any]:
        payload = json.dumps(command, ensure_ascii=False, separators=(",", ":"))

        # Serialize command/echo pairs so concurrent browser requests do not
        # steal each other's echo.
        with self._cmd_lock:
            with self._lock:
                if not self._mqtt_connected or self._client is None:
                    raise MqttError("MQTT Broker 尚未连接")
                self._control = None
                self._control_raw = None
                self._control_at = None
                client = self._client

            info = client.publish(
                self.topics["cmd"],
                payload=payload.encode("utf-8"),
                qos=1,
                retain=False,
            )
            try:
                info.wait_for_publish(timeout=self._command_timeout)
            except Exception as exc:  # pragma: no cover - depends on paho version
                raise MqttError(f"MQTT 发布失败：{exc}") from exc

            deadline = time.monotonic() + self._command_timeout
            with self._lock:
                while self._control is None:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise MqttError("等待设备回显超时")
                    self._cond.wait(remaining)
                status = dict(self._control)
                raw = self._control_raw or ""

            return {"sent": payload, "raw": raw, "status": status}
