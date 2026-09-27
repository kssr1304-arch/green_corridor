/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR — Ambulance OBU Transmitter (ESP32 #1)
 * Target Hardware: ESP32 Dev Module + nRF24L01+ Transceiver
 *
 * Conflict-Free Pinout (VSPI / "D" Labels):
 *   - nRF24 VCC  -> VIN (5V) if black adapter board, or 3.3V (+10uF cap) if bare
 *   - nRF24 GND  -> GND
 *   - nRF24 CE   -> D4
 *   - nRF24 CSN  -> D5
 *   - nRF24 SCK  -> D18
 *   - nRF24 MISO -> D19
 *   - nRF24 MOSI -> D23
 * ==================================================================================
 */

#include <SPI.h>
#include <RF24.h>

#define NRF_CE_PIN     4
#define NRF_CSN_PIN    5
#define STATUS_LED_PIN 2

RF24 radio(NRF_CE_PIN, NRF_CSN_PIN, 4000000);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

// 31-byte framed RF packet (Fits within nRF24 32-byte hardware ceiling)
// chunk_idx: 0 = chars 0..24, 1 = chars 25..49 (Enables full 50-character strings)
struct FramedRfPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS, 7=OriginCoords, 8=DestCoords
  uint8_t chunk_idx;     // 0 or 1
  uint8_t is_emergency;  // 1 = Emergency Active, 2 = Stuck Alert, 0 = Normal
  uint16_t packet_seq;
  char text_payload[26];
};

// Telemetry state cache
String ambLocation     = "Marathahalli Multiplex, Bengaluru";
String ambDestination  = "Manipal Hospital, Old Airport Rd";
String ambOriginCoords = "12.9562, 77.7011";
String ambDestCoords   = "12.9582, 77.6485";
String ambScale        = "Scale 4 (Code Red Priority)";
String ambCriticality  = "Critical - Severe Trauma / Cardiac";
String ambStatus       = "In Transit - Approaching Corridor Wave";
String ambSos          = "EMERGENCY SOS ACTIVE";
bool isStuck           = false;

uint16_t seqCounter = 0;
String serialRxBuffer = "";
unsigned long lastBeaconTime = 0;
const unsigned long BEACON_INTERVAL_MS = 250;
bool radioOnline = false;

String extractJsonVal(const String& json, const String& key) {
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

// Transmit field across 1 or 2 chunks (Eliminating 27-character cutoff)
void sendRfField(uint8_t fieldId, const String& text) {
  if (!radioOnline) return;

  int len = text.length();

  // Chunk 0 (Chars 0..24)
  FramedRfPacket pkt;
  pkt.field_id = fieldId;
  pkt.chunk_idx = 0;
  pkt.is_emergency = isStuck ? 2 : (ambSos.indexOf("ACTIVE") >= 0 ? 1 : 0);
  pkt.packet_seq = seqCounter;
  memset(pkt.text_payload, 0, sizeof(pkt.text_payload));
  text.substring(0, 25).toCharArray(pkt.text_payload, 26);
  radio.write(&pkt, sizeof(pkt));
  delayMicroseconds(150);

  // Chunk 1 (Chars 25..49, if string exceeds 25 characters)
  if (len > 25) {
    pkt.chunk_idx = 1;
    memset(pkt.text_payload, 0, sizeof(pkt.text_payload));
    text.substring(25, 50).toCharArray(pkt.text_payload, 26);
    radio.write(&pkt, sizeof(pkt));
    delayMicroseconds(150);
  }
}

void broadcastAllRfFields() {
  seqCounter++;
  digitalWrite(STATUS_LED_PIN, HIGH);

  sendRfField(1, ambLocation);
  sendRfField(2, ambDestination);
  sendRfField(3, ambScale);
  sendRfField(4, ambCriticality);
  sendRfField(5, ambStatus);
  sendRfField(6, ambSos);
  sendRfField(7, ambOriginCoords);
  sendRfField(8, ambDestCoords);

  digitalWrite(STATUS_LED_PIN, LOW);
}

void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);

  Serial.begin(115200);
  delay(500);

  Serial.println(F("\n============================================================"));
  Serial.println(F("     THE GREEN CORRIDOR — AMBULANCE OBU (ESP32 #1)          "));
  Serial.println(F("============================================================"));

  SPI.begin(18, 19, 23, 5);
  delay(150);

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
    radio.setPALevel(RF24_PA_MIN); // Proximity-calibrated for tabletop testing
    radio.setAutoAck(false);
    radio.openWritingPipe(rfPipe);
    radio.stopListening();
    Serial.println(F("[SUCCESS] nRF24 transmitter online! Channel 88 @ RF24_PA_MIN"));
  } else {
    Serial.println(F("[FAIL] nRF24 radio.begin() failed on ESP32 #1!"));
  }

  Serial.println(F("[READY] Awaiting telemetry from source_transmitter.html..."));
}

void loop() {
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialRxBuffer.length() > 0) {
        String json = serialRxBuffer;
        serialRxBuffer = "";

        String loc     = extractJsonVal(json, "location");
        String dest    = extractJsonVal(json, "destination");
        String oCoords = extractJsonVal(json, "origin_coords");
        String dCoords = extractJsonVal(json, "dest_coords");
        String sc      = extractJsonVal(json, "scale");
        String cr      = extractJsonVal(json, "criticality");
        String st      = extractJsonVal(json, "status");
        String so      = extractJsonVal(json, "sos");

        if (loc.length() > 0)     ambLocation     = loc;
        if (dest.length() > 0)    ambDestination  = dest;
        if (oCoords.length() > 0) ambOriginCoords = oCoords;
        if (dCoords.length() > 0) ambDestCoords   = dCoords;
        if (sc.length() > 0)      ambScale        = sc;
        if (cr.length() > 0)      ambCriticality  = cr;
        if (st.length() > 0)      ambStatus       = st;
        if (so.length() > 0)      ambSos          = so;

        isStuck = (json.indexOf("\"is_stuck\":true") >= 0) || (st.indexOf("STUCK") >= 0);

        Serial.printf("[TX-ACK] #%u | %s -> %s | OriginGPS: %s | DestGPS: %s\n",
                      seqCounter + 1, ambLocation.c_str(), ambDestination.c_str(),
                      ambOriginCoords.c_str(), ambDestCoords.c_str());

        broadcastAllRfFields();
      }
    } else {
      serialRxBuffer += c;
    }
  }

  unsigned long now = millis();
  if (now - lastBeaconTime >= BEACON_INTERVAL_MS) {
    lastBeaconTime = now;
    broadcastAllRfFields();
  }
}