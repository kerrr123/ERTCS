/* ERTCS V3 — field-ledger frontend.
   All live data arrives through SSE (EventSource); the page never polls. */
(function () {
  'use strict';

  const $ = function (id) { return document.getElementById(id); };

  const els = {
    linkBadge: $('linkBadge'),
    brokerText: $('brokerText'),
    topicText: $('topicText'),
    sseText: $('sseText'),
    tickerText: $('tickerText'),
    linkAge: $('linkAge'),
    rtcClock: $('rtcClock'),
    rtcSub: $('rtcSub'),
    adcVolt: $('adcVolt'),
    adcTemp: $('adcTemp'),
    adcHumi: $('adcHumi'),
    adcLux: $('adcLux'),
    adcSub: $('adcSub'),
    soilPct: $('soilPct'),
    soilRaw: $('soilRaw'),
    soilDo: $('soilDo'),
    soilBar: $('soilBar'),
    soilSub: $('soilSub'),
    imuRoll: $('imuRoll'),
    imuPitch: $('imuPitch'),
    imuYaw: $('imuYaw'),
    imuQw: $('imuQw'),
    imuQx: $('imuQx'),
    imuQy: $('imuQy'),
    imuQz: $('imuQz'),
    imuSub: $('imuSub'),
    cmdResult: $('cmdResult'),
    eventLog: $('eventLog'),
    navUrl: $('navUrl')
  };

  const CONTROL_GROUPS = {
    led: 'ledControl',
    fan: 'fanControl',
    buz: 'buzControl'
  };
  const ECHO_IDS = {
    led: 'ledEcho',
    fan: 'fanEcho',
    buz: 'buzEcho'
  };

  const controlState = { led: '0', fan: '0', buz: '0' };
  let busy = false;
  let deviceOnline = false;
  let sseSource = null;
  let lastLogKey = '';

  function setText(el, value) {
    if (el) el.textContent = value;
  }

  function pad(value, width) {
    return String(value).padStart(width || 2, '0');
  }

  function fmtAge(age) {
    if (age === null || age === undefined) return '--';
    if (age < 1) return Number(age).toFixed(2) + ' s';
    return Number(age).toFixed(1) + ' s';
  }

  function nowTime() {
    const d = new Date();
    return pad(d.getHours()) + ':' + pad(d.getMinutes()) + ':' + pad(d.getSeconds());
  }

  function addLog(kind, text) {
    if (!els.eventLog) return;
    const li = document.createElement('li');
    const time = document.createElement('span');
    time.className = 't';
    time.textContent = nowTime();
    const k = document.createElement('span');
    k.className = 'k';
    k.textContent = kind;
    const v = document.createElement('span');
    v.className = 'v';
    v.textContent = text;
    li.appendChild(time);
    li.appendChild(k);
    li.appendChild(v);
    els.eventLog.insertBefore(li, els.eventLog.firstChild);
    while (els.eventLog.children.length > 80) {
      els.eventLog.removeChild(els.eventLog.lastChild);
    }
  }

  function setCmdResult(text, cls) {
    if (!els.cmdResult) return;
    els.cmdResult.textContent = text;
    els.cmdResult.className = 'sub' + (cls ? ' ' + cls : '');
  }

  function updateControlUi(ctl) {
    if (!ctl) return;
    ['led', 'fan', 'buz'].forEach(function (key) {
      if (ctl[key] === undefined || ctl[key] === null) return;
      controlState[key] = String(ctl[key]);
      const group = $(CONTROL_GROUPS[key]);
      if (group) {
        Array.prototype.forEach.call(group.querySelectorAll('button'), function (btn) {
          btn.classList.toggle('active', btn.dataset.value === controlState[key]);
        });
      }
      setText($(ECHO_IDS[key]), controlState[key]);
    });
  }

  function updateControlButtons() {
    const enabled = deviceOnline && !busy;
    ['led', 'fan', 'buz'].forEach(function (key) {
      const group = $(CONTROL_GROUPS[key]);
      if (!group) return;
      Array.prototype.forEach.call(group.querySelectorAll('button'), function (btn) {
        btn.disabled = !enabled;
      });
    });
  }

  function updateTicker(s) {
    const adc = (s.adc && s.adc.value) || {};
    const soil = (s.soil && s.soil.value) || {};
    const ctl = (s.control && s.control.value) || {};
    const parts = [];
    if (adc.mv !== undefined && adc.mv !== null) {
      parts.push('V ' + (adc.mv / 1000).toFixed(2));
      parts.push('T ' + (adc.temp === null || adc.temp === undefined ? '--' : adc.temp) + '℃');
      parts.push('RH ' + (adc.humi === null || adc.humi === undefined ? '--' : adc.humi) + '%');
      parts.push('LUX ' + (adc.lux === null || adc.lux === undefined ? '--' : adc.lux));
    }
    if (soil.pct !== undefined && soil.pct !== null) {
      parts.push('SOIL ' + soil.pct + '%');
    }
    if (ctl.led !== undefined) {
      parts.push('LED ' + (ctl.led === undefined ? '--' : ctl.led));
      parts.push('FAN ' + (ctl.fan === undefined ? '--' : ctl.fan));
      parts.push('BUZ ' + (ctl.buz === undefined ? '--' : ctl.buz));
    }
    setText(els.tickerText, parts.length ? parts.join(' · ') : '等待首帧遥测…');
  }

  function logChanges(s) {
    const rtc = (s.rtc && s.rtc.value) || {};
    const adc = (s.adc && s.adc.value) || {};
    const soil = (s.soil && s.soil.value) || {};
    const ctl = (s.control && s.control.value) || {};
    const link = s.link || {};

    const key = JSON.stringify([
      link.online,
      rtc.second, adc.mv, adc.temp, adc.humi, adc.lux,
      soil.pct, soil.do, soil.ok,
      ctl.led, ctl.fan, ctl.buz
    ]);
    if (key === lastLogKey) return;
    lastLogKey = key;

    const summary = [];
    if (rtc.year) {
      summary.push('RTC ' + pad(rtc.year, 4) + '-' + pad(rtc.month) + '-' + pad(rtc.day) + ' ' +
        pad(rtc.hour) + ':' + pad(rtc.minute) + ':' + pad(rtc.second));
    }
    if (adc.mv !== undefined && adc.mv !== null) {
      summary.push('ADC ' + adc.mv + 'mV T' + adc.temp + ' H' + adc.humi + ' L' + adc.lux);
    }
    if (soil.pct !== undefined && soil.pct !== null) {
      summary.push('SOIL ' + soil.pct + '% raw' + soil.raw + ' DO' + soil.do);
    }
    if (ctl.led !== undefined) {
      summary.push('OUT led=' + ctl.led + ' fan=' + ctl.fan + ' buz=' + ctl.buz);
    }
    if (summary.length) addLog('STATE', summary.join(' · '));
  }

  function render(s) {
    if (!s) return;
    const link = s.link || {};

    deviceOnline = !!link.online;
    if (els.linkBadge) {
      els.linkBadge.textContent = link.online
        ? '设备在线'
        : (link.mqtt_connected ? 'MQTT 已连 · 等待设备' : 'MQTT 断开');
      els.linkBadge.className = 'stamp ' + (link.online ? 'ok' : (link.mqtt_connected ? 'warn' : 'bad'));
    }
    setText(els.brokerText, link.broker || '--');
    setText(els.topicText, (link.topics && link.topics.telemetry) || link.prefix || '--');
    setText(els.linkAge, link.last_seen_age === null || link.last_seen_age === undefined
      ? '--'
      : 'last ' + fmtAge(link.last_seen_age));

    const rtcPack = s.rtc || {};
    const rtc = rtcPack.value;
    if (rtc) {
      setText(els.rtcClock,
        pad(rtc.year, 4) + '-' + pad(rtc.month) + '-' + pad(rtc.day) + ' ' +
        pad(rtc.hour) + ':' + pad(rtc.minute) + ':' + pad(rtc.second));
      setText(els.rtcSub, '数据延迟 ' + fmtAge(rtcPack.age) + ' · 每秒上报');
    }

    const adcPack = s.adc || {};
    const adc = adcPack.value;
    if (adc) {
      setText(els.adcVolt, (adc.mv / 1000).toFixed(2));
      setText(els.adcTemp, adc.temp === null || adc.temp === undefined ? '--' : adc.temp);
      setText(els.adcHumi, adc.humi === null || adc.humi === undefined ? '--' : adc.humi);
      setText(els.adcLux, adc.lux === null || adc.lux === undefined ? '--' : adc.lux);
      setText(els.adcSub,
        'mV ' + adc.mv + ' · DHT11 ' + (adc.dht === 1 ? 'OK' : '异常') +
        ' · GY-30 ' + (adc.gy30 === 1 ? 'OK' : '异常') +
        ' · 延迟 ' + fmtAge(adcPack.age));
    }

    const soilPack = s.soil || {};
    const soil = soilPack.value;
    if (soil) {
      const pct = (soil.pct === null || soil.pct === undefined) ? null : Number(soil.pct);
      setText(els.soilPct, pct === null ? '--' : pct);
      setText(els.soilRaw, soil.raw === null || soil.raw === undefined ? '--' : soil.raw);
      let doText = '--';
      if (soil.do === 1) doText = '1 · 高电平';
      else if (soil.do === 0) doText = '0 · 低电平';
      setText(els.soilDo, doText);
      if (els.soilBar) els.soilBar.style.width = (pct === null ? 0 : Math.max(0, Math.min(100, pct))) + '%';
      setText(els.soilSub,
        'ok=' + (soil.ok === undefined ? '--' : soil.ok) +
        ' · 延迟 ' + fmtAge(soilPack.age) +
        ' · 双引脚电阻式探针 (PA6 / PB1)');
    }

    const imuPack = s.imu || {};
    const imu = imuPack.value;
    if (imu) {
      if (imu.ok === 0) {
        setText(els.imuRoll, '--');
        setText(els.imuPitch, '--');
        setText(els.imuYaw, '--');
        setText(els.imuSub, 'IMU 读取失败 · 保留上次姿态 · 延迟 ' + fmtAge(imuPack.age));
      } else {
        setText(els.imuRoll, imu.roll === null || imu.roll === undefined ? '--' : Number(imu.roll).toFixed(2));
        setText(els.imuPitch, imu.pitch === null || imu.pitch === undefined ? '--' : Number(imu.pitch).toFixed(2));
        setText(els.imuYaw, imu.yaw === null || imu.yaw === undefined ? '--' : Number(imu.yaw).toFixed(2));
        setText(els.imuSub, '5 Hz · 软件 I2C PA4/PA5 · 延迟 ' + fmtAge(imuPack.age));
      }
      ['Qw', 'Qx', 'Qy', 'Qz'].forEach(function (suffix) {
        const key = 'q' + suffix.toLowerCase();
        const value = imu[key];
        setText($('imu' + suffix), value === null || value === undefined ? '--' : Number(value).toFixed(4));
      });
    }

    const ctlPack = s.control || {};
    if (ctlPack.value) updateControlUi(ctlPack.value);

    updateControlButtons();
    updateTicker(s);
    logChanges(s);
  }

  async function sendCommand(key, value) {
    if (busy) return;
    busy = true;
    updateControlButtons();
    const command = {};
    command[key] = value;
    setCmdResult('下发 ' + JSON.stringify(command) + ' …', '');
    try {
      const response = await fetch('/api/command', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(command)
      });
      const data = await response.json();
      if (data.ok) {
        setCmdResult((data.message || '成功') + ' · 回显 ' + JSON.stringify(data.status), 'ok');
        updateControlUi(data.status);
        addLog('CMD', JSON.stringify(command) + ' -> ' + JSON.stringify(data.status));
      } else {
        setCmdResult(data.message || data.error || ('失败 (HTTP ' + response.status + ')'), '');
        addLog('ERR', JSON.stringify(data));
      }
    } catch (err) {
      setCmdResult('请求失败：' + err.message, '');
      addLog('ERR', String(err));
    } finally {
      busy = false;
      updateControlButtons();
    }
  }

  ['led', 'fan', 'buz'].forEach(function (key) {
    const group = $(CONTROL_GROUPS[key]);
    if (!group) return;
    group.addEventListener('click', function (ev) {
      const btn = ev.target.closest('button[data-value]');
      if (!btn || btn.disabled) return;
      sendCommand(key, btn.dataset.value);
    });
  });

  function connectSse() {
    if (sseSource) sseSource.close();
    sseSource = new EventSource('/api/stream');
    sseSource.onopen = function () {
      setText(els.sseText, '已连接（SSE 推送）');
    };
    sseSource.onerror = function () {
      setText(els.sseText, '重连中…');
    };
    sseSource.addEventListener('state', function (event) {
      try {
        const payload = JSON.parse(event.data);
        if (payload && payload.ok) render(payload);
      } catch (err) {
        /* ignore malformed SSE frame */
      }
    });
  }

  function init() {
    setText(els.navUrl, location.host);
    fetch('/api/state')
      .then(function (response) { return response.json(); })
      .then(function (state) { if (state && state.ok) render(state); })
      .catch(function () { /* SSE will deliver the first snapshot */ });
    connectSse();
  }

  init();
})();
