(() => {
  // 若直接通过 file:// 打开，默认尝试连接本机 8080 端口；通过网关打开则使用同源地址
  const API_BASE = window.location.protocol === "file:" ? "http://127.0.0.1:8080" : "";

  const el = {
    connBadge: document.getElementById("connBadge"),
    connText: document.getElementById("connText"),
    streamStatusTag: document.getElementById("streamStatusTag"),
    videoStream: document.getElementById("videoStream"),
    videoPlaceholder: document.getElementById("videoPlaceholder"),
    btnStartStream: document.getElementById("btnStartStream"),
    btnStopStream: document.getElementById("btnStopStream"),
    btnSnapshot: document.getElementById("btnSnapshot"),
    btnRecord: document.getElementById("btnRecord"),

    valTemp: document.getElementById("valTemp"),
    valHumi: document.getElementById("valHumi"),
    valLight: document.getElementById("valLight"),
    valIr: document.getElementById("valIr"),
    cardTemp: document.getElementById("cardTemp"),
    cardHumi: document.getElementById("cardHumi"),
    cardLight: document.getElementById("cardLight"),
    cardIr: document.getElementById("cardIr"),

    ledSwitch: document.getElementById("ledSwitch"),
    ledSlider: document.getElementById("ledSlider"),
    ledBriVal: document.getElementById("ledBriVal"),
    motorSwitch: document.getElementById("motorSwitch"),
    motorSlider: document.getElementById("motorSlider"),
    motorSpdVal: document.getElementById("motorSpdVal"),
    btnDirFwd: document.getElementById("btnDirFwd"),
    btnDirRev: document.getElementById("btnDirRev"),
    buzzerSwitch: document.getElementById("buzzerSwitch"),

    logConsole: document.getElementById("logConsole"),

    btnThresholdModal: document.getElementById("btnThresholdModal"),
    thresholdModal: document.getElementById("thresholdModal"),
    btnCloseModal: document.getElementById("btnCloseModal"),
    btnSaveConfig: document.getElementById("btnSaveConfig"),
    cfgTempMax: document.getElementById("cfgTempMax"),
    cfgHumiMax: document.getElementById("cfgHumiMax"),
    cfgLightMin: document.getElementById("cfgLightMin"),
    cfgIrAlarm: document.getElementById("cfgIrAlarm"),
    cfgAutoAlarm: document.getElementById("cfgAutoAlarm")
  };

  let motorDir = 1;
  let isInteracting = false;
  let localLogs = [];

  function nowTimeStr() {
    const d = new Date();
    const pad = (n) => String(n).padStart(2, "0");
    return `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
  }

  function appendLocalLog(msg, isErr = false) {
    localLogs.push({ text: `[${nowTimeStr()}] ${msg}`, isErr });
    if (localLogs.length > 60) localLogs.shift();
    renderLogs(localLogs.map((x) => x.text));
  }

  function renderLogs(lines) {
    el.logConsole.innerHTML = lines
      .map((line) => {
        const err = /失败|ERR|WARN|error|Failed/i.test(line);
        return `<div class="${err ? "log-line-err" : ""}">${line.replace(/</g, "&lt;")}</div>`;
      })
      .join("");
    el.logConsole.scrollTop = el.logConsole.scrollHeight;
  }

  function setOnlineState(online, data) {
    if (online) {
      el.connBadge.classList.remove("offline");
      const zig = data.zigbee_online ? "ZigBee" : "ZigBee断开";
      const mq = data.mqtt_online ? "MQTT" : "MQTT断开";
      el.connText.textContent = `网关在线 (${zig} | ${mq})`;
    } else {
      el.connBadge.classList.add("offline");
      el.connText.textContent = "网关未连接";
    }
  }

  function applySensorState(d) {
    el.valTemp.textContent = typeof d.temp === "number" ? d.temp.toFixed(1) : "--";
    el.valHumi.textContent = typeof d.humi === "number" ? d.humi.toFixed(1) : "--";
    el.valLight.textContent = d.light !== undefined ? d.light : "--";
    el.valIr.textContent = d.ir === 1 ? "有人" : d.ir === 0 ? "正常" : "--";

    if (d.thresholds) {
      el.cardTemp.classList.toggle("alert", d.temp > d.thresholds.temp_max);
      el.cardHumi.classList.toggle("alert", d.humi > d.thresholds.humi_max);
      el.cardLight.classList.toggle("alert", d.light < d.thresholds.light_min);
      el.cardIr.classList.toggle("alert", d.thresholds.ir_alarm && d.ir === 1);
    }

    if (!isInteracting) {
      el.ledSwitch.checked = Boolean(d.led_on);
      if (d.led_bri !== undefined) {
        el.ledSlider.value = d.led_bri;
        el.ledBriVal.textContent = `${d.led_bri}%`;
      }
      el.motorSwitch.checked = Boolean(d.motor_on);
      if (d.motor_spd !== undefined) {
        el.motorSlider.value = d.motor_spd;
        el.motorSpdVal.textContent = `${d.motor_spd}%`;
      }
      if (d.motor_dir !== undefined) {
        motorDir = d.motor_dir ? 1 : 0;
        el.btnDirFwd.classList.toggle("active", motorDir === 1);
        el.btnDirRev.classList.toggle("active", motorDir === 0);
      }
      el.buzzerSwitch.checked = Boolean(d.buzzer);
    }

    updateStreamUi(Boolean(d.video_streaming), Boolean(d.video_recording));
  }

  function updateStreamUi(streaming, recording) {
    if (streaming) {
      el.streamStatusTag.textContent = recording ? "推流+录制中" : "推流中";
      el.streamStatusTag.classList.add("live");
      el.videoPlaceholder.style.display = "none";
      if (!el.videoStream.src || el.videoStream.style.display === "none") {
        el.videoStream.src = `${API_BASE}/api/video/stream?t=${Date.now()}`;
        el.videoStream.style.display = "block";
      }
    } else {
      el.streamStatusTag.textContent = "待机中";
      el.streamStatusTag.classList.remove("live");
      el.videoStream.style.display = "none";
      el.videoStream.removeAttribute("src");
      el.videoPlaceholder.style.display = "flex";
    }

    el.btnRecord.textContent = recording ? "■ 停止录制" : "● 视频录制";
  }

  async function fetchSensors() {
    try {
      const res = await fetch(`${API_BASE}/api/sensors`);
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      const data = await res.json();
      setOnlineState(true, data);
      applySensorState(data);
    } catch (err) {
      setOnlineState(false, {});
      appendLocalLog(`传感器数据获取失败: ${err.message}`, true);
    }
  }

  async function fetchLogs() {
    try {
      const res = await fetch(`${API_BASE}/api/logs`);
      if (!res.ok) return;
      const data = await res.json();
      if (Array.isArray(data.logs) && data.logs.length > 0) {
        renderLogs(data.logs);
      }
    } catch (_) {
      // ignore when gateway offline
    }
  }

  async function sendControl() {
    const payload = {
      led_on: el.ledSwitch.checked ? 1 : 0,
      led_bri: Number(el.ledSlider.value),
      motor_on: el.motorSwitch.checked ? 1 : 0,
      motor_spd: Number(el.motorSlider.value),
      motor_dir: motorDir,
      buzzer: el.buzzerSwitch.checked ? 1 : 0
    };
    try {
      const res = await fetch(`${API_BASE}/api/control`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload)
      });
      if (res.ok) {
        const data = await res.json();
        applySensorState(data);
        fetchLogs();
      }
    } catch (err) {
      appendLocalLog(`控制指令下发失败: ${err.message}`, true);
    }
  }

  // 绑定外设控制事件
  [el.ledSwitch, el.motorSwitch, el.buzzerSwitch].forEach((node) => {
    node.addEventListener("change", sendControl);
  });

  [el.ledSlider, el.motorSlider].forEach((slider) => {
    slider.addEventListener("mousedown", () => (isInteracting = true));
    slider.addEventListener("touchstart", () => (isInteracting = true));
    slider.addEventListener("input", () => {
      el.ledBriVal.textContent = `${el.ledSlider.value}%`;
      el.motorSpdVal.textContent = `${el.motorSlider.value}%`;
    });
    slider.addEventListener("change", () => {
      isInteracting = false;
      sendControl();
    });
  });

  el.btnDirFwd.addEventListener("click", () => {
    motorDir = 1;
    el.btnDirFwd.classList.add("active");
    el.btnDirRev.classList.remove("active");
    sendControl();
  });

  el.btnDirRev.addEventListener("click", () => {
    motorDir = 0;
    el.btnDirRev.classList.add("active");
    el.btnDirFwd.classList.remove("active");
    sendControl();
  });

  // 视频推流按钮
  el.btnStartStream.addEventListener("click", async () => {
    try {
      const res = await fetch(`${API_BASE}/api/video/start`, { method: "POST" });
      const d = await res.json();
      updateStreamUi(Boolean(d.streaming), false);
      fetchLogs();
    } catch (err) {
      appendLocalLog(`启动推流失败: ${err.message}`, true);
    }
  });

  el.btnStopStream.addEventListener("click", async () => {
    try {
      await fetch(`${API_BASE}/api/video/stop`, { method: "POST" });
      updateStreamUi(false, false);
      fetchLogs();
    } catch (err) {
      appendLocalLog(`停止推流失败: ${err.message}`, true);
    }
  });

  el.btnSnapshot.addEventListener("click", async () => {
    try {
      const res = await fetch(`${API_BASE}/api/video/snapshot`, { method: "POST" });
      const d = await res.json();
      appendLocalLog(d.ok ? `抓拍成功: ${d.file}` : "抓拍失败: 请先启动推流");
      fetchLogs();
    } catch (err) {
      appendLocalLog(`抓拍失败: ${err.message}`, true);
    }
  });

  el.btnRecord.addEventListener("click", async () => {
    try {
      const res = await fetch(`${API_BASE}/api/video/record`, { method: "POST" });
      const d = await res.json();
      updateStreamUi(el.streamStatusTag.classList.contains("live"), Boolean(d.recording));
      fetchLogs();
    } catch (err) {
      appendLocalLog(`视频录制切换失败: ${err.message}`, true);
    }
  });

  // YAML 阈值配置弹窗
  el.btnThresholdModal.addEventListener("click", async () => {
    try {
      const res = await fetch(`${API_BASE}/api/config`);
      if (res.ok) {
        const data = await res.json();
        if (data.thresholds) {
          el.cfgTempMax.value = data.thresholds.temp_max;
          el.cfgHumiMax.value = data.thresholds.humi_max;
          el.cfgLightMin.value = data.thresholds.light_min;
          el.cfgIrAlarm.checked = Boolean(data.thresholds.ir_alarm);
          el.cfgAutoAlarm.checked = Boolean(data.thresholds.auto_alarm);
        }
      }
    } catch (_) {}
    el.thresholdModal.classList.remove("hidden");
  });

  el.btnCloseModal.addEventListener("click", () => el.thresholdModal.classList.add("hidden"));

  el.btnSaveConfig.addEventListener("click", async () => {
    const body = {
      temp_max: Number(el.cfgTempMax.value),
      humi_max: Number(el.cfgHumiMax.value),
      light_min: Number(el.cfgLightMin.value),
      ir_alarm: el.cfgIrAlarm.checked,
      auto_alarm: el.cfgAutoAlarm.checked
    };
    try {
      await fetch(`${API_BASE}/api/config`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(body)
      });
      el.thresholdModal.classList.add("hidden");
      fetchLogs();
    } catch (err) {
      appendLocalLog(`配置保存失败: ${err.message}`, true);
    }
  });

  // 定时轮询传感器数据与运行日志
  fetchSensors();
  fetchLogs();
  setInterval(fetchSensors, 1500);
  setInterval(fetchLogs, 3000);
})();
