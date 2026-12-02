# AgroLink LoRa (v1.0)

ESP32-S3 ve Ebyte E22-400T30D LoRa modülleriyle çalışan kablosuz telemetri ve kontrol sistemi.

Sistem iki ana parçadan oluşuyor:
1. **Gateway:** Wi-Fi üzerinden web arayüzü (`LittleFS`) ve HTTP uçları (`/api/telemetry`, `/api/command`) sunar, gelen istekleri LoRa üzerinden uzak düğüme iletir.
2. **Uzak Düğüm:** Gelen komutlara göre röleyi açıp kapatır; toprak nemi, sıcaklık/bağıl nem (AHT10/AHT20 ham I2C okuma), hat basıncı ve encoder verilerini toplayıp SSD1306 OLED ekranda gösterir ve LoRa üzerinden yanıt döner.

---

## Bağlantılar (Yazı ile)

### 1. Ortak LoRa Hattı (Gateway ve Uzak Düğüm — E22-400T30D)
- **VCC** -> `3.3V` (anten takılı olmadan enerji verilmemeli)
- **GND** -> `GND` (ortak şase)
- **M0** -> `D4` (`GPIO2`, normal mod için `LOW`)
- **M1** -> `D3` (`GPIO0`, normal mod için `LOW`)
- **TXD** -> `D7` (`GPIO13`, `SoftwareSerial` RX)
- **RXD** -> `D8` (`GPIO15`, `SoftwareSerial` TX)
- **AUX** -> `D5` (`GPIO14`, modül hazır/boşta durumu)

### 2. Uzak Düğüme Özel Ek Bağlantılar
- **Röle** -> `D0` (`GPIO16`)
- **AHT10 / AHT20** -> `SDA = D2`, `SCL = D1` (ortak I2C hattı, 50 kHz)
- **SSD1306 OLED (0x3C)** -> `SDA = D2`, `SCL = D1` (AHT10 ile aynı I2C hattına paralel)
- **Toprak Nemi Sensörü** -> `A0`
- **Encoder** -> Şu an bağlı değil (kodda `ENCODER_NOT_CONNECTED_TEST_MODE` aktif, sabit `%75`)
- **Su Basıncı Sensörü** -> Şu an bağlı değil (kodda `PRESSURE_NOT_CONNECTED_TEST_MODE` aktif, sabit `5.0` bar)

> Not: `D3` ve `D4` boot pinleridir; açılış ve yükleme sırasında hattın durumuna dikkat edilmelidir. ESP32-S3 üzerinde derleme ve pin eşleştirmeleri (`D0..D8`, `A0` ve `SoftwareSerial` kullanımı) kart paketine göre kontrol edilmelidir.

---

## Kurulum ve Çalıştırma

1. **Kütüphaneler:**
   - Gateway için: `ArduinoJson` (v6.x), `LittleFS`
   - Uzak düğüm için: `Adafruit SSD1306`, `Adafruit GFX Library`, `Adafruit BusIO` (`SoftwareSerial` ve `Wire` çekirdek/uyumlu kütüphanelerle gelir)
2. **LoRa RF Ayarları:** Her iki E22 modülü de Fixed Transmission modunda ve aynı kanal (`23`), Air Data Rate ve NetID değerlerinde ayarlanmış olmalıdır.
   - Gateway -> Uzak Düğüm: `0x0002`, kanal `23`
   - Uzak Düğüm -> Gateway: `0x0001`, kanal `23`
3. **Web Arayüzü (Gateway):** `index.html`, `style.css` ve `script.js` dosyalarını `data/` klasörüne koyup dosya sistemi yükleme aracıyla karta aktarın.
4. **Seri Port Testi (115200 baud):** Gateway üzerinden `TEST:merhaba` gönderildiğinde uzak düğüm gelen baytları `[RAW]` olarak loglar.

---

## Haberleşme Protokolü

Satır sonu (`\n`) ile biten metin paketleri kullanılır:

- `G` -> Telemetri isteği; uzak düğüm `D,RL<0/1>,S<val>,T<val>,H<val>,PR<val>,EN<val>\n` formatında döner.
- `R1` / `R0` -> Röleyi aç / kapat; uzak düğüm `A,RL<0/1>,S<val>,T<val>,H<val>,PR<val>,EN<val>\n` ile onay ve güncel durumu döner.
