#!/usr/bin/env bash
# Start a local mosquitto broker + linux_MQTT web service + device simulator,
# then run the end-to-end checks.  Works offline on WSL loopback.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
LOG_DIR="${TMPDIR:-/tmp}/ertcs_mqtt_test.$$"
mkdir -p "$LOG_DIR"

BROKER="${MOSQUITTO_BIN:-$HOME/ertcs_mqtt/root/usr/sbin/mosquitto}"
BROKER_LIB="${MOSQUITTO_LIB:-$HOME/ertcs_mqtt/root/usr/lib/x86_64-linux-gnu}"
if [ ! -x "$BROKER" ]; then
  echo "mosquitto not found: $BROKER (set MOSQUITTO_BIN)" >&2
  exit 2
fi
if [ -d "$BROKER_LIB" ]; then
  export LD_LIBRARY_PATH="$BROKER_LIB:${LD_LIBRARY_PATH:-}"
fi

export ERTCS_MQTT_HOST="${ERTCS_MQTT_HOST:-127.0.0.1}"
export ERTCS_MQTT_PORT="${ERTCS_MQTT_PORT:-1883}"
export ERTCS_TOPIC_PREFIX="${ERTCS_TOPIC_PREFIX:-ertcs/v3}"
export ERTCS_HTTP_HOST="127.0.0.1"
export ERTCS_HTTP_PORT="${ERTCS_HTTP_PORT:-5051}"

CONF="$HERE/mosquitto_test.conf"
"$BROKER" -c "$CONF" >"$LOG_DIR/broker.log" 2>&1 &
BROKER_PID=$!
APP_PID=""
SIM_PID=""

cleanup() {
  if [ -n "${SIM_PID:-}" ]; then kill "$SIM_PID" 2>/dev/null || true; fi
  if [ -n "${APP_PID:-}" ]; then kill "$APP_PID" 2>/dev/null || true; fi
  if [ -n "${BROKER_PID:-}" ]; then kill "$BROKER_PID" 2>/dev/null || true; fi
  wait 2>/dev/null || true
}
trap cleanup EXIT INT TERM

sleep 1
python3 "$HERE/run.py" >"$LOG_DIR/app.log" 2>&1 &
APP_PID=$!
sleep 2
python3 "$HERE/sim_device.py" --host "$ERTCS_MQTT_HOST" --port "$ERTCS_MQTT_PORT" \
  --prefix "$ERTCS_TOPIC_PREFIX" >"$LOG_DIR/sim.log" 2>&1 &
SIM_PID=$!
sleep 2

python3 "$HERE/test_e2e.py" --http "http://127.0.0.1:$ERTCS_HTTP_PORT"
RC=$?

echo "--- logs: $LOG_DIR ---"
if [ $RC -ne 0 ]; then
  echo "== app.log =="; tail -n 40 "$LOG_DIR/app.log"
  echo "== sim.log =="; tail -n 40 "$LOG_DIR/sim.log"
  echo "== broker.log =="; tail -n 40 "$LOG_DIR/broker.log"
fi
exit $RC
