/* ============================================================
   UZAK DUGUM - Role + Toprak Nemi + AHT10(Sic/Nem) + Encoder + Basinc + OLED  (v1.0)
   ============================================================

   BU SURUMDE HARICI LoRa KUTUPHANESI KULLANILMIYOR. AUX BAGLI (D5).

   BAGLANTI (gateway ile AYNI LoRa kablolamasi):
     E22 M0   -> D4  (GPIO2)
     E22 M1   -> D3  (GPIO0)
     E22 TXD  -> D7  (SoftwareSerial RX)
     E22 RXD  -> D8  (SoftwareSerial TX)
     E22 AUX  -> D5
     E22 VCC  -> 3.3V,  GND -> GND

   BU DUGUME OZEL EK BAGLANTILAR:
     ROLE            -> D0
     AHT10 + SSD1306 -> AYNI I2C HATTI: SDA=D2, SCL=D1 (ikisi de
                        ayni iki kabloya paralel baglanir)
     TOPRAK NEMI     -> A0
     ENCODER         -> henuz bagli degil (test: sabit %75)
     SU BASINCI      -> henuz bagli degil (test: sabit 5.0 bar)
     (ESP8266'da tek analog pin (A0) var; encoder/basinc icin
      ESP32'ye gecince ayri ADC kanallari kullanilacak)

   D3/D4 boot pinleri - gateway'deki uyari burada da gecerli.
   D0 (GPIO16) role icin uygundur (PWM/interrupt gerektirmiyor).

   ONEMLI - BU SKETCH KENDI KLASORUNDE OLMALI:
     .../esp_remote_node/esp_remote_node.ino   (sadece bu dosya)

   GEREKLI KUTUPHANELER:
     - "Adafruit SSD1306"
     - "Adafruit GFX Library"
     - "Adafruit BusIO"
     (AHT10 icin ayri kutuphane GEREKMIYOR - ham I2C komutlariyla
      dogrudan okunuyor, bazi klonlarla Adafruit_AHTX0 uyumsuz
      cikti icin boyle daha guvenilir)

   HATA AYIKLAMA:
     Serial Monitor'u ac (115200 baud). Bu dugum LoRa'dan gelen
     HER BAYTI ham olarak ekrana basar, ayrica tanidigi her
     komutu ve gonderdigi cevabi loglar.

   PROTOKOL (v1.0 - LoRa ayar komutlari kaldirildi, v2.0'a ertelendi):
     Gelen "R1"  -> roleyi ac,  cevap: "A,RL1,S..,T..,H..,PR..,EN..\n"
     Gelen "R0"  -> roleyi kapat, cevap: "A,RL0,S..,T..,H..,PR..,EN..\n"
     Gelen "G"   -> sadece veri, cevap: "D,RL<0/1>,S..,T..,H..,PR..,EN..\n"
     Role komutlarinda da telemetri birlikte doner - web tarafi
     boylece rolenin gercek durumunu her ACK'te teyit edebiliyor.

   NOT: RF Setting'de paket boyutu 64 byte yapildi. Su anki en
   uzun mesajimiz ("D,RL0,S99.0,T99.0,H99.0,PR5.0,EN75\n" gibi)
   40 karakter civari, rahatlikla siniyor. Ileride ekstra alan
   eklenip 64 baytı asarsak (orn. cok fazla sensor birden) bu
   sinira tekrar dikkat etmemiz gerekecek - simdilik sorun yok.
   ============================================================ */

#include <SoftwareSerial.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
// NOT: Adafruit_AHTX0 kutuphanesi KULLANILMIYOR - bazi AHT10 klonlariyla
// uyumsuz oldugu icin (kalibrasyon biti hic set olmuyor, kutuphane
// surekli gecersiz/sifir veri donduruyor). AHT10'u asagida kendi ham
// I2C komutlarimizla okuyoruz - daha guvenilir.

#define AHT10_ADDR 0x38

/* ---------------- PIN TANIMLARI ---------------- */
#define PIN_M0 D4
#define PIN_M1 D3
#define PIN_RX D7 // E22 TXD -> buraya
#define PIN_TX D8 // E22 RXD -> buraya
#define PIN_AUX D5

#define PIN_RELAY D0
#define PIN_SDA D2 // AHT10 + SSD1306 ortak I2C hatti
#define PIN_SCL D1
#define PIN_SOIL A0

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

