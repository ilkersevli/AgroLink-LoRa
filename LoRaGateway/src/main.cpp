/* ============================================================
   ESP8266 + LoRa E22-400T30D - GATEWAY (WiFi + Web tarafi)   v1.0
   ============================================================

   v1.0 DEGISIKLIKLERI:
   - LoRa modul ayarlarini uzaktan degistirme (GET_CONFIG/CONFIG)
     KALDIRILDI -> v2.0'a ertelendi. Uzun "Q" mesaji sorunu da
     boylece ortadan kalkti.
   - Telemetriye ROLE durumu + ENCODER (%) + SU BASINCI (bar)
     eklendi.
   - Cihazin kendi Serial Monitor mesajlarinin bir kismi artik
     web sitesindeki Canli Kayit'ta da goruluyor (dlog()).
   - WiFi once eve (STA) baglanmayi dener, olmazsa kendi AP'sini
     acar.

   BAGLANTI:
     E22 M0   -> D4,  M1 -> D3,  TXD -> D7,  RXD -> D8,  AUX -> D5
     E22 VCC  -> 3.3V,  GND -> GND

   ONEMLI - BU SKETCH KENDI KLASORUNDE OLMALI (baska .ino koyma).

   GEREKLI KUTUPHANELER: ArduinoJson (v6), ESP8266 board paketi (LittleFS)

   HATA AYIKLAMA: Serial Monitor 115200 baud. USB uzerinden
   "TEST:merhaba" yazip LoRa hattini web'den bagimsiz test edebilirsin.

   WEB DOSYALARI: index.html/style.css/script.js -> /data klasoru ->
   Arduino IDE -> Tools -> "ESP8266 LittleFS Data Upload"
   ============================================================ */

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <SoftwareSerial.h>

/* ---------------- PIN TANIMLARI ---------------- */
#define PIN_M0 D4
#define PIN_M1 D3
#define PIN_RX D7
#define PIN_TX D8
#define PIN_AUX D5

/* ---------------- FIXED TRANSMISSION ADRESLEME ----------------
   Modul RF Setting araciyla dogrulanmis: CHAN/NETID/Air ayni.
   Buradaki adresler test kodunuzdaki degerlerle eslesiyor.
------------------------------------------------------------ */
#define REMOTE_ADDR_H 0x00
#define REMOTE_ADDR_L 0x02
#define LORA_CHANNEL 23

/* ---------------- WIFI ----------------
   Once bu STA bilgileriyle eve baglanmayi dener. Bos birakirsan
   veya baglanamazsa otomatik olarak AP moduna (192.168.4.1) duser.
------------------------------------------------------------ */
const char *WIFI_STA_SSID = "XXXXXX";
const char *WIFI_STA_PASS = "XXXXXX";
const unsigned long WIFI_STA_TIMEOUT_MS = 8000;

const char *AP_SSID = "LoRaKontrol";
const char *AP_PASS = "12345678";

/* ---------------- ZAMAN ASIMLARI ---------------- */
const unsigned long LORA_REPLY_TIMEOUT_MS = 3000;
const unsigned long AUX_WAIT_TIMEOUT_MS = 1000;

/* ---------------- NESNELER ---------------- */
SoftwareSerial loraSerial(PIN_RX, PIN_TX);
ESP8266WebServer server(80);

/* ============================================================
   CIHAZ LOGU - web sitesine tasinan kucuk halka tampon.
   Serial.println yerine dlog() kullaniyoruz: hem USB Serial'e
   hem de bu tampona yazar. Her HTTP cevabinda tampon web'e
   eklenir ve temizlenir - surekli polling gerekmez.
   ============================================================ */
#define DLOG_MAX_LINES 20
String dlogBuffer[DLOG_MAX_LINES];
int dlogCount = 0;

