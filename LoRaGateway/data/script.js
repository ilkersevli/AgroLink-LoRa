/* ============================================================
   LoRa E22 Saha Kontrol Paneli — script.js  (v1.0)

   v1.0 KAPSAMI: röle aç/kapa + telemetri (toprak nemi, sıcaklık,
   nem, encoder %, su basıncı) + canlı kayıt. LoRa modül
   ayarlarını uzaktan değiştirme özelliği v2.0'a ertelendi.

   Basit protokol: { id, cmd, ...alanlar } düz JSON.
   ============================================================ */

const CONFIG = {
  // Sayfa zaten ESP'nin kendisinden servis edildigi icin, ESP hangi
  // modda olursa olsun (AP: 192.168.4.1 ya da STA: ev WiFi IP'si)
  // dogru adresi otomatik kullanir.
  ESP_HOST: window.location.origin,
  REQUEST_TIMEOUT_MS: 4000
};

const state = {
  relay: { id: "RELAY1", on: false },
  soil:     { value: null, min: null, max: null },
  temp:     { value: null, min: null, max: null },
  hum:      { value: null, min: null, max: null },
  encoder:  { value: null },
  pressure: { value: null },
  rssi: null,
  connected: false,
  testMode: false
};

const $ = (id) => document.getElementById(id);

/* ------------------------------------------------------------
   CANLI LOG
   ------------------------------------------------------------ */
const logTerminal = $("logTerminal");

function timeNow(){
  return new Date().toLocaleTimeString("tr-TR", { hour12:false });
}

/** tag: "TX" | "RX" | "INFO" | "ERR" | "TEST" | "DEV" (cihazdan gelen Serial logu) */
function addLog(tag, message){
  const line = document.createElement("div");
  line.className = "log-line";
  line.innerHTML =
    `<span class="log-time">${timeNow()}</span>` +
    `<span class="log-tag ${tag.toLowerCase()}">${tag}</span>` +
    `<span class="log-msg"></span>`;
  line.querySelector(".log-msg").textContent = message;
  logTerminal.appendChild(line);

  if ($("autoScrollChk").checked){
    logTerminal.scrollTop = logTerminal.scrollHeight;
  }
}

$("clearLogBtn").addEventListener("click", () => {
  logTerminal.innerHTML = "";
  addLog("INFO", "Kayıt temizlendi");
});

/** Cihazın Serial Monitor çıktısından gelen satırları log'a ekler (varsa) */
function showDeviceLog(deviceLogLines){
  if (!Array.isArray(deviceLogLines)) return;
  deviceLogLines.forEach(line => addLog("DEV", line));
}

/* ------------------------------------------------------------
   TEST MODU
   ------------------------------------------------------------ */
const testModeToggle = $("testModeToggle");
const testModeBanner = $("testModeBanner");

testModeToggle.addEventListener("change", () => {
  state.testMode = testModeToggle.checked;
  testModeBanner.classList.toggle("visible", state.testMode);

  if (state.testMode){
    addLog("TEST", "Test modu açıldı — bundan sonraki tüm veriler simülasyondur");
  } else {
    addLog("INFO", "Test modu kapatıldı — panel artık gerçek cihazdan veri isteyecek");
    setConnectionState(false, null);
  }
});

/* ------------------------------------------------------------
   FETCH + ZAMAN AŞIMI
   ------------------------------------------------------------ */
async function fetchWithTimeout(url, options = {}){
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), CONFIG.REQUEST_TIMEOUT_MS);
  try{
    return await fetch(url, { ...options, signal: controller.signal });
  } finally {
    clearTimeout(timer);
  }
}

function describeFetchError(err){
  if (err.name === "AbortError") return `zaman aşımı (${CONFIG.REQUEST_TIMEOUT_MS}ms)`;
  return err.message || "bilinmeyen ağ hatası";
}

/* ------------------------------------------------------------
   KOMUT GÖNDERME
   ------------------------------------------------------------ */
async function sendCommand(payload, expectTelemetry = false){
  addLog(state.testMode ? "TEST" : "TX", JSON.stringify(payload));

  if (state.testMode){
    await new Promise(r => setTimeout(r, 250));

    if (expectTelemetry){
      const d = simulateTelemetryOnce();
      addLog("TEST", `ACK ${payload.id} → uygulandı (simüle) | `
        + `role=${d.relay} soil=${d.soil.toFixed(0)}% temp=${d.temp.toFixed(1)}°C `
        + `hum=${d.hum.toFixed(0)}% enc=${d.encoder.toFixed(0)}% pres=${d.pressure.toFixed(1)}bar rssi=${d.rssi}dBm`);
      applyTelemetryData(d, true);
      return { ok: true, simulated: true, ...d };
    }

    addLog("TEST", `OK ${payload.id} → uygulandı (simüle)`);
    return { ok: true, simulated: true };
  }

  try{
    const res = await fetchWithTimeout(CONFIG.ESP_HOST + "/api/command", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload)
    });

    if (!res.ok){
      addLog("ERR", `Cihaz HTTP ${res.status} döndürdü`);
      return { ok:false, reason: `http_${res.status}` };
    }

    let data;
    try{ data = await res.json(); }
    catch{ addLog("ERR", "Cihaz cevabı geçerli JSON değil"); return { ok:false, reason:"invalid_json" }; }

    addLog("RX", JSON.stringify(data));
    showDeviceLog(data.log);

    if (typeof data.ok !== "boolean"){
      addLog("ERR", "Cihaz cevabında 'ok' alanı yok — ACK doğrulanamadı");
      return { ok:false, reason: "missing_ok_field" };
    }

    if (expectTelemetry && data.ok){
      if (isValidTelemetry(data)) applyTelemetryData(data);
      else addLog("ERR", "ACK geldi ama telemetri verisi eksik/geçersiz — sensörler güncellenmedi");
    }

    return data;
  }catch(err){
    const reason = describeFetchError(err);
    addLog("ERR", `Cihaza ulaşılamadı (${reason})`);
    setConnectionState(false, null);
    return { ok:false, reason };
  }
}