/* ---------------- FIXED TRANSMISSION ADRESLEME ----------------
   Bu dugum de Fixed (Point-to-Point) modda calisiyor. Gateway'e
   cevap gonderirken her seferinde ONCE gateway'in ADDH,ADDL,CHAN
   baytlarini yazmak zorundayiz.

   Kendi RF Setting aracinizdan okudugunuz gercek degerlerle
   asagidaki 3 satiri GUNCELLEYIN (testinizdeki degerlerle
   varsayilan olarak dolduruldu):
     - Bu dugumun (remote) kendi adresi : 0x0002
     - Gateway'in adresi                : 0x0001
     - Ikisinin de ayarli oldugu kanal  : 23 (0x17)
------------------------------------------------------------ */
#define GATEWAY_ADDR_H 0x00
#define GATEWAY_ADDR_L 0x01
#define LORA_CHANNEL 23

#define RELAY_ACTIVE_HIGH true

/* ------------------------------------------------------------
   TEST MODU: toprak nemi sensoru henuz bagli degilken kodu
   bozmadan test etmek icin. AHT10 GERCEK sensor olarak okunuyor
   (bu true/false'tan ETKILENMEZ) - eger AHT10 de henuz bagli
   degilse okuma basarisiz olur ve Serial'de acikca gorursun.
   Toprak nemini baglayinca bunu false yap.
   ------------------------------------------------------------ */
#define SOIL_NOT_CONNECTED_TEST_MODE false

/* Encoder ve su basinci henuz bagli degil - test icin sabit deger.
   Bagladiginda false yap, gercek okuma eklenene kadar (ESP32'ye
   gecince) kendi analogRead/pulse-sayma kodunu buraya ekleyeceksin. */
#define ENCODER_NOT_CONNECTED_TEST_MODE true
#define ENCODER_TEST_VALUE 75.0

#define PRESSURE_NOT_CONNECTED_TEST_MODE true
#define PRESSURE_TEST_VALUE 5.0

#define SOIL_RAW_DRY 800
#define SOIL_RAW_WET 370

const unsigned long AUX_WAIT_TIMEOUT_MS = 1000;

/* ---------------- NESNELER ---------------- */
SoftwareSerial loraSerial(PIN_RX, PIN_TX);
// AHT10 icin ayri bir nesne yok - dogrudan Wire ile konusuyoruz
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
bool oledOk = false;

bool relayState = false;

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
      Serial.println("[AUX] Zaman asimi - modul hazir olmadi");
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
  Serial.println(ready ? "[MODE] Normal moda gecildi (AUX HIGH)"
                       : "[MODE] Normal moda geciste AUX yanit vermedi");
}

/* ============================================================
   ROLE
   ============================================================ */
void applyRelay(bool on)
{
  relayState = on;
  bool pinLevel = RELAY_ACTIVE_HIGH ? on : !on;
  digitalWrite(PIN_RELAY, pinLevel ? HIGH : LOW);
  Serial.println(String("[ROLE] ") + (on ? "ACIK" : "KAPALI"));
}

/* ============================================================
   SENSORLER
   ============================================================ */
float readSoilPercent()
{
  if (SOIL_NOT_CONNECTED_TEST_MODE)
  {
    Serial.println("[TEST] Toprak nemi bagli degil - sabit %99 gonderiliyor");
    return 99.0;
  }
  int raw = analogRead(PIN_SOIL);
  float pct = (float)(SOIL_RAW_DRY - raw) * 100.0 / (SOIL_RAW_DRY - SOIL_RAW_WET);
  if (pct < 0)
    pct = 0;
  if (pct > 100)
    pct = 100;
  Serial.println("[SENSOR] Toprak nemi ham=" + String(raw) + " -> %" + String(pct, 1));
  return pct;
}

/* ============================================================
   AHT10 HAM I2C OKUMA (kutuphanesiz)
   Standart AHT10 protokolu:
     1) Olcum komutu gonder: 0xAC 0x33 0x00
     2) ~80ms bekle (sensor olcumu tamamlasin)
     3) 6 bayt oku: [durum][hum_H][hum_M][hum_L/temp_H][temp_M][temp_L]
     4) 20-bit nem ve sicaklik degerlerini ayikla ve olcekle
   ============================================================ */
bool aht10ReadRaw(float &temp, float &hum)
{
  Wire.beginTransmission(AHT10_ADDR);
  Wire.write(0xAC);
  Wire.write(0x33);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0)
  {
    Serial.println("[SENSOR] AHT10 I2C yazma hatasi (cihaz cevap vermedi)");
    return false;
  }

  delay(80); // sensorun olcumu tamamlamasi icin gerekli sure

  uint8_t got = Wire.requestFrom(AHT10_ADDR, 6);
  if (got != 6)
  {
    Serial.println("[SENSOR] AHT10'dan beklenen 6 bayt gelmedi (gelen: " + String(got) + ")");
    return false;
  }

  uint8_t data[6];
  for (int i = 0; i < 6; i++)
    data[i] = Wire.read();

  if (data[0] & 0x80)
  {
    Serial.println("[SENSOR] AHT10 hala mesgul (busy biti set) - olcum tamamlanmadi");
    return false;
  }

  uint32_t rawHum = ((uint32_t)data[1] << 12) | ((uint32_t)data[2] << 4) | (data[3] >> 4);
  uint32_t rawTemp = (((uint32_t)data[3] & 0x0F) << 16) | ((uint32_t)data[4] << 8) | data[5];

  hum = (rawHum / 1048576.0) * 100.0; // 2^20 = 1048576
  temp = (rawTemp / 1048576.0) * 200.0 - 50.0;

  return true;
}