void dlog(const String &msg)
{
  Serial.println(msg);
  if (dlogCount < DLOG_MAX_LINES)
  {
    dlogBuffer[dlogCount++] = msg;
  }
  else
  {
    // tampon dolduysa en eskiyi at, yenisini ekle
    for (int i = 1; i < DLOG_MAX_LINES; i++)
      dlogBuffer[i - 1] = dlogBuffer[i];
    dlogBuffer[DLOG_MAX_LINES - 1] = msg;
  }
}

void attachAndClearLog(JsonDocument &doc)
{
  if (dlogCount == 0)
    return;
  JsonArray arr = doc.createNestedArray("log");
  for (int i = 0; i < dlogCount; i++)
    arr.add(dlogBuffer[i]);
  dlogCount = 0;
}

/* ============================================================
   AUX BEKLEME
   ============================================================ */
bool waitAuxHigh(unsigned long timeoutMs)
{
  unsigned long start = millis();
  while (digitalRead(PIN_AUX) == LOW)
  {
    if (millis() - start > timeoutMs)
    {
      dlog("[AUX] Zaman asimi - modul hazir olmadi");
      return false;
    }
    yield();
  }
  return true;
}

/* ============================================================
   E22 MOD KONTROLU
   ============================================================ */
void loraNormalMode()
{
  digitalWrite(PIN_M0, LOW);
  digitalWrite(PIN_M1, LOW);
  delay(10);
  bool ready = waitAuxHigh(AUX_WAIT_TIMEOUT_MS);
  dlog(ready ? "[MODE] Normal moda gecildi (AUX HIGH)" : "[MODE] AUX yanit vermedi");
}

void writeFixedModeHeader()
{
  loraSerial.write((uint8_t)REMOTE_ADDR_H);
  loraSerial.write((uint8_t)REMOTE_ADDR_L);
  loraSerial.write((uint8_t)LORA_CHANNEL);
}

/* ============================================================
   STATIK DOSYA SERVISI
   ============================================================ */
void serveFile(const char *path, const char *contentType)
{
  if (!LittleFS.exists(path))
  {
    server.send(404, "text/plain", "Dosya bulunamadi: " + String(path));
    return;
  }
  File f = LittleFS.open(path, "r");
  server.streamFile(f, contentType);
  f.close();
}
void handleRoot() { serveFile("/index.html", "text/html"); }
void handleCss() { serveFile("/style.css", "text/css"); }
void handleJs() { serveFile("/script.js", "application/javascript"); }

/* ============================================================
   LoRa GONDER/AL
   ============================================================ */
String sendAndWaitReply(const String &msg)
{
  while (loraSerial.available())
    loraSerial.read();

  dlog("[TX] -> " + msg);
  waitAuxHigh(AUX_WAIT_TIMEOUT_MS);
  writeFixedModeHeader();
  loraSerial.print(msg + "\n");
  waitAuxHigh(AUX_WAIT_TIMEOUT_MS);

  String line = "";
  int totalBytesSeen = 0;
  unsigned long start = millis();

  while (millis() - start < LORA_REPLY_TIMEOUT_MS)
  {
    if (loraSerial.available())
    {
      char c = loraSerial.read();
      totalBytesSeen++;
      if (c == '\n')
      {
        if (line.length() > 0)
        {
          dlog("[RX] Satir alindi: " + line);
          return line;
        }
      }
      else if (c != '\r')
      {
        line += c;
      }
    }
    yield();
  }

  dlog("[RX] ZAMAN ASIMI - toplam gelen bayt: " + String(totalBytesSeen));
  return "";
}

