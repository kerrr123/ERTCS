from __future__ import annotations

import json
import logging
import math
import socket
import threading
import time
from typing import Any, Dict, List, Optional, Tuple

LOGGER = logging.getLogger("ertcs.tcp")

# A live device sends RTC/ADC every second.  If the socket is still ESTAB
# but no bytes arrive for this long, treat it as a half-open connection.
CLIENT_IDLE_TIMEOUT = 20.0

ALLOWED_VALUES: Dict[str, set] = {
    "led": {"0", "1"},
    "fan": {"0", "1", "2"},
    "buz": {"0", "1"},
}

RTC_FIELD_ALIASES: Dict[str, tuple] = {
    "year": ("yea", "year"),
    "month": ("mon", "month"),
    "day": ("day",),
    "hour": ("hou", "hour"),
    "minute": ("min", "minute"),
    "second": ("sec", "second"),
}


class TcpError(RuntimeError):
    """TCP 链路操作失败。"""


class TcpBridge:
    """监听 4999 端口，接收 ESP8266 的 JSON 上报并下发控制命令。"""

    def __init__(
        self,
        host: str = "0.0.0.0",
        port: int = 4999,
        command_timeout: float = 1.5,
    ) -> None:
        self._host = host
        self._port = port
        self._command_timeout = command_timeout

        self._lock = threading.RLock()
        self._cond = threading.Condition(self._lock)
        self._stop = threading.Event()

        self._server: Optional[socket.socket] = None
        self._client: Optional[socket.socket] = None
        self._client_addr: Optional[Tuple[str, int]] = None
        self._accept_thread: Optional[threading.Thread] = None

        self._latest_control: Optional[Dict[str, str]] = None
        self._latest_control_raw: Optional[str] = None
        self._latest_rtc: Optional[Dict[str, int]] = None
        self._latest_rtc_raw: Optional[str] = None
        self._latest_rtc_at: Optional[float] = None
        self._latest_adc: Optional[Dict[str, Any]] = None
        self._latest_adc_raw: Optional[str] = None
        self._latest_adc_at: Optional[float] = None
        self._latest_imu: Optional[Dict[str, Any]] = None
        self._latest_imu_raw: Optional[str] = None
        self._latest_imu_at: Optional[float] = None

    @property
    def connected(self) -> bool:
        with self._lock:
            return self._client is not None

    def start(self) -> None:
        if self._accept_thread is not None:
            return

        server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind((self._host, self._port))
        server.listen(1)
        server.settimeout(0.5)
        self._server = server
        self._stop.clear()
        self._accept_thread = threading.Thread(
            target=self._accept_loop,
            name="esp8266-tcp",
            daemon=True,
        )
        self._accept_thread.start()
        LOGGER.info("TCP 服务器监听 %s:%s", self._host, self._port)

    def stop(self) -> None:
        self._stop.set()
        with self._lock:
            client = self._client
            self._client = None
            self._client_addr = None
            server = self._server
            self._server = None
            self._clear_state_locked()
            self._cond.notify_all()

        for sock in (client, server):
            if sock is not None:
                try:
                    sock.close()
                except OSError:
                    pass

        thread = self._accept_thread
        self._accept_thread = None
        if thread is not None:
            thread.join(timeout=1.0)

    def _accept_loop(self) -> None:
        server = self._server
        if server is None:
            return

        while not self._stop.is_set():
            try:
                conn, addr = server.accept()
            except socket.timeout:
                continue
            except OSError:
                break

            with self._lock:
                old = self._client
                self._client = conn
                self._client_addr = addr
                self._clear_state_locked()
                self._cond.notify_all()

            if old is not None:
                try:
                    old.close()
                except OSError:
                    pass

            LOGGER.info("ESP8266 已连接：%s:%s", addr[0], addr[1])
            self._client_loop(conn, addr)
            LOGGER.info("ESP8266 已断开：%s:%s", addr[0], addr[1])

    def _client_loop(self, conn: socket.socket, addr: Tuple[str, int]) -> None:
        buffer = bytearray()
        conn.settimeout(0.5)
        last_data = time.monotonic()

        try:
            conn.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
            if hasattr(socket, "TCP_KEEPIDLE"):
                conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPIDLE, 10)
            if hasattr(socket, "TCP_KEEPINTVL"):
                conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPINTVL, 5)
            if hasattr(socket, "TCP_KEEPCNT"):
                conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_KEEPCNT, 3)
        except OSError:
            pass

        try:
            while not self._stop.is_set():
                try:
                    chunk = conn.recv(1024)
                except socket.timeout:
                    if time.monotonic() - last_data > CLIENT_IDLE_TIMEOUT:
                        LOGGER.warning(
                            "ESP8266 超过 %.0f 秒无数据，关闭半开连接：%s:%s",
                            CLIENT_IDLE_TIMEOUT,
                            addr[0],
                            addr[1],
                        )
                        break
                    continue
                except OSError:
                    break

                if not chunk:
                    break

                last_data = time.monotonic()
                buffer.extend(chunk)
                while b"\n" in buffer:
                    line, _, rest = buffer.partition(b"\n")
                    buffer = bytearray(rest)
                    self._handle_line(line.strip())
        finally:
            try:
                conn.close()
            except OSError:
                pass

            with self._lock:
                if self._client is conn:
                    self._client = None
                    self._client_addr = None
                    self._clear_state_locked()
                    self._cond.notify_all()

    def _handle_line(self, line: bytes) -> None:
        if not line:
            return

        text = line.decode("utf-8", errors="replace").strip()
        if not text:
            return

        try:
            obj = json.loads(text)
        except json.JSONDecodeError:
            LOGGER.debug("忽略非 JSON 数据：%s", text)
            return

        if not isinstance(obj, dict):
            return

        if isinstance(obj.get("rtc"), dict):
            rtc = self._normalize_rtc(obj["rtc"])
            if rtc is None:
                return
            with self._lock:
                self._latest_rtc = rtc
                self._latest_rtc_raw = text
                self._latest_rtc_at = time.monotonic()
                self._cond.notify_all()
            return

        if isinstance(obj.get("adc"), dict):
            adc = self._normalize_adc(obj["adc"])
            if adc is None:
                return
            with self._lock:
                self._latest_adc = adc
                self._latest_adc_raw = text
                self._latest_adc_at = time.monotonic()
                self._cond.notify_all()
            return

        if isinstance(obj.get("imu"), dict):
            imu = self._normalize_imu(obj["imu"])
            if imu is None:
                return
            with self._lock:
                self._latest_imu = imu
                self._latest_imu_raw = text
                self._latest_imu_at = time.monotonic()
                self._cond.notify_all()
            return

        if all(key in obj for key in ("led", "fan", "buz")):
            status = self._normalize_control(obj)
            if status is None:
                return
            with self._lock:
                self._latest_control = status
                self._latest_control_raw = text
                self._cond.notify_all()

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

        if "temp" in obj:
            try:
                temp = int(obj["temp"])
            except (TypeError, ValueError):
                return None
            if not (0 <= temp <= 100):
                return None
            result["temp"] = temp

        if "humi" in obj:
            try:
                humi = int(obj["humi"])
            except (TypeError, ValueError):
                return None
            if not (0 <= humi <= 100):
                return None
            result["humi"] = humi

        if "dht" in obj:
            try:
                dht = int(obj["dht"])
            except (TypeError, ValueError):
                return None
            if dht not in (0, 1):
                return None
            result["dht"] = dht

        if "lux" in obj:
            try:
                lux = int(obj["lux"])
            except (TypeError, ValueError):
                return None
            if not (0 <= lux <= 100000):
                return None
            result["lux"] = lux

        if "gy30" in obj:
            try:
                gy30 = int(obj["gy30"])
            except (TypeError, ValueError):
                return None
            if gy30 not in (0, 1):
                return None
            result["gy30"] = gy30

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

    def _clear_state_locked(self) -> None:
        self._latest_control = None
        self._latest_control_raw = None
        self._latest_rtc = None
        self._latest_rtc_raw = None
        self._latest_rtc_at = None
        self._latest_adc = None
        self._latest_adc_raw = None
        self._latest_adc_at = None
        self._latest_imu = None
        self._latest_imu_raw = None
        self._latest_imu_at = None

    def get_link_status(self) -> Dict[str, Any]:
        with self._lock:
            peer = None
            if self._client_addr is not None:
                peer = f"{self._client_addr[0]}:{self._client_addr[1]}"
            return {
                "connected": self._client is not None,
                "peer": peer,
                "host": self._host,
                "port": self._port,
                "endpoint": f"{self._host}:{self._port}",
            }

    def send_command(self, command: Dict[str, str]) -> Dict[str, Any]:
        payload = json.dumps(command, ensure_ascii=False, separators=(",", ":"))

        with self._lock:
            conn = self._client
            if conn is None:
                raise TcpError("ESP8266 尚未连接 TCP 服务器")

            self._latest_control = None
            self._latest_control_raw = None

            try:
                conn.sendall(payload.encode("utf-8") + b"\r\n")
            except OSError as exc:
                self._close_client_locked()
                raise TcpError(f"TCP 发送失败：{exc}") from exc

            deadline = time.monotonic() + self._command_timeout
            while self._latest_control is None:
                if self._client is None:
                    raise TcpError("ESP8266 TCP 连接已断开")
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TcpError("等待设备回显超时")
                self._cond.wait(remaining)

            status = self._latest_control
            raw = self._latest_control_raw or ""
            self._latest_control = None
            self._latest_control_raw = None
            return {"sent": payload, "raw": raw, "status": status}

    def get_latest_time(self) -> Dict[str, Any]:
        with self._lock:
            if self._client is None:
                raise TcpError("ESP8266 尚未连接 TCP 服务器")
            if self._latest_rtc is None:
                return {"rtc": None, "age": None, "raw": None}
            age = None
            if self._latest_rtc_at is not None:
                age = max(0.0, time.monotonic() - self._latest_rtc_at)
            return {
                "rtc": dict(self._latest_rtc),
                "age": age,
                "raw": self._latest_rtc_raw,
            }

    def get_latest_adc(self) -> Dict[str, Any]:
        with self._lock:
            if self._client is None:
                raise TcpError("ESP8266 尚未连接 TCP 服务器")
            if self._latest_adc is None:
                return {
                    "mv": None,
                    "temp": None,
                    "humi": None,
                    "dht": None,
                    "lux": None,
                    "gy30": None,
                    "age": None,
                    "raw": None,
                }
            age = None
            if self._latest_adc_at is not None:
                age = max(0.0, time.monotonic() - self._latest_adc_at)
            return {
                **self._latest_adc,
                "age": age,
                "raw": self._latest_adc_raw,
            }

    def get_latest_imu(self) -> Dict[str, Any]:
        with self._lock:
            if self._client is None:
                raise TcpError("ESP8266 尚未连接 TCP 服务器")
            if self._latest_imu is None:
                return {"imu": None, "age": None, "raw": None}
            age = None
            if self._latest_imu_at is not None:
                age = max(0.0, time.monotonic() - self._latest_imu_at)
            return {
                "imu": dict(self._latest_imu),
                "age": age,
                "raw": self._latest_imu_raw,
            }

    def _close_client_locked(self) -> None:
        client = self._client
        self._client = None
        self._client_addr = None
        self._clear_state_locked()
        self._cond.notify_all()
        if client is not None:
            try:
                client.close()
            except OSError:
                pass
