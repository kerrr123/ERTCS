const els = {
  connBadge: document.getElementById("connBadge"),
  connDetail: document.getElementById("connDetail"),
  tcpPeer: document.getElementById("tcpPeer"),
  refreshLinkBtn: document.getElementById("refreshLinkBtn"),

  ledToggle: document.getElementById("ledToggle"),
  ledState: document.getElementById("ledState"),
  ledValue: document.getElementById("ledValue"),

  fanControl: document.getElementById("fanControl"),
  fanButtons: Array.from(document.querySelectorAll("#fanControl button")),
  fanState: document.getElementById("fanState"),
  fanValue: document.getElementById("fanValue"),

  buzToggle: document.getElementById("buzToggle"),
  buzState: document.getElementById("buzState"),
  buzValue: document.getElementById("buzValue"),

  sendBtn: document.getElementById("sendBtn"),
  refreshStatusBtn: document.getElementById("refreshStatusBtn"),
  clearLogBtn: document.getElementById("clearLogBtn"),
  statusJson: document.getElementById("statusJson"),
  lastResult: document.getElementById("lastResult"),
  log: document.getElementById("log"),

  clockBadge: document.getElementById("clockBadge"),
  rtcClock: document.getElementById("rtcClock"),
  rtcDate: document.getElementById("rtcDate"),
  rtcTime: document.getElementById("rtcTime"),
  rtcAge: document.getElementById("rtcAge"),

  adcBadge: document.getElementById("adcBadge"),
  adcValue: document.getElementById("adcValue"),
  adcVolt: document.getElementById("adcVolt"),
  dhtTemp: document.getElementById("dhtTemp"),
  dhtHumi: document.getElementById("dhtHumi"),
  gyLux: document.getElementById("gyLux"),
  adcAge: document.getElementById("adcAge"),

  imuBadge: document.getElementById("imuBadge"),
  imuBoard: document.getElementById("imuBoard"),
  imuRoll: document.getElementById("imuRoll"),
  imuPitch: document.getElementById("imuPitch"),
  imuYaw: document.getElementById("imuYaw"),
  imuTemp: document.getElementById("imuTemp"),
  imuHeight: document.getElementById("imuHeight"),
  imuPressure: document.getElementById("imuPressure"),
  imuQw: document.getElementById("imuQw"),
  imuQx: document.getElementById("imuQx"),
  imuQy: document.getElementById("imuQy"),
  imuQz: document.getElementById("imuQz"),
  imuAge: document.getElementById("imuAge"),
};

const state = { led: "0", fan: "0", buz: "0" };
let connected = false;
let busy = false;
let queuedCommand = null;
let clockTimer = null;
let timeBusy = false;
let adcBusy = false;
let imuBusy = false;
let imuTimer = null;
let imuTarget = { w: 1, x: 0, y: 0, z: 0 };
let imuCurrent = { w: 1, x: 0, y: 0, z: 0 };

async function api(path, options = {}) {
  const response = await fetch(path, {
    headers: { "Content-Type": "application/json" },
    ...options,
  });

  let data;
  try {
    data = await response.json();
  } catch (error) {
    throw new Error(`服务器返回了无法解析的响应（HTTP ${response.status}）`);
  }

  if (!response.ok) {
    throw new Error(data.error || data.message || `HTTP ${response.status}`);
  }

  return data;
}

function log(kind, message) {
  const line = document.createElement("div");
  line.className = `log-line ${kind}`;
  const time = new Date().toLocaleTimeString("zh-CN", { hour12: false });
  const tag = kind.toUpperCase().padEnd(3, " ");
  line.textContent = `[${time}] ${tag} ${message}`;
  els.log.appendChild(line);
  els.log.scrollTop = els.log.scrollHeight;
}

function setResult(kind, text) {
  els.lastResult.textContent = text;
  els.lastResult.className = `result-line ${kind}`;
}

const pad2 = (value) => String(value).padStart(2, "0");