/* ------------------------------------------------------------
   RÖLE KONTROLÜ (ACK doğrulanmazsa önceki duruma döner)
   ------------------------------------------------------------ */
const relayToggle     = $("relayToggle");
const relayStateLabel = $("relayStateLabel");
const relayLastChange = $("relayLastChange");
const relayCard       = $("relayCard");

function renderRelay(){
  relayToggle.dataset.state = state.relay.on ? "on" : "off";
  relayToggle.setAttribute("aria-pressed", state.relay.on ? "true" : "false");
  relayCard.dataset.relayState = state.relay.on ? "on" : "off";
  relayStateLabel.textContent = state.relay.on ? "AÇIK" : "KAPALI";
}

async function setRelay(on){
  const prevOn = state.relay.on;

  state.relay.on = on;
  renderRelay();
  relayCard.classList.add("pending");
  relayToggle.disabled = true;
  relayLastChange.textContent = `Komut gönderildi, ACK bekleniyor... (${timeNow()})`;

  const result = await sendCommand({ id: state.relay.id, cmd: "SET", val: on ? 1 : 0 }, true);

  relayCard.classList.remove("pending");
  relayToggle.disabled = false;

  if (result && result.ok === true){
    relayLastChange.textContent = `ACK alındı, durum onaylandı · ${timeNow()}`;
    return true;
  }

  state.relay.on = prevOn;
  renderRelay();
  const reason = (result && result.reason) || "bilinmeyen hata";
  relayLastChange.textContent = `ACK alınamadı (${reason}) — önceki duruma dönüldü · ${timeNow()}`;
  addLog("ERR", `Röle komutu doğrulanamadığı için önceki duruma (${prevOn ? "AÇIK" : "KAPALI"}) geri dönüldü`);
  return false;
}

relayToggle.addEventListener("click", () => {
  if (relayToggle.disabled) return;
  setRelay(!state.relay.on);
});

$("relayPulseBtn").addEventListener("click", async () => {
  if (relayToggle.disabled) return;
  addLog("INFO", "3 saniyelik darbe komutu başlatıldı");
  const started = await setRelay(true);
  if (!started){
    addLog("INFO", "Darbe iptal edildi — açma komutu onaylanmadı");
    return;
  }
  setTimeout(() => setRelay(false), 3000);
});

/* ------------------------------------------------------------
   SENSÖR + ENCODER + BASINÇ GÖSTERİMİ
   ------------------------------------------------------------ */
function renderSensor(key, elValue, elBar, elMin, elMax, digits, pctFn){
  const s = state[key];
  if (s.value === null) return;
  $(elValue).textContent = s.value.toFixed(digits);
  if (elMin) $(elMin).textContent = s.min.toFixed(digits);
  if (elMax) $(elMax).textContent = s.max.toFixed(digits);
  if (elBar) $(elBar).style.width = Math.max(0, Math.min(100, pctFn(s.value))) + "%";
}

function updateSensorState(key, newValue){
  const s = state[key];
  s.value = newValue;
  if ("min" in s){
    s.min = (s.min === null) ? newValue : Math.min(s.min, newValue);
    s.max = (s.max === null) ? newValue : Math.max(s.max, newValue);
  }
}

function renderAll(){
  renderSensor("soil", "soilValue", "soilBar", "soilMin", "soilMax", 0, v => v);
  renderSensor("temp", "tempValue", "tempBar", "tempMin", "tempMax", 1, v => ((v + 10) / 60) * 100);
  renderSensor("hum",  "humValue",  "humBar",  "humMin",  "humMax",  0, v => v);
  renderSensor("encoder",  "encoderValue",  "encoderBar",  null, null, 0, v => v);
  renderSensor("pressure", "pressureValue", "pressureBar", null, null, 1, v => (v / 10) * 100); // 0-10 bar varsayımı
}

