/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR — Physical Signal, OLED, Buzzer & Gateway (ESP32 #2)
 * Target Hardware: ESP32 Dev Module + nRF24L01 + 0.96" SSD1306 OLED + Buzzer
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

const char* wifiSSID = "Excitel_SIVAJAY_2.4Ghz";
const char* wifiPass = "Good4$all";

WiFiUDP udp;
const unsigned int UDP_BROADCAST_PORT = 8888;

struct FramedRfPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS, 7=OriginCoords, 8=DestCoords
  uint8_t is_emergency;  // 1 = Emergency Active, 2 = Stuck Alert, 0 = Normal
  uint16_t packet_seq;
  char text_payload[28];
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

String ambLocation    = "Awaiting Ambulance...";
String ambDestination = "Manipal Hospital, Old Airport Rd";
String ambScale       = "Scale 4 (Code Red Priority)";
String ambCriticality = "Critical - Severe Trauma / Cardiac";
String ambStatus      = "In Transit";
String ambSos         = "STANDBY";
float originLat       = 12.9562;
float originLng       = 77.7011;
float destLat         = 12.9582;
float destLng         = 77.6485;

uint16_t lastPacketSeq = 0;
unsigned long lastPacketRecvTime = 0;
const unsigned long TIMEOUT_MS = 2200; // Auto-restore to RED when vehicle departs tabletop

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
    display.print(F("Power: 3.3V / GND"));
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

void parseSingleCoord(const String& str, float& lat, float& lng) {
  int comma = str.indexOf(',');
  if (comma > 0) {
    String sLat = str.substring(0, comma);
    String sLng = str.substring(comma + 1);
    sLat.trim();
    sLng.trim();
    float pLat = sLat.toFloat();
    float pLng = sLng.toFloat();
    if (pLat >= -90.0f && pLat <= 90.0f && pLng >= -180.0f && pLng <= 180.0f && (pLat != 0.0f || pLng != 0.0f)) {
      lat = pLat;
      lng = pLng;
    }
  }
}

void parseLegacyCoords(const String& osmCoordsStr) {
  int semi = osmCoordsStr.indexOf(';');
  if (semi > 0) {
    String p1 = osmCoordsStr.substring(0, semi);
    String p2 = osmCoordsStr.substring(semi + 1);
    parseSingleCoord(p1, originLat, originLng);
    parseSingleCoord(p2, destLat, destLng);
  }
}

void broadcastWifiTelemetry() {
  if (WiFi.status() != WL_CONNECTED) return;

  String json = "{";
  json += "\"origin\":\"" + ambLocation + "\",";
  json += "\"destination\":\"" + ambDestination + "\",";
  json += "\"origin_coords\":[" + String(originLat, 5) + "," + String(originLng, 5) + "],";
  json += "\"dest_coords\":[" + String(destLat, 5) + "," + String(destLng, 5) + "],";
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

  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledReady = true;
    Serial.println(F("[SUCCESS] 0.96\" SSD1306 OLED initialized at 0x3C!"));
  } else if (display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) {
    oledReady = true;
    Serial.println(F("[SUCCESS] 0.96\" SSD1306 OLED initialized at 0x3D!"));
  } else {
    Serial.println(F("[WARN] OLED not detected. Verify 21 (SDA) and 22 (SCL)."));
  }

  SPI.begin(18, 19, 23);
  SPI.setFrequency(4000000);
  pinMode(NRF_CSN_PIN, OUTPUT);
  digitalWrite(NRF_CSN_PIN, HIGH);
  pinMode(NRF_CE_PIN, OUTPUT);
  digitalWrite(NRF_CE_PIN, LOW);

  for (int attempt = 1; attempt <= 3; attempt++) {
    if (radio.begin()) {
      if (radio.isChipConnected()) {
        radioOnline = true;
        break;
      }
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
    Serial.println(F("[SUCCESS] nRF24 receiver active on Channel 88 (PA: MIN)!"));
  } else {
    Serial.println(F("[FAIL] nRF24 radio.begin() returned FALSE on ESP32 #2!"));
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
    Serial.println(F("\n[WiFi] Connected to hotspot successfully!"));
    udp.begin(UDP_BROADCAST_PORT);
  } else {
    Serial.println(F("\n[WiFi] Hotspot offline. Continuing with tabletop RF link."));
  }

  renderOledTrafficSignal();
}

void loop() {
  // 1. Process incoming RF packets ONLY if radio initialized successfully
  if (radioOnline) {
    while (radio.available()) {
      FramedRfPacket pkt;
      radio.read(&pkt, sizeof(pkt));

      lastPacketRecvTime = millis();
      lastPacketSeq = pkt.packet_seq;
      digitalWrite(STATUS_LED_PIN, HIGH);

      String payload = String(pkt.text_payload);
      payload.trim();

      switch (pkt.field_id) {
        case 1: if (payload.length() > 0) ambLocation = payload; break;
        case 2: if (payload.length() > 0) ambDestination = payload; break;
        case 3: if (payload.length() > 0) ambScale = payload; break;
        case 4: if (payload.length() > 0) ambCriticality = payload; break;
        case 5: if (payload.length() > 0) ambStatus = payload; break;
        case 6: if (payload.length() > 0) ambSos = payload; break;
        case 7:
          if (payload.length() > 0) {
            if (payload.indexOf(';') >= 0) {
              parseLegacyCoords(payload);
            } else {
              parseSingleCoord(payload, originLat, originLng);
            }
          }
          break;
        case 8:
          if (payload.length() > 0) {
            parseSingleCoord(payload, destLat, destLng);
          }
          break;
      }

      if (pkt.is_emergency > 0) {
        isStuckAlert = (pkt.is_emergency == 2);
        emergencyActive = true;
        currentSignal = isStuckAlert ? SIG_STUCK : SIG_GREEN;
      } else {
        emergencyActive = false;
        isStuckAlert = false;
      }

      renderOledTrafficSignal();

      // Forward exact manual coordinates over USB Serial to Laptop 2 (receiver_dashboard.html)
      Serial.printf("{\"location\":\"%s\",\"destination\":\"%s\",\"origin_coords\":\"%.5f, %.5f\",\"dest_coords\":\"%.5f, %.5f\",\"coords\":\"%.5f,%.5f;%.5f,%.5f\",\"scale\":\"%s\",\"criticality\":\"%s\",\"status\":\"%s\",\"sos\":\"%s\",\"is_stuck\":%s,\"seq\":%u}\n",
                    ambLocation.c_str(), ambDestination.c_str(),
                    originLat, originLng, destLat, destLng,
                    originLat, originLng, destLat, destLng,
                    ambScale.c_str(), ambCriticality.c_str(), ambStatus.c_str(), ambSos.c_str(),
                    isStuckAlert ? "true" : "false", lastPacketSeq);

      // Relay OSM start and finish points over Wi-Fi UDP
      broadcastWifiTelemetry();
      digitalWrite(STATUS_LED_PIN, LOW);
    }
  }

  // 2. Tabletop Perimeter Auto-Restore: Restores signal when ambulance departs
  if (emergencyActive && (millis() - lastPacketRecvTime > TIMEOUT_MS)) {
    emergencyActive = false;
    isStuckAlert = false;
    currentSignal = SIG_RED;
    digitalWrite(BUZZER_PIN, LOW);
    Serial.println(F("[RESTORED] Ambulance left proximity. Signal set to RED."));
    renderOledTrafficSignal();
    broadcastWifiTelemetry();
  }

  // 3. Normal cycle when idle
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

  // 4. Siren tone modulation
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