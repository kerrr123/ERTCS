from __future__ import annotations

import logging

from app import app, bridge


def main() -> None:
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )

    bridge.start()
    try:
        app.run(host="0.0.0.0", port=5050, threaded=True, use_reloader=False)
    finally:
        bridge.stop()


if __name__ == "__main__":
    main()
