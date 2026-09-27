/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR — Physical Signal, OLED, Buzzer & Gateway (ESP32 #2)
 * Target Hardware: ESP32 Dev Module + nRF24L01 + 0.96" SSD1306 OLED + Buzzer
 *
 * Conflict-Free Pinout ("D" Labels):
 *   - OLED SCL   -> D22 (Hardware I2C0 Clock)
 *   - OLED SDA   -> D21 (Hardware I2C0 Data)
 *   - OLED VCC   -> 3.3V or VIN
 *   - OLED GND   -> GND
 *   - nRF24 CE   -> D4
 *   - nRF24 CSN  -> D5
 *   - nRF24 SCK  -> D18 (Hardware VSPI)
 *   - nRF24 MISO -> D19 (Hardware VSPI)
 *   - nRF24 MOSI -> D23 (Hardware VSPI)
 *   - nRF24 VCC  -> VIN (5V) if black adapter board, or 3.3V (+10uF cap) if bare
 *   - nRF24 GND  -> GND
 *   - Buzzer (+) -> D25
 *   - Buzzer (-) -> GND
 * ==================================================================================
 */

#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include <SPI.h>
#include <RF24.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1

#define NRF_CE_PIN     4
#define NRF_CSN_PIN    5
#define BUZZER_PIN     25
#define STATUS_LED_PIN 2

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
RF24 radio(NRF_CE_PIN, NRF_CSN_PIN);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

// Wi-Fi Hotspot Credentials
const char* wifiSSID = "Prasanth's Pixel";
const char* wifiPass = "12345678";

WiFiUDP udp;
const unsigned int UDP_BROADCAST_PORT = 8888;

struct FramedRfPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS, 7=OriginCoords, 8=DestCoords
  uint8_t chunk_idx;     // 0 or 1
  uint8_t is_emergency;  // 1 = Emergency Active, 2 = Stuck Alert, 0 = Normal
  uint16_t packet_seq;
  char text_payload[26];
};

enum SignalState {
  SIG_RED,
  SIG_YELLOW,
  SIG_GREEN,
  SIG_STUCK
};

SignalState currentSignal = SIG_RED;
bool emergencyActive = false;
bool isStuckAlert    = false;
bool radioOnline     = false;
bool oledReady       = false;

String ambLocation     = "Awaiting Ambulance...";
String ambDestination  = "Manipal Hospital, Old Airport Rd";
String ambOriginCoords = "12.9562, 77.7011";
String ambDestCoords   = "12.9582, 77.6485";
String ambScale        = "Scale 4 (Code Red Priority)";
String ambCriticality  = "Critical - Severe Trauma / Cardiac";
String ambStatus       = "In Transit";
String ambSos          = "STANDBY";

uint16_t lastPacketSeq = 0;
unsigned long lastPacketRecvTime = 0;
const unsigned long TIMEOUT_MS = 2200;

unsigned long lastCycleTick = 0;
uint8_t normalCycleIndex = 0;

unsigned long lastSirenToggle = 0;
bool sirenState = false;