/** Cihazdan gelen paketin gerçekten kullanılabilir olduğunu doğrular */
function isValidTelemetry(d){
  return d
    && typeof d.soil === "number" && Number.isFinite(d.soil)
    && typeof d.temp === "number" && Number.isFinite(d.temp)
    && typeof d.hum  === "number" && Number.isFinite(d.hum)
    && typeof d.rssi === "number" && Number.isFinite(d.rssi);
}

/* ------------------------------------------------------------
   BAĞLANTI DURUMU
   ------------------------------------------------------------ */
const linkStatusChip = $("linkStatusChip");
const linkStatusText = $("linkStatusText");

function setConnectionState(connected, rssi){
  state.connected = connected;
  state.rssi = rssi;
  linkStatusChip.classList.toggle("online", connected);
  linkStatusChip.classList.toggle("offline", !connected);
  linkStatusText.textContent = connected ? (state.testMode ? "BAĞLI (TEST)" : "BAĞLI") : "BAĞLANTI YOK";
  $("rssiValue").textContent = (rssi !== null && rssi !== undefined) ? `${rssi} dBm` : "— dBm";
  $("lastSeen").textContent = connected ? timeNow() : "—";
}

/* ------------------------------------------------------------
   VERİ İSTEĞİ — sadece istek üzerine, polling yok
   ------------------------------------------------------------ */
const requestDataBtn  = $("requestDataBtn");
const lastRequestText = $("lastRequestText");

function applyTelemetryData(d, fromTest = false){
  updateSensorState("soil", d.soil);
  updateSensorState("temp", d.temp);
  updateSensorState("hum",  d.hum);
  if (typeof d.encoder === "number")  updateSensorState("encoder", d.encoder);
  if (typeof d.pressure === "number") updateSensorState("pressure", d.pressure);

  // Röle durumunu da cihazdan gelen veriyle senkronize et
  if (typeof d.relay === "number"){
    state.relay.on = d.relay === 1;
    renderRelay();
  }

  renderAll();
  setConnectionState(true, d.rssi);
  lastRequestText.textContent = `Son veri: ${timeNow()}${fromTest ? " (test)" : ""}`;
}

function simulateTelemetryOnce(){
  const rnd = (min, max) => min + Math.random() * (max - min);
  return {
    relay: state.relay.on ? 1 : 0,
    soil: rnd(30, 65),
    temp: rnd(18, 29),
    hum:  rnd(40, 70),
    encoder: rnd(0, 100),
    pressure: rnd(0, 8),
    rssi: Math.round(rnd(-95, -45))
  };
}

async function requestTelemetry(){
  requestDataBtn.disabled = true;
  requestDataBtn.textContent = "İsteniyor...";

  const reqPayload = { id:"SYS", cmd:"GET_DATA" };
  addLog(state.testMode ? "TEST" : "TX", JSON.stringify(reqPayload));

  if (state.testMode){
    await new Promise(r => setTimeout(r, 300));
    const d = simulateTelemetryOnce();
    addLog("TEST", `Telemetri (simüle): role=${d.relay} soil=${d.soil.toFixed(0)}% temp=${d.temp.toFixed(1)}°C `
      + `hum=${d.hum.toFixed(0)}% enc=${d.encoder.toFixed(0)}% pres=${d.pressure.toFixed(1)}bar rssi=${d.rssi}dBm`);
    applyTelemetryData(d, true);
  } else {
    try{
      const res = await fetchWithTimeout(CONFIG.ESP_HOST + "/api/telemetry");

      if (!res.ok){
        addLog("ERR", `Cihaz HTTP ${res.status} döndürdü`);
        setConnectionState(false, null);
      } else {
        let d;
        try{ d = await res.json(); } catch{ d = null; }

        showDeviceLog(d && d.log);

        if (isValidTelemetry(d)){
          addLog("RX", JSON.stringify(d));
          applyTelemetryData(d);
        } else {
          addLog("ERR", "Cihaz cevabı geçersiz/eksik — sensör değerleri güncellenmedi");
          setConnectionState(false, null);
        }
      }
    }catch(err){
      const reason = describeFetchError(err);
      addLog("ERR", `Telemetri okunamadı (${reason})`);
      setConnectionState(false, null);
    }
  }

  requestDataBtn.disabled = false;
  requestDataBtn.textContent = "Veri İste";
}

requestDataBtn.addEventListener("click", requestTelemetry);

/* ------------------------------------------------------------
   BAŞLAT
   ------------------------------------------------------------ */
renderRelay();
setConnectionState(false, null);
addLog("INFO", "Panel başlatıldı — gerçek cihaz modu aktif (v1.0)");
addLog("INFO", `Cihaz adresi: ${CONFIG.ESP_HOST}`);
addLog("INFO", "Sayfa açılışında otomatik veri isteniyor...");
requestTelemetry();
addLog("INFO", "Otomatik veri akışı kapalı — veri almak için 'Veri İste' butonunu kullanın");
addLog("INFO", "Test verisi görmek için sağ üstteki 'Test Modu' kutusunu işaretleyin");
addLog("INFO", "LoRa modül ayarlarını uzaktan değiştirme özelliği v2.0'da eklenecek");