/* CSV: "RL1,S45.0,T23.4,H55.0,PR5.0,EN75" -> JSON alanlari */
bool parseTelemetryFields(const String &csv, JsonDocument &doc)
{
  bool haveSoil = false, haveTemp = false, haveHum = false;
  int startPos = 0;

  while (startPos < (int)csv.length())
  {
    int comma = csv.indexOf(',', startPos);
    String part = (comma == -1) ? csv.substring(startPos) : csv.substring(startPos, comma);

    if (part.startsWith("RL"))
      doc["relay"] = part.substring(2).toInt();
    else if (part.startsWith("S"))
    {
      doc["soil"] = part.substring(1).toFloat();
      haveSoil = true;
    }
    else if (part.startsWith("T"))
    {
      doc["temp"] = part.substring(1).toFloat();
      haveTemp = true;
    }
    else if (part.startsWith("H"))
    {
      doc["hum"] = part.substring(1).toFloat();
      haveHum = true;
    }
    else if (part.startsWith("PR"))
      doc["pressure"] = part.substring(2).toFloat();
    else if (part.startsWith("EN"))
      doc["encoder"] = part.substring(2).toFloat();

    if (comma == -1)
      break;
    startPos = comma + 1;
  }
  return haveSoil && haveTemp && haveHum;
}

/* ============================================================
   /api/telemetry  (GET)
   ============================================================ */