bool readAHT10(float &temp, float &hum)
{
  for (int attempt = 1; attempt <= 3; attempt++)
  {
    bool gotReading = aht10ReadRaw(temp, hum);

    bool plausible = gotReading && !isnan(temp) && !isnan(hum) && temp > -40.0 && temp < 85.0 && hum >= 0.0 && hum <= 100.0;

    if (plausible)
    {
      Serial.println("[SENSOR] AHT10 temp=" + String(temp, 1) + " hum=" + String(hum, 1) + " (deneme " + String(attempt) + ")");
      return true;
    }

    Serial.println("[SENSOR] AHT10 gecersiz okuma (deneme " + String(attempt) + "/3): " + "temp=" + String(temp, 1) + " hum=" + String(hum, 1));
    delay(150);
  }

  Serial.println("[SENSOR] AHT10 okunamadi (3 deneme basarisiz - kablolamayi/I2C adresini kontrol et)");
  return false;
}

/* ============================================================
   OLED EKRAN GUNCELLE - son gonderilen telemetriyi gosterir
   ============================================================ */
void updateOled(const String &lastCsv, int rssi)
{
  if (!oledOk)
    return;
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  display.setCursor(0, 0);
  display.println("Uzak Dugum - LoRa");

  display.setCursor(0, 16);
  display.print("Role : ");
  display.println(relayState ? "ACIK" : "KAPALI");

  display.setCursor(0, 28);
  display.println(lastCsv);

  display.setCursor(0, 52);
  display.print("RSSI: ");
  if (rssi != 0)
    display.print(rssi);
  else
    display.print("N/A");
  display.println(" dBm");

  display.display();
}

/* ============================================================
   GELEN PAKETIN SINYAL GUCU (RSSI)
   ============================================================ */
int readTrailingRssiIfAny()
{
  unsigned long start = millis();
  while (millis() - start < 15)
  {
    if (loraSerial.available())
    {
      uint8_t b = loraSerial.read();
      int rssi = (int)b - 256;
      Serial.println("[RSSI] Ek bayt bulundu: " + String(rssi) + " dBm");
      return rssi;
    }
  }
  return 0;
}

/* ============================================================
   TELEMETRI CSV OLUSTUR
   Format: "RL<0/1>,S<val>,T<val>,H<val>,PR<val>,EN<val>"
   Hem "G" (sadece veri) hem "R1/R0" (role) cevabinda AYNI CSV
   kullanilir, boylece web tarafi her zaman role durumunu da gorur.
   ============================================================ */
float readEncoderPercent()
{
  if (ENCODER_NOT_CONNECTED_TEST_MODE)
  {
    Serial.println("[TEST] Encoder bagli degil - sabit " + String(ENCODER_TEST_VALUE, 0) + "% gonderiliyor");
    return ENCODER_TEST_VALUE;
  }
  // TODO: encoder baglaninca gercek okuma buraya (ESP8266'da tek
  // analog pin A0 toprak nemine ayrildigi icin ESP32'ye gecince
  // ayri bir ADC kanali kullanilacak).
  return 0;
}

float readPressureBar()
{
  if (PRESSURE_NOT_CONNECTED_TEST_MODE)
  {
    Serial.println("[TEST] Basinc sensoru bagli degil - sabit " + String(PRESSURE_TEST_VALUE, 1) + " bar gonderiliyor");
    return PRESSURE_TEST_VALUE;
  }
  // TODO: Gravity analog su basinci sensoru baglaninca gercek
  // analogRead + kalibrasyon buraya (ESP32'de ayri ADC kanali).
  return 0;
}

String buildTelemetryCsv()
{
  String rlPart = "RL" + String(relayState ? 1 : 0);

  float soil = readSoilPercent(); // kendi test modunu kendi icinde yonetiyor
  float temp, hum;
  bool ahtOk = readAHT10(temp, hum);
  String sensorPart;
  if (!ahtOk)
  {
    sensorPart = "S" + String(soil, 1) + ",T0.0,H0.0"; // AHT10 okunamadi - gorunur sekilde sifir, hata Serial'de goruluyor
  }
  else
  {
    sensorPart = "S" + String(soil, 1) + ",T" + String(temp, 1) + ",H" + String(hum, 1);
  }

  String pressurePart = "PR" + String(readPressureBar(), 1);
  String encoderPart = "EN" + String(readEncoderPercent(), 0);

  return rlPart + "," + sensorPart + "," + pressurePart + "," + encoderPart;
}