function setClockWaiting(text = "等待时间") {
  els.clockBadge.textContent = text;
  els.clockBadge.className = "badge waiting";
  els.rtcClock.textContent = "---- -- -- --:--:--";
  els.rtcDate.textContent = "--";
  els.rtcTime.textContent = "--";
  els.rtcAge.textContent = "--";
}

function setAdcWaiting(text = "等待数据") {
  els.adcBadge.textContent = text;
  els.adcBadge.className = "badge waiting";
  els.adcValue.textContent = "-- mV";
  els.adcVolt.textContent = "-- V";
  els.dhtTemp.textContent = "-- ℃";
  els.dhtHumi.textContent = "-- %RH";
  els.gyLux.textContent = "-- lx";
  els.adcAge.textContent = "--";
}

function applyAdc(data) {
  if (!data || data.mv === null || data.mv === undefined) {
    setAdcWaiting();
    return;
  }

  const millivolts = Number(data.mv);
  const hasTemp = data.temp !== null && data.temp !== undefined && Number.isFinite(Number(data.temp));
  const hasHumi = data.humi !== null && data.humi !== undefined && Number.isFinite(Number(data.humi));
  const hasLux = data.lux !== null && data.lux !== undefined && Number.isFinite(Number(data.lux));
  const dhtAvailable = data.dht !== null && data.dht !== undefined;
  const dhtMissing = data.dht === 0 || data.dht === "0";
  const gyAvailable = data.gy30 !== null && data.gy30 !== undefined;
  const gyMissing = data.gy30 === 0 || data.gy30 === "0";
  const noValidDht = dhtMissing && Number(data.temp) === 0 && Number(data.humi) === 0;
  const noValidGy = gyMissing && Number(data.lux) === 0;
  const age = data.age;

  els.adcValue.textContent = `${millivolts} mV`;
  els.adcVolt.textContent = `${(millivolts / 1000).toFixed(2)} V`;
  els.dhtTemp.textContent = hasTemp && !noValidDht ? `${Number(data.temp)} ℃` : "-- ℃";
  els.dhtHumi.textContent = hasHumi && !noValidDht ? `${Number(data.humi)} %RH` : "-- %RH";
  els.gyLux.textContent = hasLux && !noValidGy ? `${Number(data.lux)} lx` : "-- lx";
  els.adcAge.textContent = typeof age === "number" ? `${age.toFixed(1)} s` : "--";

  const dhtBad = dhtAvailable && dhtMissing;
  const gyBad = gyAvailable && gyMissing;
  const anyEnv = dhtAvailable || gyAvailable;

  if (!(typeof age === "number" && age <= 3.0)) {
    els.adcBadge.textContent = "数据延迟";
    els.adcBadge.className = "badge offline";
  } else if (dhtBad || gyBad) {
    const names = [];
    if (dhtBad) names.push("DHT11");
    if (gyBad) names.push("GY-30");
    els.adcBadge.textContent = `${names.join(" / ")} 异常`;
    els.adcBadge.className = "badge offline";
  } else if (anyEnv) {
    els.adcBadge.textContent = "环境同步";
    els.adcBadge.className = "badge online";
  } else {
    els.adcBadge.textContent = "电压同步";
    els.adcBadge.className = "badge online";
  }
}

function applyRtc(rtc, age) {
  if (!rtc) {
    setClockWaiting();
    return;
  }

  const date = `${rtc.year}-${pad2(rtc.month)}-${pad2(rtc.day)}`;
  const time = `${pad2(rtc.hour)}:${pad2(rtc.minute)}:${pad2(rtc.second)}`;

  els.rtcClock.textContent = `${date} ${time}`;
  els.rtcDate.textContent = `${rtc.year}年${pad2(rtc.month)}月${pad2(rtc.day)}日`;
  els.rtcTime.textContent = time;
  els.rtcAge.textContent = typeof age === "number" ? `${age.toFixed(1)} s` : "--";

  if (typeof age === "number" && age <= 3.0) {
    els.clockBadge.textContent = "RTC 同步";
    els.clockBadge.className = "badge online";
  } else {
    els.clockBadge.textContent = "RTC 延迟";
    els.clockBadge.className = "badge offline";
  }
}