void handleTelemetry()
{
  dlog("[HTTP] GET /api/telemetry");
  DynamicJsonDocument doc(384);
  String reply = sendAndWaitReply("G");

  // RSSI: modulun trailing rssi baytini ekleyecegimiz yer burasi olurdu;
  // su an gateway tarafinda ayrica okumuyoruz, remote node kendi
  // gordugu RSSI'yi CSV icine koymuyor - eklenirse buraya dahil edilir.

  if (reply.length() == 0 || !reply.startsWith("D,"))
  {
    doc["ok"] = false;
    doc["reason"] = "no_reply";
  }
  else
  {
    String csv = reply.substring(2);
    if (parseTelemetryFields(csv, doc))
    {
      doc["ok"] = true;
      if (!doc.containsKey("rssi"))
        doc["rssi"] = 0;
    }
    else
    {
      doc["ok"] = false;
      doc["reason"] = "malformed_reply";
    }
  }

  attachAndClearLog(doc);
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

/* ============================================================
   /api/command  (POST) — sadece rolе SET (v1.0)
   ============================================================ */
void handleCommand()
{
  if (!server.hasArg("plain"))
  {
    server.send(400, "application/json", "{\"ok\":false,\"reason\":\"no_body\"}");
    return;
  }

  dlog("[HTTP] POST /api/command body: " + server.arg("plain"));

  DynamicJsonDocument in(384);
  if (deserializeJson(in, server.arg("plain")))
  {
    server.send(400, "application/json", "{\"ok\":false,\"reason\":\"invalid_json\"}");
    return;
  }

  String cmd = in["cmd"] | "";

  if (cmd == "SET")
  {
    int val = in["val"] | 0;
    String reply = sendAndWaitReply(val ? "R1" : "R0");

    DynamicJsonDocument doc(384);
    if (reply.length() == 0 || !reply.startsWith("A,"))
    {
      doc["ok"] = false;
      doc["reason"] = "no_ack";
    }
    else
    {
      String csv = reply.substring(2);
      parseTelemetryFields(csv, doc);
      if (!doc.containsKey("rssi"))
        doc["rssi"] = 0;
      doc["ok"] = true;
    }
    attachAndClearLog(doc);
    String out;
    serializeJson(doc, out);
    server.send(200, "application/json", out);
    return;
  }

  DynamicJsonDocument doc(128);
  doc["ok"] = false;
  doc["reason"] = "unknown_cmd";
  attachAndClearLog(doc);
  String out;
  serializeJson(doc, out);
  server.send(400, "application/json", out);
}

/* ============================================================
   USB SERIAL UZERINDEN BAGIMSIZ LoRa TESTI
   ============================================================ */
void handleUsbDebugCommand()
{
  if (!Serial.available())
    return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (!line.startsWith("TEST:"))
    return;

  String msg = line.substring(5);
  Serial.println("[DEBUG-TX] LoRa'ya gonderiliyor: " + msg);
  waitAuxHigh(AUX_WAIT_TIMEOUT_MS);
  writeFixedModeHeader();
  loraSerial.print(msg + "\n");
  waitAuxHigh(AUX_WAIT_TIMEOUT_MS);

  Serial.println("[DEBUG-RX] 3 saniye boyunca gelen ham baytlar:");
  unsigned long start = millis();
  int count = 0;
  while (millis() - start < 3000)
  {
    if (loraSerial.available())
    {
      char c = loraSerial.read();
      count++;
      Serial.print("[DEBUG-RX] 0x");
      if ((uint8_t)c < 16)
        Serial.print("0");
      Serial.print((uint8_t)c, HEX);
      Serial.print(" ('");
      Serial.print((c >= 32 && c < 127) ? c : '.');
      Serial.println("')");
    }
    yield();
  }
  Serial.println("[DEBUG-RX] Bitti. Toplam " + String(count) + " bayt geldi.");
}

/* ============================================================
   WIFI: ONCE EVE BAGLAN, OLMAZSA AP AC
   ============================================================ */
void setupWiFi()
{
  if (String(WIFI_STA_SSID).length() > 0 && String(WIFI_STA_SSID) != "EV_WIFI_ADINIZI_YAZIN")
  {
    Serial.println("[WIFI] Eve baglaniliyor: " + String(WIFI_STA_SSID));
    WiFi.mode(WIFI_STA);

    IPAddress local_IP(192, 168, 1, 200);
    IPAddress gateway(192, 168, 1, 1);
    IPAddress subnet(255, 255, 255, 0);
    IPAddress primaryDNS(8, 8, 8, 8);
    IPAddress secondaryDNS(1, 1, 1, 1);
    WiFi.config(local_IP, gateway, subnet, primaryDNS, secondaryDNS);
    if (!WiFi.config(local_IP, gateway, subnet, primaryDNS, secondaryDNS))
    {
      Serial.println("[WIFI] Statik IP ayarlanamadi!");
    }

    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < WIFI_STA_TIMEOUT_MS)
    {
      delay(250);
      Serial.print(".");
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED)
    {
      Serial.print("[WIFI] Baglandi! IP adresi: ");
      Serial.println(WiFi.localIP());
      Serial.println("[WIFI] ONEMLI: script.js icindeki CONFIG.ESP_HOST degerini");
      Serial.println("       yukaridaki IP ile guncelleyin (statik IP degilse degisebilir).");
      return;
    }
    Serial.println("[WIFI] Eve baglanilamadi, AP moduna geciliyor...");
  }
  else
  {
    Serial.println("[WIFI] STA bilgisi girilmemis, dogrudan AP moduna geciliyor...");
  }

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.print("[WIFI] AP acildi. IP: ");
  Serial.println(WiFi.softAPIP()); // 192.168.4.1
}

/* ============================================================
   KURULUM
   ============================================================ */
void setup()
{
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("=== ESP8266 LoRa Gateway baslatiliyor (v1.0) ===");

  pinMode(PIN_M0, OUTPUT);
  pinMode(PIN_M1, OUTPUT);
  pinMode(PIN_AUX, INPUT);

  loraNormalMode();
  loraSerial.begin(9600);
  dlog("[SETUP] loraSerial 9600 baud ile baslatildi (RX=D7, TX=D8)");

  if (!LittleFS.begin())
    Serial.println("[SETUP] LittleFS baslatilamadi! Once web dosyalarini yukle.");
  else
    Serial.println("[SETUP] LittleFS hazir.");

  setupWiFi();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/style.css", HTTP_GET, handleCss);
  server.on("/script.js", HTTP_GET, handleJs);
  server.on("/api/telemetry", HTTP_GET, handleTelemetry);
  server.on("/api/command", HTTP_POST, handleCommand);

  server.begin();
  Serial.println("[SETUP] Web sunucu basladi.");
  Serial.println("=== Hazir. Test icin Serial Monitor'e 'TEST:merhaba' yazabilirsin ===");
}

void loop()
{
  server.handleClient();
  handleUsbDebugCommand();
}
