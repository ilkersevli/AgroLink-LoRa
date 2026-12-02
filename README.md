# AgroLink LoRa (v1.0)

Wireless telemetry and remote relay control system communicating point-to-point (Fixed Transmission) over Ebyte E22-400T30D LoRa modules.

The system consists of two main units:
- **Gateway:** Connects to Wi-Fi (or opens an access point at `192.168.4.1` if unavailable), serves a web interface (`LittleFS`) with HTTP endpoints (`/api/telemetry`, `/api/command`), and forwards incoming requests over LoRa to the remote node.
- **Remote Node:** Switches the relay on or off upon `R1`/`R0` commands; reads soil moisture, temperature and relative humidity (raw I2C for AHT10/AHT20), line pressure, and encoder values; updates an SSD1306 OLED display; and responds in CSV format.

---

## Wiring

### 1. Shared LoRa Link (Gateway and Remote Node — E22-400T30D)
- **VCC** -> `3.3V` (do not power without an antenna attached)
- **GND** -> `GND` (common ground)
- **M0** -> `D4` (`GPIO2`, `LOW` for normal mode)
- **M1** -> `D3` (`GPIO0`, `LOW` for normal mode)
- **TXD** -> `D7` (`GPIO13`, `SoftwareSerial` RX)
- **RXD** -> `D8` (`GPIO15`, `SoftwareSerial` TX)
- **AUX** -> `D5` (`GPIO14`, module ready/busy status)

### 2. Additional Remote Node Connections
- **Relay** -> `D0` (`GPIO16`)
- **AHT10 / AHT20** -> `SDA = D2`, `SCL = D1` (shared I2C bus, 50 kHz)
- **SSD1306 OLED (0x3C)** -> `SDA = D2`, `SCL = D1` (in parallel on the same I2C bus)
- **Soil Moisture Sensor** -> `A0`
- **Encoder** -> Not connected yet (`ENCODER_NOT_CONNECTED_TEST_MODE` enabled, fixed `75%`)
- **Water Pressure Sensor** -> Not connected yet (`PRESSURE_NOT_CONNECTED_TEST_MODE` enabled, fixed `5.0` bar)

> Note: `D3` and `D4` are strapping/boot pins; keep boot states in mind during reset and flashing. Verify pin mappings (`D0..D8`, `A0`) and `SoftwareSerial` behavior on ESP32-S3 according to your board package.

---

## Setup and Usage

1. **Libraries:**
   - Gateway: `ArduinoJson` (v6.x), `LittleFS`
   - Remote Node: `Adafruit SSD1306`, `Adafruit GFX Library`, `Adafruit BusIO` (`SoftwareSerial` and `Wire` come with the board/core libraries)
2. **LoRa RF Settings:** Configure both E22 modules in Fixed Transmission mode with matching channel (`23`), Air Data Rate, and NetID.
   - Gateway -> Remote Node: target address `0x0002`, channel `23`
   - Remote Node -> Gateway: target address `0x0001`, channel `23`
3. **Web Assets (Gateway):** Place `index.html`, `style.css`, and `script.js` inside `data/` and upload them to the filesystem.
4. **Serial Debug (115200 baud):** Sending `TEST:merhaba` from the gateway logs incoming raw bytes as `[RAW]` on the remote node.

---

## Protocol

Line-delimited (`\n`) ASCII packets:

- `G` -> Request telemetry; remote node replies with `D,RL<0/1>,S<val>,T<val>,H<val>,PR<val>,EN<val>\n`.
- `R1` / `R0` -> Turn relay on / off; remote node replies with `A,RL<0/1>,S<val>,T<val>,H<val>,PR<val>,EN<val>\n`.
