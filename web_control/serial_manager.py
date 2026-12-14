from __future__ import annotations

import json
import threading
import time
from typing import Any, Dict, List, Optional

import serial
from serial.tools import list_ports

# 固件支持的字段和取值范围
ALLOWED_VALUES: Dict[str, set] = {
    "led": {"0", "1"},
    "fan": {"0", "1", "2"},
    "buz": {"0", "1"},
}

# 固件RTC键名为三位字母，这里统一转换为前端使用的完整字段名
RTC_FIELD_ALIASES: Dict[str, tuple] = {
    "year": ("yea", "year"),
    "month": ("mon", "month"),
    "day": ("day",),
    "hour": ("hou", "hour"),
    "minute": ("min", "minute"),
    "second": ("sec", "second"),
}


class SerialError(RuntimeError):
    """串口操作失败时抛出的异常。"""


class SerialManager:
    """线程安全的 USB 转串口管理器。

    固件会交替发送三类 JSON：
        控制回显：{"led":"1","fan":"0","buz":"0"}
        RTC 时间：{"rtc":{"yea":2018,"mon":1,"day":1,"hou":0,"min":0,"sec":0}}
        电压/温湿度/光照：{"adc":{"mv":1234,"temp":25,"humi":60,"dht":1,"lux":123,"gy30":1}}

    后台接收线程负责持续读取，命令发送只等待下一条控制回显，
    RTC/ADC 消息则缓存起来供网页查询。
    """

    def __init__(self, baudrate: int = 19200, read_timeout: float = 1.5) -> None:
        self._lock = threading.RLock()
        self._rx_cond = threading.Condition(self._lock)
        self._serial: Optional[serial.Serial] = None
        self._port: Optional[str] = None
        self._baudrate = baudrate
        self._read_timeout = read_timeout
        self._serial_timeout = 0.1

        self._reader_thread: Optional[threading.Thread] = None
        self._reader_stop = threading.Event()
        self._reader_error: Optional[str] = None

        self._latest_control: Optional[Dict[str, str]] = None
        self._latest_control_raw: Optional[str] = None
        self._latest_rtc: Optional[Dict[str, int]] = None
        self._latest_rtc_raw: Optional[str] = None
        self._latest_rtc_at: Optional[float] = None

        self._latest_adc: Optional[Dict[str, Any]] = None
        self._latest_adc_raw: Optional[str] = None
        self._latest_adc_at: Optional[float] = None

    @property
    def is_connected(self) -> bool:
        with self._lock:
            return bool(self._serial and self._serial.is_open)

    @property
    def port(self) -> Optional[str]:
        with self._lock:
            return self._port

    @property
    def baudrate(self) -> int:
        with self._lock:
            return self._baudrate

    @property
    def last_error(self) -> Optional[str]:
        with self._lock:
            return self._reader_error

    @staticmethod
    def list_ports() -> List[Dict[str, str]]:
        """返回当前系统可用的串口列表。"""
        ports: List[Dict[str, str]] = []
        for item in list_ports.comports():
            ports.append(
                {
                    "device": item.device,
                    "description": item.description or "",
                    "hwid": item.hwid or "",
                }
            )
        ports.sort(key=lambda item: item["device"])
        return ports

    def connect(self, port: str, baudrate: int = 19200) -> None:
        port = (port or "").strip()
        if not port:
            raise SerialError("请选择串口")
        if baudrate <= 0:
            raise SerialError("波特率无效")

        self.disconnect()

        with self._lock:
            try:
                ser = serial.Serial(
                    port=port,
                    baudrate=baudrate,
                    bytesize=serial.EIGHTBITS,
                    parity=serial.PARITY_NONE,
                    stopbits=serial.STOPBITS_ONE,
                    timeout=self._serial_timeout,
                    write_timeout=1.0,
                    dsrdtr=False,
                )
            except (serial.SerialException, ValueError, OSError) as exc:
                raise SerialError(f"打开串口 {port} 失败：{exc}") from exc

            self._serial = ser
            self._port = port
            self._baudrate = baudrate
            self._reader_error = None
            self._clear_rx_state_locked()

            try:
                ser.reset_input_buffer()
            except (serial.SerialException, OSError):
                pass

            self._reader_stop.clear()
            self._reader_thread = threading.Thread(
                target=self._reader_loop,
                args=(ser,),
                name="stm32-serial-reader",
                daemon=True,
            )
            self._reader_thread.start()

    def disconnect(self) -> None:
        with self._lock:
            thread = self._reader_thread
            self._reader_thread = None
            self._reader_stop.set()
            self._close_serial_locked()
            self._clear_rx_state_locked()
            self._rx_cond.notify_all()

        if thread is not None and thread is not threading.current_thread():
            thread.join(timeout=1.0)

    def _close_serial_locked(self) -> None:
        if self._serial is not None:
            try:
                self._serial.close()
            except (serial.SerialException, OSError):
                pass
        self._serial = None
        self._port = None

    def _clear_rx_state_locked(self) -> None:
        self._latest_control = None
        self._latest_control_raw = None
        self._latest_rtc = None
        self._latest_rtc_raw = None
        self._latest_rtc_at = None
        self._latest_adc = None
        self._latest_adc_raw = None
        self._latest_adc_at = None

    def _reader_loop(self, ser: serial.Serial) -> None:
        buffer = bytearray()

        while not self._reader_stop.is_set():
            try:
                waiting = ser.in_waiting
            except (serial.SerialException, OSError, AttributeError):
                waiting = 0

            try:
                chunk = ser.read(waiting if waiting > 0 else 1)
            except (serial.SerialException, OSError) as exc:
                with self._lock:
                    if not self._reader_stop.is_set():
                        self._reader_error = f"串口读取失败：{exc}"
                        self._close_serial_locked()
                        self._clear_rx_state_locked()
                        self._rx_cond.notify_all()
                return

            if not chunk:
                continue

            buffer.extend(chunk)

            while b"\n" in buffer:
                line, _, rest = buffer.partition(b"\n")
                buffer = bytearray(rest)
                self._handle_line(line)

    def _handle_line(self, line: bytes) -> None:
        text = line.decode("utf-8", errors="replace").strip()
        if not text:
            return

        try:
            obj = json.loads(text)
        except json.JSONDecodeError:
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
                self._rx_cond.notify_all()
            return

        if isinstance(obj.get("adc"), dict):
            adc = self._normalize_adc(obj["adc"])
            if adc is None:
                return
            with self._lock:
                self._latest_adc = adc
                self._latest_adc_raw = text
                self._latest_adc_at = time.monotonic()
                self._rx_cond.notify_all()
            return

        if all(key in obj for key in ("led", "fan", "buz")):
            status = self._normalize_control(obj)
            if status is None:
                return
            with self._lock:
                self._latest_control = status
                self._latest_control_raw = text
                self._rx_cond.notify_all()

    @staticmethod
    def _normalize_control(obj: Dict[str, Any]) -> Optional[Dict[str, str]]:
        status: Dict[str, str] = {}
        for key in ("led", "fan", "buz"):
            if key not in obj:
                return None
            value = obj[key]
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

        value = obj["mv"]
        if isinstance(value, bool):
            return None

        try:
            mv = int(value)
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

        # 新版固件把 DHT11 温湿度合并进同一个 adc 帧；旧固件没有这些字段。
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

    def send_command(self, command: Dict[str, str]) -> Dict[str, Any]:
        """发送一帧控制命令，只等待控制回显，自动忽略 RTC 消息。"""
        payload = json.dumps(command, ensure_ascii=False, separators=(",", ":"))

        with self._lock:
            ser = self._serial
            if ser is None or not ser.is_open:
                raise SerialError(self._reader_error or "串口未连接")

            self._latest_control = None
            self._latest_control_raw = None

            try:
                ser.write(payload.encode("utf-8") + b"\r\n")
                ser.flush()
            except (serial.SerialException, OSError) as exc:
                self._close_serial_locked()
                self._clear_rx_state_locked()
                self._rx_cond.notify_all()
                raise SerialError(f"串口发送失败：{exc}") from exc

            deadline = time.monotonic() + self._read_timeout
            while self._latest_control is None:
                if self._serial is None:
                    raise SerialError(self._reader_error or "串口连接已断开")

                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise SerialError("等待设备回显超时，请检查串口连接和固件是否运行")

                self._rx_cond.wait(remaining)

            status = self._latest_control
            raw = self._latest_control_raw or ""
            self._latest_control = None
            self._latest_control_raw = None

            return {"sent": payload, "raw": raw, "status": status}

    def get_latest_time(self) -> Dict[str, Any]:
        """返回后台线程最近一次收到的 RTC 时间。"""
        with self._lock:
            if self._serial is None or not self._serial.is_open:
                raise SerialError(self._reader_error or "串口未连接")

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
        """返回后台线程最近一次收到的 PB0 电压、DHT11 温湿度和 GY-30 光照。"""
        with self._lock:
            if self._serial is None or not self._serial.is_open:
                raise SerialError(self._reader_error or "串口未连接")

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