void renderOledTrafficSignal() {
  if (!oledReady) return;

  display.clearDisplay();

  if (!radioOnline) {
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(4, 3);
    display.print(F("! RF HARDWARE ERROR !"));

    display.setTextColor(SSD1306_WHITE);
    display.setCursor(4, 20);
    display.print(F("nRF24 Not Detected"));
    display.setCursor(4, 32);
    display.print(F("Check: 18,19,23,4,5"));
    display.setCursor(4, 46);
    display.print(F("Power: 5V/VIN or 3V3"));
    display.display();
    return;
  }

  if (currentSignal == SIG_STUCK) {
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(6, 3);
    display.print(F("! GRIDLOCK DETECTED !"));

    display.setTextColor(SSD1306_WHITE);
    display.drawRoundRect(4, 18, 120, 32, 4, SSD1306_WHITE);
    display.setCursor(14, 23);
    display.setTextSize(2);
    display.print(F("HOLD RED"));

    display.setTextSize(1);
    display.setCursor(8, 54);
    display.print(F("POLICE CLEARANCE REQ"));

  } else if (currentSignal == SIG_GREEN && emergencyActive) {
    display.fillRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(8, 3);
    display.print(F(">> GREEN CORRIDOR <<"));

    display.fillRect(4, 18, 120, 32, SSD1306_WHITE);
    display.setTextColor(SSD1306_BLACK, SSD1306_WHITE);
    display.setTextSize(2);
    display.setCursor(16, 26);
    display.print(F("GO GREEN"));

    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(10, 54);
    display.print(F(">>> CLEAR ARTERY >>>"));

  } else {
    display.drawRect(0, 0, 128, 14, SSD1306_WHITE);
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(12, 3);
    display.print(F("JUNCTION SIGNAL"));

    display.drawRoundRect(10, 18, 22, 44, 4, SSD1306_WHITE);

    if (currentSignal == SIG_RED) {
      display.fillCircle(21, 25, 4, SSD1306_WHITE);
      display.drawCircle(21, 37, 4, SSD1306_WHITE);
      display.drawCircle(21, 49, 4, SSD1306_WHITE);

      display.setCursor(42, 24);
      display.setTextSize(2);
      display.print(F("STOP"));
      display.setTextSize(1);
      display.setCursor(42, 46);
      display.print(F("SIGNAL: RED"));

    } else if (currentSignal == SIG_YELLOW) {
      display.drawCircle(21, 25, 4, SSD1306_WHITE);
      display.fillCircle(21, 37, 4, SSD1306_WHITE);
      display.drawCircle(21, 49, 4, SSD1306_WHITE);

      display.setCursor(42, 24);
      display.setTextSize(2);
      display.print(F("WAIT"));
      display.setTextSize(1);
      display.setCursor(42, 46);
      display.print(F("SIGNAL: YELLOW"));

    } else {
      display.drawCircle(21, 25, 4, SSD1306_WHITE);
      display.drawCircle(21, 37, 4, SSD1306_WHITE);
      display.fillCircle(21, 49, 4, SSD1306_WHITE);

      display.setCursor(42, 24);
      display.setTextSize(2);
      display.print(F("FLOW"));
      display.setTextSize(1);
      display.setCursor(42, 46);
      display.print(F("SIGNAL: GREEN"));
    }
  }

  display.display();
}

void reassemblePayloadChunk(uint8_t fieldId, uint8_t chunkIdx, const char* text) {
  String chunk = String(text);
  switch (fieldId) {
    case 1: if (chunkIdx == 0) ambLocation = chunk; else ambLocation += chunk; break;
    case 2: if (chunkIdx == 0) ambDestination = chunk; else ambDestination += chunk; break;
    case 3: if (chunkIdx == 0) ambScale = chunk; else ambScale += chunk; break;
    case 4: if (chunkIdx == 0) ambCriticality = chunk; else ambCriticality += chunk; break;
    case 5: if (chunkIdx == 0) ambStatus = chunk; else ambStatus += chunk; break;
    case 6: if (chunkIdx == 0) ambSos = chunk; else ambSos += chunk; break;
    case 7: if (chunkIdx == 0) ambOriginCoords = chunk; else ambOriginCoords += chunk; break;
    case 8: if (chunkIdx == 0) ambDestCoords = chunk; else ambDestCoords += chunk; break;
  }
}

void broadcastWifiTelemetry() {
  if (WiFi.status() != WL_CONNECTED) return;

  String json = "{";
  json += "\"origin\":\"" + ambLocation + "\",";
  json += "\"destination\":\"" + ambDestination + "\",";
  json += "\"origin_coords\":\"" + ambOriginCoords + "\",";
  json += "\"dest_coords\":\"" + ambDestCoords + "\",";
  json += "\"signal\":\"" + String(emergencyActive ? "GREEN" : (currentSignal == SIG_RED ? "RED" : "YELLOW")) + "\",";
  json += "\"emergency\":" + String(emergencyActive ? "true" : "false") + ",";
  json += "\"is_stuck\":" + String(isStuckAlert ? "true" : "false") + ",";
  json += "\"scale\":\"" + ambScale + "\",";
  json += "\"criticality\":\"" + ambCriticality + "\",";
  json += "\"status\":\"" + ambStatus + "\",";
  json += "\"sos\":\"" + ambSos + "\",";
  json += "\"seq\":" + String(lastPacketSeq);
  json += "}";

  udp.beginPacket(IPAddress(255, 255, 255, 255), UDP_BROADCAST_PORT);
  udp.write((const uint8_t*)json.c_str(), json.length());
  udp.endPacket();
}