function setImuWaiting(text = "等待姿态") {
  els.imuBadge.textContent = text;
  els.imuBadge.className = "badge waiting";
  els.imuRoll.textContent = "--";
  els.imuPitch.textContent = "--";
  els.imuYaw.textContent = "--";
  els.imuTemp.textContent = "--";
  els.imuHeight.textContent = "--";
  els.imuPressure.textContent = "--";
  els.imuQw.textContent = "--";
  els.imuQx.textContent = "--";
  els.imuQy.textContent = "--";
  els.imuQz.textContent = "--";
  els.imuAge.textContent = "--";
}

function formatNumber(value, digits = 1) {
  const number = Number(value);
  return value !== null && value !== undefined && Number.isFinite(number)
    ? number.toFixed(digits)
    : "--";
}

function normalizeQuat(q) {
  if (!q) {
    return null;
  }
  const w = Number(q.w);
  const x = Number(q.x);
  const y = Number(q.y);
  const z = Number(q.z);
  const norm = Math.hypot(w, x, y, z);
  if (![w, x, y, z].every(Number.isFinite) || norm < 1e-6) {
    return null;
  }
  return { w: w / norm, x: x / norm, y: y / norm, z: z / norm };
}

function eulerToQuat(rollDeg, pitchDeg, yawDeg) {
  const cr = Math.cos((rollDeg * Math.PI) / 360);
  const sr = Math.sin((rollDeg * Math.PI) / 360);
  const cp = Math.cos((pitchDeg * Math.PI) / 360);
  const sp = Math.sin((pitchDeg * Math.PI) / 360);
  const cy = Math.cos((yawDeg * Math.PI) / 360);
  const sy = Math.sin((yawDeg * Math.PI) / 360);
  return {
    w: cr * cp * cy + sr * sp * sy,
    x: sr * cp * cy - cr * sp * sy,
    y: cr * sp * cy + sr * cp * sy,
    z: cr * cp * sy - sr * sp * cy,
  };
}

function quatDot(a, b) {
  return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
}

function quatSlerp(a, b, t) {
  let dot = quatDot(a, b);
  let bx = b.x;
  let by = b.y;
  let bz = b.z;
  let bw = b.w;

  if (dot < 0) {
    dot = -dot;
    bx = -bx;
    by = -by;
    bz = -bz;
    bw = -bw;
  }

  if (dot > 0.9995) {
    return normalizeQuat({
      w: a.w + (bw - a.w) * t,
      x: a.x + (bx - a.x) * t,
      y: a.y + (by - a.y) * t,
      z: a.z + (bz - a.z) * t,
    });
  }

  const theta0 = Math.acos(Math.min(1, dot));
  const theta = theta0 * t;
  const sinTheta = Math.sin(theta);
  const sinTheta0 = Math.sin(theta0);
  const s0 = Math.cos(theta) - dot * sinTheta / sinTheta0;
  const s1 = sinTheta / sinTheta0;

  return {
    w: a.w * s0 + bw * s1,
    x: a.x * s0 + bx * s1,
    y: a.y * s0 + by * s1,
    z: a.z * s0 + bz * s1,
  };
}

function mat3Mul(a, b) {
  const out = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
  for (let row = 0; row < 3; row += 1) {
    for (let col = 0; col < 3; col += 1) {
      out[row][col] =
        a[row][0] * b[0][col] +
        a[row][1] * b[1][col] +
        a[row][2] * b[2][col];
    }
  }
  return out;
}

