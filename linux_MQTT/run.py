from __future__ import annotations

import logging
import os

from app import app, bridge


def main() -> None:
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )
    # Start the MQTT client before serving; connect_async retries in the
    # background, so the web UI stays available even if the broker is down.
    bridge.start()

    host = os.environ.get("ERTCS_HTTP_HOST", "0.0.0.0")
    port = int(os.environ.get("ERTCS_HTTP_PORT", "5051"))
    app.run(host=host, port=port, threaded=True, use_reloader=False)


if __name__ == "__main__":
    main()