void setup() {
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(STATUS_LED_PIN, LOW);

  Serial.begin(115200);
  delay(500);

  Serial.println(F("\n============================================================"));
  Serial.println(F(" THE GREEN CORRIDOR — SIGNAL UNIT & RECEIVER (ESP32 #2)     "));
  Serial.println(F("============================================================"));

  Wire.begin(21, 22);
  Wire.setClock(400000);

  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C) || display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) {
    oledReady = true;
    Serial.println(F("[SUCCESS] 0.96\" SSD1306 OLED initialized!"));
  } else {
    Serial.println(F("[WARN] OLED not detected on 21 (SDA), 22 (SCL)."));
  }

  SPI.begin(18, 19, 23);
  SPI.setFrequency(4000000);
  pinMode(NRF_CSN_PIN, OUTPUT);
  digitalWrite(NRF_CSN_PIN, HIGH);
  pinMode(NRF_CE_PIN, OUTPUT);
  digitalWrite(NRF_CE_PIN, LOW);

  for (int attempt = 1; attempt <= 3; attempt++) {
    if (radio.begin()) {
      radioOnline = true;
      break;
    }
    delay(100);
  }

  if (radioOnline) {
    radio.setChannel(88);
    radio.setDataRate(RF24_1MBPS);
    radio.setPALevel(RF24_PA_MIN);
    radio.setAutoAck(false);
    radio.openReadingPipe(1, rfPipe);
    radio.startListening();
    Serial.println(F("[SUCCESS] nRF24 receiver active on Channel 88 @ RF24_PA_MIN!"));
  } else {
    Serial.println(F("[FAIL] nRF24 radio.begin() failed on ESP32 #2!"));
  }

  digitalWrite(BUZZER_PIN, HIGH);
  delay(60);
  digitalWrite(BUZZER_PIN, LOW);

  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSSID, wifiPass);

  unsigned long startWait = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startWait < 4000) {
    delay(200);
    Serial.print(F("."));
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(F("\n[WiFi] Connected to hotspot!"));
    udp.begin(UDP_BROADCAST_PORT);
  } else {
    Serial.println(F("\n[WiFi] Hotspot offline. Continuing with tabletop RF link."));
  }

  renderOledTrafficSignal();
}

void loop() {
  if (radioOnline) {
    while (radio.available()) {
      FramedRfPacket pkt;
      radio.read(&pkt, sizeof(pkt));

      lastPacketRecvTime = millis();
      lastPacketSeq = pkt.packet_seq;
      digitalWrite(STATUS_LED_PIN, HIGH);

      reassemblePayloadChunk(pkt.field_id, pkt.chunk_idx, pkt.text_payload);

      if (pkt.is_emergency > 0) {
        isStuckAlert = (pkt.is_emergency == 2);
        emergencyActive = true;
        currentSignal = isStuckAlert ? SIG_STUCK : SIG_GREEN;
      } else {
        emergencyActive = false;
        isStuckAlert = false;
      }

      renderOledTrafficSignal();

      // Output complete JSON INCLUDING origin_coords and dest_coords to Laptop 2
      Serial.printf("{\"location\":\"%s\",\"destination\":\"%s\",\"origin_coords\":\"%s\",\"dest_coords\":\"%s\",\"scale\":\"%s\",\"criticality\":\"%s\",\"status\":\"%s\",\"sos\":\"%s\",\"is_stuck\":%s,\"seq\":%u}\n",
                    ambLocation.c_str(), ambDestination.c_str(),
                    ambOriginCoords.c_str(), ambDestCoords.c_str(),
                    ambScale.c_str(), ambCriticality.c_str(),
                    ambStatus.c_str(), ambSos.c_str(),
                    isStuckAlert ? "true" : "false", lastPacketSeq);

      broadcastWifiTelemetry();
      digitalWrite(STATUS_LED_PIN, LOW);
    }
  }

  if (emergencyActive && (millis() - lastPacketRecvTime > TIMEOUT_MS)) {
    emergencyActive = false;
    isStuckAlert = false;
    currentSignal = SIG_RED;
    digitalWrite(BUZZER_PIN, LOW);
    Serial.println(F("[RESTORED] Ambulance left proximity. Signal set to RED."));
    renderOledTrafficSignal();
    broadcastWifiTelemetry();
  }

  if (!emergencyActive) {
    digitalWrite(BUZZER_PIN, LOW);
    unsigned long now = millis();
    if (now - lastCycleTick >= 4000) {
      lastCycleTick = now;
      normalCycleIndex = (normalCycleIndex + 1) % 3;
      if (normalCycleIndex == 0) currentSignal = SIG_RED;
      else if (normalCycleIndex == 1) currentSignal = SIG_YELLOW;
      else currentSignal = SIG_GREEN;
      renderOledTrafficSignal();
    }
  }

  if (emergencyActive && !isStuckAlert) {
    unsigned long now = millis();
    if (now - lastSirenToggle >= 120) {
      lastSirenToggle = now;
      sirenState = !sirenState;
      digitalWrite(BUZZER_PIN, sirenState ? HIGH : LOW);
    }
  } else {
    digitalWrite(BUZZER_PIN, LOW);
  }

  delay(2);
}