function quatToCssMatrix(q) {
  const w = q.w;
  const x = q.x;
  const y = q.y;
  const z = q.z;
  const rotation = [
    [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
    [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
    [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
  ];
  // Sensor axes (x right, y forward, z up) -> CSS axes (x right, y down, z forward).
  const axisMap = [[1, 0, 0], [0, 0, -1], [0, 1, 0]];
  const axisMapT = [
    [axisMap[0][0], axisMap[1][0], axisMap[2][0]],
    [axisMap[0][1], axisMap[1][1], axisMap[2][1]],
    [axisMap[0][2], axisMap[1][2], axisMap[2][2]],
  ];
  const m = mat3Mul(mat3Mul(axisMap, rotation), axisMapT);
  return `matrix3d(${m[0][0]},${m[1][0]},${m[2][0]},0,${m[0][1]},${m[1][1]},${m[2][1]},0,${m[0][2]},${m[1][2]},${m[2][2]},0,0,0,0,1)`;
}

function applyImu(data) {
  const imu = data && data.imu;
  if (!imu || imu.ok !== 1) {
    setImuWaiting(imu && imu.ok === 0 ? "IMU 异常" : "等待姿态");
    return;
  }

  const roll = Number(imu.roll);
  const pitch = Number(imu.pitch);
  const yaw = Number(imu.yaw);

  els.imuRoll.textContent = formatNumber(imu.roll, 1);
  els.imuPitch.textContent = formatNumber(imu.pitch, 1);
  els.imuYaw.textContent = formatNumber(imu.yaw, 1);
  const temp = Number(imu.temp);
  const height = Number(imu.height);
  const pressure = Number(imu.pressure);
  els.imuTemp.textContent = Number.isFinite(temp) && Math.abs(temp) >= 0.05 ? formatNumber(imu.temp, 1) : "--";
  els.imuHeight.textContent = Number.isFinite(height) && Math.abs(height) >= 0.005 ? formatNumber(imu.height, 2) : "--";
  els.imuPressure.textContent = Number.isFinite(pressure) && pressure > 0.5 ? formatNumber(imu.pressure, 1) : "--";
  els.imuQw.textContent = formatNumber(imu.qw, 3);
  els.imuQx.textContent = formatNumber(imu.qx, 3);
  els.imuQy.textContent = formatNumber(imu.qy, 3);
  els.imuQz.textContent = formatNumber(imu.qz, 3);

  const quaternion = normalizeQuat({ w: imu.qw, x: imu.qx, y: imu.qy, z: imu.qz });
  if (quaternion) {
    imuTarget = quaternion;
  } else if ([roll, pitch, yaw].every(Number.isFinite)) {
    imuTarget = eulerToQuat(roll, pitch, yaw);
  } else {
    setImuWaiting("姿态数据无效");
    return;
  }

  const age = Number(data.age);
  const fresh = Number.isFinite(age) && age <= 1.0;
  els.imuBadge.textContent = fresh ? "IMU 同步" : "数据延迟";
  els.imuBadge.className = `badge ${fresh ? "online" : "offline"}`;
  els.imuAge.textContent = Number.isFinite(age) ? `${age.toFixed(1)} s` : "--";
}

async function refreshImu() {
  if (!connected || imuBusy) {
    return;
  }

  imuBusy = true;
  try {
    const data = await api("/api/imu");
    if (connected) {
      applyImu(data);
    }
  } catch (error) {
    if (connected) {
      setImuWaiting("姿态读取失败");
    }
  } finally {
    imuBusy = false;
  }
}

function startImuPolling() {
  stopImuPolling();
  void refreshImu();
  imuTimer = setInterval(() => {
    void refreshImu();
  }, 200);
}

function stopImuPolling() {
  if (imuTimer !== null) {
    clearInterval(imuTimer);
    imuTimer = null;
  }
  setImuWaiting();
}

function animateImu() {
  const next = quatSlerp(imuCurrent, imuTarget, 0.16);
  if (next) {
    imuCurrent = next;
  }
  els.imuBoard.style.transform = `rotateX(-50deg) rotateY(-28deg) ${quatToCssMatrix(imuCurrent)}`;
  requestAnimationFrame(animateImu);
}

function setControlsBusy(value) {
  const disabled = value || !connected;
  els.ledToggle.disabled = disabled;
  els.buzToggle.disabled = disabled;
  els.fanButtons.forEach((button) => {
    button.disabled = disabled;
  });
  els.sendBtn.disabled = disabled;
  els.refreshStatusBtn.disabled = disabled;
}

function setConnected(value, peer = "") {
  const wasConnected = connected;
  connected = Boolean(value);
  setControlsBusy(false);

  if (connected) {
    els.connBadge.textContent = "已连接";
    els.connBadge.className = "badge online";
    els.connDetail.textContent = peer ? `ESP8266 · ${peer}` : "ESP8266 已连接";
    els.tcpPeer.textContent = peer || "已连接";
    if (!wasConnected) {
      setResult("muted", "ESP8266 已连接，可下发指令");
      startClockPolling();
      startImuPolling();
    }
  } else {
    els.connBadge.textContent = "未连接";
    els.connBadge.className = "badge offline";
    els.connDetail.textContent = "等待 ESP8266 连接";
    els.tcpPeer.textContent = "--";
    if (wasConnected) {
      setResult("muted", "ESP8266 连接已断开");
    }
    stopClockPolling();
    stopImuPolling();
  }
}

function updateStateUI() {
  const ledOn = state.led === "1";
  els.ledToggle.checked = ledOn;
  els.ledState.textContent = ledOn ? "开启" : "关闭";
  els.ledState.className = `state-pill ${ledOn ? "on" : "off"}`;
  els.ledValue.textContent = `"${state.led}"`;

  const buzOn = state.buz === "1";
  els.buzToggle.checked = buzOn;
  els.buzState.textContent = buzOn ? "开启" : "关闭";
  els.buzState.className = `state-pill ${buzOn ? "on" : "off"}`;
  els.buzValue.textContent = `"${state.buz}"`;

  let fanText = "停止";
  let fanClass = "off";
  if (state.fan === "1") {
    fanText = "正转";
    fanClass = "on";
  } else if (state.fan === "2") {
    fanText = "反转";
    fanClass = "rev";
  }
  els.fanState.textContent = fanText;
  els.fanState.className = `state-pill ${fanClass}`;
  els.fanValue.textContent = `"${state.fan}"`;
  els.fanButtons.forEach((button) => {
    button.classList.toggle("active", button.dataset.value === state.fan);
  });

  els.statusJson.textContent = JSON.stringify(state, null, 2);
}

function applyStatus(status) {
  if (!status) {
    return;
  }

  for (const key of ["led", "fan", "buz"]) {
    if (status[key] !== undefined) {
      state[key] = String(status[key]);
    }
  }
  updateStateUI();
}

function currentCommand() {
  return { led: state.led, fan: state.fan, buz: state.buz };
}

function enqueue(command) {
  if (!connected) {
    log("err", "ESP8266 未连接，无法下发指令");
    setResult("error", "ESP8266 未连接");
    return;
  }

  queuedCommand = command;
  void flushQueue();
}

async function flushQueue() {
  if (busy) {
    return;
  }

  busy = true;
  try {
    while (queuedCommand) {
      const command = queuedCommand;
      queuedCommand = null;
      await sendNow(command);
    }
  } finally {
    busy = false;
  }
}

async function sendNow(command) {
  const payload = JSON.stringify(command);
  log("tx", payload);
  setControlsBusy(true);

  try {
    const data = await api("/api/command", {
      method: "POST",
      body: payload,
    });

    if (data.status) {
      applyStatus(data.status);
    }
    if (data.echo) {
      log("rx", data.echo);
    }

    if (data.ok) {
      const message = data.message || "下发成功";
      log("sys", message);
      setResult("success", message);
    } else {
      const fields = data.mismatch ? Object.keys(data.mismatch) : [];
      const detail = fields.length > 0 ? `（${fields.join("、")} 不一致）` : "";
      const message = `${data.message || "下发失败"}${detail}`;
      log("err", message);
      setResult("error", message);
    }
  } catch (error) {
    const message = `下发失败：${error.message}`;
    log("err", message);
    setResult("error", message);
  } finally {
    setControlsBusy(false);
  }
}

async function refreshTime() {
  if (!connected || timeBusy) {
    return;
  }

  timeBusy = true;
  try {
    const data = await api("/api/time");
    if (!connected) {
      return;
    }
    applyRtc(data.rtc, data.age);
  } catch (error) {
    if (connected) {
      setClockWaiting("时间读取失败");
      void refreshLink(true);
    }
  } finally {
    timeBusy = false;
  }
}

async function refreshAdc() {
  if (!connected || adcBusy) {
    return;
  }

  adcBusy = true;
  try {
    const data = await api("/api/adc");
    if (!connected) {
      return;
    }
    applyAdc(data);
  } catch (error) {
    if (connected) {
      setAdcWaiting("环境读取失败");
      void refreshLink(true);
    }
  } finally {
    adcBusy = false;
  }
}

function startClockPolling() {
  stopClockPolling();
  void refreshTime();
  void refreshAdc();
  clockTimer = setInterval(() => {
    void refreshTime();
    void refreshAdc();
  }, 1000);
}

function stopClockPolling() {
  if (clockTimer !== null) {
    clearInterval(clockTimer);
    clockTimer = null;
  }
  setClockWaiting();
  setAdcWaiting();
}

async function refreshStatus() {
  if (!connected) {
    log("err", "ESP8266 未连接，无法读取状态");
    return;
  }

  try {
    const data = await api("/api/status");
    if (data.status) {
      applyStatus(data.status);
    }
    if (data.echo) {
      log("rx", data.echo);
    }
    const message = data.message || "状态已刷新";
    log("sys", message);
    setResult("success", message);
  } catch (error) {
    const message = `读取状态失败：${error.message}`;
    log("err", message);
    setResult("error", message);
  }
}

async function refreshLink(silent = false) {
  try {
    const data = await api("/api/link");
    setConnected(data.connected, data.peer || "");

    if (!silent) {
      if (data.connected) {
        log("sys", `ESP8266 TCP 已连接：${data.peer || "未知对端"}`);
        await refreshStatus();
      } else {
        log("sys", "等待 ESP8266 连接 TCP 4999...");
      }
    }
  } catch (error) {
    setConnected(false);
    if (!silent) {
      const message = `获取 TCP 连接状态失败：${error.message}`;
      log("err", message);
      setResult("error", message);
    }
  }
}

els.refreshLinkBtn.addEventListener("click", () => {
  void refreshLink();
});

els.ledToggle.addEventListener("change", () => {
  state.led = els.ledToggle.checked ? "1" : "0";
  updateStateUI();
  enqueue(currentCommand());
});

els.buzToggle.addEventListener("change", () => {
  state.buz = els.buzToggle.checked ? "1" : "0";
  updateStateUI();
  enqueue(currentCommand());
});

els.fanButtons.forEach((button) => {
  button.addEventListener("click", () => {
    state.fan = button.dataset.value;
    updateStateUI();
    enqueue(currentCommand());
  });
});

els.sendBtn.addEventListener("click", () => {
  enqueue(currentCommand());
});

els.refreshStatusBtn.addEventListener("click", () => {
  void refreshStatus();
});

els.clearLogBtn.addEventListener("click", () => {
  els.log.innerHTML = "";
});

document.addEventListener("visibilitychange", () => {
  if (!document.hidden && connected && !busy) {
    void refreshStatus();
    void refreshTime();
    void refreshAdc();
    void refreshImu();
  }
});

(async () => {
  updateStateUI();
  setConnected(false);
  requestAnimationFrame(animateImu);
  log("sys", "控制台已就绪，等待 ESP8266 连接 TCP 4999...");
  await refreshLink(true);
})();

// 定期刷新 TCP 链路状态，ESP8266 重连后页面自动恢复。
setInterval(() => {
  void refreshLink(true);
}, 3000);