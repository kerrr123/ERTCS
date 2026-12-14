from __future__ import annotations

import sys
import time

import serial


def main() -> None:
    port = sys.argv[1] if len(sys.argv) > 1 else "COM4"
    mode = sys.argv[2] if len(sys.argv) > 2 else "query"
    seconds = float(sys.argv[3]) if len(sys.argv) > 3 else 5.0

    ser = serial.Serial(port, 19200, timeout=0.2)
    print(f"OPENED {port} 19200 8N1, mode={mode}", flush=True)

    if mode == "query":
        time.sleep(0.1)
        ser.reset_input_buffer()
        ser.write(b"{}\r\n")
        ser.flush()

    print("LISTENING...", flush=True)
    end = time.time() + seconds
    data = bytearray()
    while time.time() < end:
        chunk = ser.read(256)
        if chunk:
            data.extend(chunk)

    ser.close()
    print(f"BYTES: {len(data)}")
    print(data.decode("utf-8", errors="replace"))


if __name__ == "__main__":
    main()
