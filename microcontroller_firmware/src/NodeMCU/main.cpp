/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR — Physical Tabletop Intersection Controller (Node 2)
 * Target Hardware: NodeMCU (ESP8266) + nRF24L01 + 0.96" SSD1306 OLED + Piezo Buzzer
 * 
 * Hardware Pinout (Configured to your exact pin specifications):
 *   - nRF24 CE   -> D2 (GPIO 4)
 *   - nRF24 CSN  -> D1 (GPIO 5)
 *   - nRF24 SCK  -> D5 (GPIO 14 - Hardware SPI)
 *   - nRF24 MISO -> D6 (GPIO 12 - Hardware SPI)
 *   - nRF24 MOSI -> D7 (GPIO 13 - Hardware SPI)
 *   - nRF24 VCC  -> 3V3 (Add 10uF - 100uF capacitor between 3V3 & GND)
 *   - nRF24 GND  -> GND
 * 
 *   - OLED SDA   -> D3 (GPIO 0 - Software I2C Data)
 *   - OLED SCL   -> D0 (GPIO 16 - Software I2C Clock)
 *   - OLED VCC   -> 3V3 or 5V
 *   - OLED GND   -> GND
 * 
 *   - Buzzer (+) -> D8 (GPIO 15 - Active HIGH Driver)
 *   - Buzzer (-) -> GND
 *   - Status LED -> D4 (GPIO 2 - Onboard LED)
 * 
 * Mission:
 *   Sits in the center of the table as the Physical Intersection.
 *   - NORMAL STATE: OLED draws a Red Traffic Light ("CROSS-TRAFFIC GREEN / CORRIDOR RED").
 *   - EMERGENCY INBOUND: Catches RF beacon at tabletop range, sounds Piezo Buzzer siren,
 *     and flips OLED to an inverted high-contrast banner:
 *     "SIGNAL: >> GREEN WAVE << | AMBULANCE CLEARANCE ACTIVE | HOLD CROSS LANES".
 * ==================================================================================
 */

#include <SPI.h>
#include <RF24.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// User Specified Pins
#define NRF_CE_PIN      D2  // GPIO 4
#define NRF_CSN_PIN     D1  // GPIO 5
#define STATUS_LED_PIN  D4  // GPIO 2 (Onboard LED, active low)

// OLED I2C Pins
#define OLED_SDA_PIN    D3  // GPIO 0
#define OLED_SCL_PIN    D0  // GPIO 16

// Physical Buzzer Pin
#define BUZZER_PIN      D8  // GPIO 15 (Clean boot pin, pulled low at startup)

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
RF24 radio(NRF_CE_PIN, NRF_CSN_PIN);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

// Compact 32-byte framed packet
struct FramedRfPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS
  uint8_t is_emergency;  // 1 = Emergency Active, 2 = Stuck Alert, 0 = Normal
  uint16_t packet_seq;
  char text_payload[28];
};

bool emergencySignalActive = false;
bool isStuckAlert = false;
String lastReportedLocation = "En Route...";
uint16_t lastPacketSeq = 0;
unsigned long lastPacketRecvTime = 0;
const unsigned long SIGNAL_TIMEOUT_MS = 2200; // Auto-restore if RF carrier leaves tabletop
unsigned long lastSirenToggleTime = 0;
bool sirenToneState = false;
bool oledDetected = false;

