const els = {
  connBadge: document.getElementById("connBadge"),
  connDetail: document.getElementById("connDetail"),
  portSelect: document.getElementById("portSelect"),
  refreshPorts: document.getElementById("refreshPorts"),
  connectBtn: document.getElementById("connectBtn"),
  disconnectBtn: document.getElementById("disconnectBtn"),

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
};

const state = { led: "0", fan: "0", buz: "0" };
let connected = false;
let busy = false;
let queuedCommand = null;
let clockTimer = null;
let timeBusy = false;
let adcBusy = false;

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

function setConnected(value, port = "", baudrate = 19200) {
  connected = Boolean(value);

  els.portSelect.disabled = connected;
  els.refreshPorts.disabled = connected;
  els.connectBtn.disabled = connected;
  els.disconnectBtn.disabled = !connected;
  setControlsBusy(false);

  if (connected) {
    els.connBadge.textContent = "已连接";
    els.connBadge.className = "badge online";
    els.connDetail.textContent = `${port} · ${baudrate} bps · 8N1`;
    setResult("muted", "串口已连接，可下发指令");
    startClockPolling();
  } else {
    els.connBadge.textContent = "未连接";
    els.connBadge.className = "badge offline";
    els.connDetail.textContent = "尚未连接串口";
    setResult("muted", "等待连接设备");
    stopClockPolling();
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
    log("err", "串口未连接，无法下发指令");
    setResult("error", "串口未连接");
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
    log("err", "串口未连接，无法读取状态");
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

async function loadPorts(silent = false) {
  try {
    const data = await api("/api/ports");
    const previous = els.portSelect.value;
    els.portSelect.innerHTML = "";

    if (!data.ports || data.ports.length === 0) {
      const option = document.createElement("option");
      option.value = "";
      option.textContent = "未发现串口，请检查 USB 连接";
      els.portSelect.appendChild(option);
    } else {
      data.ports.forEach((item) => {
        const option = document.createElement("option");
        option.value = item.device;
        option.textContent = item.description
          ? `${item.device} — ${item.description}`
          : item.device;
        els.portSelect.appendChild(option);
      });

      const knownDevices = data.ports.map((item) => item.device);
      if (previous && knownDevices.includes(previous)) {
        els.portSelect.value = previous;
      } else if (data.port && knownDevices.includes(data.port)) {
        els.portSelect.value = data.port;
      }
    }

    setConnected(data.connected, data.port, data.baudrate);

    if (!silent) {
      if (data.ports && data.ports.length > 0) {
        log("sys", `发现 ${data.ports.length} 个串口`);
      } else {
        log("sys", "未发现可用串口");
      }
    }
  } catch (error) {
    if (!silent) {
      const message = `获取串口列表失败：${error.message}`;
      log("err", message);
      setResult("error", message);
    }
  }
}

els.refreshPorts.addEventListener("click", () => {
  void loadPorts();
});

els.connectBtn.addEventListener("click", async () => {
  const port = els.portSelect.value;
  if (!port) {
    log("err", "请选择一个串口");
    setResult("error", "请选择一个串口");
    return;
  }

  els.connectBtn.disabled = true;
  try {
    const data = await api("/api/connect", {
      method: "POST",
      body: JSON.stringify({ port, baudrate: 19200 }),
    });
    setConnected(true, data.port, data.baudrate);
    log("sys", `串口已连接：${data.port} @ ${data.baudrate} 8N1`);
    await refreshStatus();
  } catch (error) {
    setConnected(false);
    const message = `连接串口失败：${error.message}`;
    log("err", message);
    setResult("error", message);
  } finally {
    if (!connected) {
      els.connectBtn.disabled = false;
    }
  }
});

els.disconnectBtn.addEventListener("click", async () => {
  try {
    await api("/api/disconnect", { method: "POST", body: "{}" });
    setConnected(false);
    log("sys", "串口已断开");
    setResult("muted", "串口已断开");
  } catch (error) {
    const message = `断开串口失败：${error.message}`;
    log("err", message);
    setResult("error", message);
  }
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
  }
});

(async () => {
  updateStateUI();
  setConnected(false);
  log("sys", "控制台已就绪，正在扫描串口...");
  await loadPorts();
  if (connected) {
    await refreshStatus();
  }
})();

// 未连接时定期扫描，方便插拔 USB 转串口后自动发现新设备。
setInterval(() => {
  if (!connected) {
    void loadPorts(true);
  }
}, 5000);