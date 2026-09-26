/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR - Ambulance Telemetry Transmitter (ESP32 #1)
 * Target Hardware: ESP32 Dev Module + nRF24L01+ Transceiver
 * 
 * Hardware Pinout (VSPI):
 *   - nRF24 VCC  -> ESP32 3.3V (10uF - 100uF capacitor between 3.3V and GND)
 *   - nRF24 GND  -> ESP32 GND
 *   - nRF24 CE   -> GPIO 4
 *   - nRF24 CSN  -> GPIO 5
 *   - nRF24 SCK  -> GPIO 18
 *   - nRF24 MISO -> GPIO 19
 *   - nRF24 MOSI -> GPIO 23
 * 
 * Pipeline:
 *   Source PC (source_dispatch.html) sends JSON over USB Serial (115200 baud).
 *   ESP32 #1 re-frames the 6 fields and broadcasts them wirelessly to ESP32 #2 over nRF24.
 * ==================================================================================
 */

#include <SPI.h>
#include <RF24.h>

#define NRF_CE_PIN     4
#define NRF_CSN_PIN    5
#define STATUS_LED_PIN 2

RF24 radio(NRF_CE_PIN, NRF_CSN_PIN);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

// Compact 32-byte max framed payload for nRF24
struct FramedTelemetryPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS
  uint8_t packet_seq;
  char text_payload[30];
};

// Cached telemetry values
String ambLocation    = "Marathahalli Multiplex, Bengaluru";
String ambDestination = "Manipal Hospital, Old Airport Rd";
String ambScale       = "Scale 4 (Code Red Priority)";
String ambCriticality = "Critical - Severe Trauma / Cardiac";
String ambStatus      = "In Transit - Approaching Corridor Wave";
String ambSos         = "EMERGENCY SOS ACTIVE";

uint8_t seq = 0;
String serialRxBuffer = "";
unsigned long lastBeaconTime = 0;
const unsigned long BEACON_INTERVAL_MS = 450; // Continuous wireless heartbeat

void sendFrame(uint8_t fieldId, const String& text) {
  FramedTelemetryPacket pkt;
  pkt.field_id = fieldId;
  pkt.packet_seq = seq;
  memset(pkt.text_payload, 0, sizeof(pkt.text_payload));
  text.substring(0, sizeof(pkt.text_payload) - 1).toCharArray(pkt.text_payload, sizeof(pkt.text_payload));

  radio.write(&pkt, sizeof(pkt));
  delayMicroseconds(200);
}

void transmitAllFields() {
  seq++;
  digitalWrite(STATUS_LED_PIN, HIGH);

  sendFrame(1, ambLocation);
  sendFrame(2, ambDestination);
  sendFrame(3, ambScale);
  sendFrame(4, ambCriticality);
  sendFrame(5, ambStatus);
  sendFrame(6, ambSos);

  digitalWrite(STATUS_LED_PIN, LOW);
  Serial.printf("[TX #%u] %s -> %s | SOS: %s\n", seq, ambLocation.c_str(), ambDestination.c_str(), ambSos.c_str());
}

// Lightweight JSON value extractor
String extractJsonValue(const String& json, const String& key) {
  String searchKey = "\"" + key + "\":\"";
  int startIdx = json.indexOf(searchKey);
  if (startIdx == -1) {
    searchKey = "\"" + key + "\": \"";
    startIdx = json.indexOf(searchKey);
    if (startIdx == -1) return "";
  }
  startIdx += searchKey.length();
  int endIdx = json.indexOf("\"", startIdx);
  if (endIdx == -1) return "";
  return json.substring(startIdx, endIdx);
}

void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);

  Serial.begin(115200);
  delay(500);

  Serial.println(F("\n============================================================"));
  Serial.println(F("   THE GREEN CORRIDOR | AMBULANCE TRANSMITTER NODE (ESP32)  "));
  Serial.println(F("============================================================"));

  SPI.begin(18, 19, 23, 5);

  if (!radio.begin()) {
    Serial.println(F("[FAIL] nRF24 radio.begin() returned FALSE! Check wiring."));
  } else if (!radio.isChipConnected()) {
    Serial.println(F("[WARN] nRF24 carrier chip not detected! Check 3.3V rail."));
  } else {
    Serial.println(F("[SUCCESS] nRF24L01+ transmitter online!"));
    radio.setChannel(88);
    radio.setDataRate(RF24_2MBPS);
    radio.setPALevel(RF24_PA_MIN);
    radio.setAutoAck(false);
    radio.openWritingPipe(rfPipe);
    radio.stopListening();
  }

  Serial.println(F("[READY] Awaiting JSON commands from source_dispatch.html..."));
}

void loop() {
  // Read incoming JSON commands from Source PC via USB Serial
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialRxBuffer.length() > 0) {
        String json = serialRxBuffer;
        serialRxBuffer = "";

        String loc  = extractJsonValue(json, "location");
        String dest = extractJsonValue(json, "destination");
        String sc   = extractJsonValue(json, "scale");
        String cr   = extractJsonValue(json, "criticality");
        String st   = extractJsonValue(json, "status");
        String so   = extractJsonValue(json, "sos");

        if (loc.length() > 0)  ambLocation = loc;
        if (dest.length() > 0) ambDestination = dest;
        if (sc.length() > 0)   ambScale = sc;
        if (cr.length() > 0)   ambCriticality = cr;
        if (st.length() > 0)   ambStatus = st;
        if (so.length() > 0)   ambSos = so;

        Serial.println(F("[OK] Payload updated from Source PC."));
        transmitAllFields();
      }
    } else {
      serialRxBuffer += c;
    }
  }

  // Periodic heartbeat transmission
  unsigned long now = millis();
  if (now - lastBeaconTime >= BEACON_INTERVAL_MS) {
    lastBeaconTime = now;
    transmitAllFields();
  }
}