// Draw animated Traffic Light graphic on the 0.96" OLED
void renderOledTrafficDisplay() {
  if (!oledDetected) return;

  display.clearDisplay();

  if (emergencySignalActive) {
    // ==========================================
    // EMERGENCY GREEN WAVE ACTIVE (PRIORITY)
    // ==========================================
    // Top Inverted Alert Banner
    display.fillRect(0, 0, 128, 12, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    display.setCursor(4, 2);
    display.setTextSize(1);
    if (isStuckAlert) {
      display.print(F("! GRIDLOCK OUTSIDE !"));
    } else {
      display.print(F(">> GREEN CORRIDOR <<"));
    }

    display.setTextColor(SSD1306_WHITE);

    // Large Bold Status Box
    display.drawRoundRect(2, 16, 124, 34, 4, SSD1306_WHITE);
    display.setCursor(8, 20);
    display.setTextSize(1);
    display.print(F("SIGNAL: "));
    display.setTextSize(2);
    display.setCursor(56, 18);
    display.print(F("GREEN"));

    display.setTextSize(1);
    display.setCursor(8, 36);
    if (isStuckAlert) {
      display.print(F("POLICE ESCORT REQ!"));
    } else {
      display.print(F("HOLD CROSS-LANES RED"));
    }

    // Bottom Telemetry Bar
    display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
    display.setCursor(2, 55);
    display.print(F("V2X#"));
    display.print(lastPacketSeq);
    display.setCursor(55, 55);
    display.print(lastReportedLocation.substring(0, 12));

  } else {
    // ==========================================
    // NORMAL ROUTINE INTERSECTION FLOW
    // ==========================================
    display.drawRect(0, 0, 128, 12, SSD1306_WHITE);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(6, 2);
    display.setTextSize(1);
    display.print(F("JUNCTION: NORMAL FLOW"));

    // Graphic Traffic Light Housing on Left
    display.drawRoundRect(10, 16, 22, 46, 3, SSD1306_WHITE);
    // Red Light (Active / Filled)
    display.fillCircle(21, 23, 4, SSD1306_WHITE);
    // Yellow Light (Hollow)
    display.drawCircle(21, 35, 4, SSD1306_WHITE);
    // Green Light (Hollow)
    display.drawCircle(21, 47, 4, SSD1306_WHITE);

    // Right Side Status Text
    display.setCursor(38, 20);
    display.setTextSize(1);
    display.print(F("CORRIDOR: RED"));

    display.setCursor(38, 32);
    display.print(F("CROSSWAY: GREEN"));

    display.setCursor(38, 46);
    display.print(F("RADAR: STANDBY"));

    display.drawLine(38, 58, 124, 58, SSD1306_WHITE);
    display.setCursor(38, 56);
  }

  display.display();
}

void setup() {
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(STATUS_LED_PIN, HIGH); // LED OFF (Active LOW on NodeMCU)

  Serial.begin(115200);
  delay(500);

  Serial.println(F("\n============================================================"));
  Serial.println(F(" THE GREEN CORRIDOR — TABLETOP SIGNAL UNIT (NodeMCU + OLED) "));
  Serial.println(F("============================================================"));
  Serial.printf("[PINS] nRF CE: D2 | CSN: D1 | OLED: SDA=D3, SCL=D0 | Buzzer: D8\n");

  // 1. Initialize Software I2C on D3 (SDA) and D0 (SCL) for OLED
  Wire.begin(OLED_SDA_PIN, OLED_SCL_PIN);
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledDetected = true;
    Serial.println(F("[SUCCESS] 0.96\" SSD1306 OLED initialized at 0x3C!"));
  } else if (display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) {
    oledDetected = true;
    Serial.println(F("[SUCCESS] 0.96\" SSD1306 OLED initialized at 0x3D!"));
  } else {
    Serial.println(F("[WARN] OLED not detected! Check D3 (SDA) & D0 (SCL) wiring."));
  }

  if (oledDetected) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(12, 18);
    display.setTextSize(1);
    display.println(F("THE GREEN CORRIDOR"));
    display.setCursor(16, 34);
    display.println(F("Signal RSU Active"));
    display.display();
    delay(1200);
  }

  // 2. Initialize nRF24 on Hardware SPI (D5, D6, D7) with CE=D2, CSN=D1
  if (!radio.begin()) {
    Serial.println(F("[FAIL] radio.begin() returned FALSE on NodeMCU! Check SPI wiring."));
  } else if (!radio.isChipConnected()) {
    Serial.println(F("[WARN] nRF24 chip not responding! Check 3V3 rail & capacitor."));
  } else {
    radio.setChannel(88);
    // Tabletop Proximity Optimization: Minimum RF output power (-18dBm) & 1Mbps
    radio.setDataRate(RF24_1MBPS);
    radio.setPALevel(RF24_PA_MIN);
    radio.setAutoAck(false);
    radio.openReadingPipe(1, rfPipe);
    radio.startListening();
    Serial.println(F("[SUCCESS] nRF24 receiver active on Ch 88 (PA: MIN for Tabletop)!"));
  }

  // Quick power-on siren chirp
  digitalWrite(BUZZER_PIN, HIGH);
  delay(100);
  digitalWrite(BUZZER_PIN, LOW);

  renderOledTrafficDisplay();
  Serial.println(F("[READY] Monitoring for tabletop emergency ambulance approach..."));
}

void loop() {
  // Read incoming packets from Ambulance ESP32 #1
  while (radio.available()) {
    FramedRfPacket pkt;
    radio.read(&pkt, sizeof(pkt));

    lastPacketRecvTime = millis();
    lastPacketSeq = pkt.packet_seq;
    digitalWrite(STATUS_LED_PIN, LOW); // LED ON (Active Low)

    String payload = String(pkt.text_payload);
    payload.trim();

    if (pkt.field_id == 1 && payload.length() > 0) {
      lastReportedLocation = payload;
    }

    if (pkt.is_emergency > 0) {
      isStuckAlert = (pkt.is_emergency == 2);
      if (!emergencySignalActive) {
        Serial.println(F("\n🚨 >>> [TABLETOP PREEMPTION TRIGGERED VIA RF] <<<"));
        Serial.println(F("   Command: OLED FLIPS TO GREEN WAVE | SOUNDING SIREN BUZZER"));
      }
      emergencySignalActive = true;
    } else {
      emergencySignalActive = false;
      isStuckAlert = false;
    }

    renderOledTrafficDisplay();
  }

  // Tabletop Distance Auto-Restore: if ambulance moves away (>2.2s without RF packet)
  if (emergencySignalActive && (millis() - lastPacketRecvTime > SIGNAL_TIMEOUT_MS)) {
    emergencySignalActive = false;
    isStuckAlert = false;
    digitalWrite(BUZZER_PIN, LOW);
    digitalWrite(STATUS_LED_PIN, HIGH);
    Serial.println(F("\n[DEPARTED] Ambulance departed tabletop perimeter. Signal restored to RED."));
    renderOledTrafficDisplay();
  }

  // Active Acoustic Siren Pattern (Warble chirp)
  if (emergencySignalActive) {
    unsigned long now = millis();
    if (now - lastSirenToggleTime >= 120) {
      lastSirenToggleTime = now;
      sirenToneState = !sirenToneState;
      digitalWrite(BUZZER_PIN, sirenToneState ? HIGH : LOW);
      digitalWrite(STATUS_LED_PIN, sirenToneState ? LOW : HIGH);
    }
  } else {
    digitalWrite(BUZZER_PIN, LOW);
    digitalWrite(STATUS_LED_PIN, HIGH);
  }

  delay(2);
}