/* ============================================================
   FIXED MODE ADRES BASLIGI GONDER (gateway'e cevap yollarken)
   ============================================================ */
void writeFixedModeHeader()
{
  loraSerial.write((uint8_t)GATEWAY_ADDR_H);
  loraSerial.write((uint8_t)GATEWAY_ADDR_L);
  loraSerial.write((uint8_t)LORA_CHANNEL);
}

/* ============================================================
   GELEN KOMUTU ISLE
   v1.0: sadece R1/R0 (role) ve G (veri) destekleniyor.
   LoRa ayar komutlari (Q/C) v2.0'a ertelendi.
   ============================================================ */
void handleIncoming(const String &line)
{
  Serial.println("[CMD] Alinan satir: \"" + line + "\"");
  int rssi = readTrailingRssiIfAny();

  if (line == "R1" || line == "R0")
  {
    applyRelay(line == "R1");
    String csv = buildTelemetryCsv();
    String reply = "A," + csv + "\n";
    Serial.println("[REPLY] -> " + reply);
    writeFixedModeHeader();
    loraSerial.print(reply);
    updateOled(csv, rssi);
    return;
  }

  if (line == "G")
  {
    String csv = buildTelemetryCsv();
    String reply = "D," + csv + "\n";
    Serial.println("[REPLY] -> " + reply);
    writeFixedModeHeader();
    loraSerial.print(reply);
    updateOled(csv, rssi);
    return;
  }

  Serial.println("[CMD] Taninmayan komut, yok sayildi: \"" + line + "\"");
}

/* ============================================================
   KURULUM
   ============================================================ */
void setup()
{
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println("=== Uzak dugum baslatiliyor ===");

  pinMode(PIN_RELAY, OUTPUT);
  applyRelay(false);

  pinMode(PIN_M0, OUTPUT);
  pinMode(PIN_M1, OUTPUT);
  pinMode(PIN_AUX, INPUT);

  loraNormalMode();
  loraSerial.begin(9600);
  Serial.println("[SETUP] loraSerial 9600 baud ile baslatildi (RX=D7, TX=D8)");

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(50000); // 50kHz - calisan ESPHome testinizle ayni hiz.
                        // Varsayilan 100kHz bu sensorde/kablolamada
                        // iletisim hatasina sebep oluyordu.

  // Sensorunuz ESPHome testinde "AHT20" varyanti olarak calisti, bu
  // yuzden AHT20 tarzi baslatma komutunu kullaniyoruz (0xBE 0x08 0x00).
  // Bu komut cogu AHT10 klonuyla da uyumludur.
  Wire.beginTransmission(AHT10_ADDR);
  Wire.write(0xBE);
  Wire.write(0x08);
  Wire.write(0x00);
  Wire.endTransmission();
  delay(20);

  Serial.println("[SETUP] AHT10/AHT20 isinmasi icin bekleniyor...");
  delay(300);
  float dummyT, dummyH;
  readAHT10(dummyT, dummyH); // ilk okuma denemesi - sonuc kullanilmiyor, sadece isindirma

  oledOk = display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  if (!oledOk)
  {
    Serial.println("[SETUP] SSD1306 bulunamadi! (0x3C adresini kontrol et)");
  }
  else
  {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 20);
    display.println("Uzak Dugum Hazir");
    display.display();
    Serial.println("[SETUP] SSD1306 hazir.");
  }

  Serial.println("=== Hazir, komut bekleniyor ===");
  Serial.println("Ipucu: gateway'den 'TEST:merhaba' gonderirsen burada ham");
  Serial.println("baytlarin geldigini gormelisin (asagida [RAW] etiketiyle).");
}

/* ============================================================
   ANA DONGU - satir satir komut oku, gelen her baytI da logla
   ============================================================ */
String incoming = "";

void loop()
{
  while (loraSerial.available())
  {
    char c = loraSerial.read();

    Serial.print("[RAW] 0x");
    if ((uint8_t)c < 16)
      Serial.print("0");
    Serial.print((uint8_t)c, HEX);
    Serial.print(" ('");
    Serial.print((c >= 32 && c < 127) ? c : '.');
    Serial.println("')");

    if (c == '\n')
    {
      if (incoming.length() > 0)
      {
        handleIncoming(incoming);
        incoming = "";
      }
    }
    else if (c != '\r')
    {
      incoming += c;
    }
  }
  yield();
}
