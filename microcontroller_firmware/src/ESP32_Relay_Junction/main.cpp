/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR — Ambulance OBU Transmitter (ESP32 #1)
 * Target Hardware: ESP32 Dev Module + nRF24L01+ Transceiver
 *
 * Conflict-Free Pinout (VSPI):
 *   - nRF24 VCC  -> 3.3V (Must have 10uF - 100uF capacitor between 3.3V and GND)
 *   - nRF24 GND  -> GND
 *   - nRF24 CE   -> GPIO 4
 *   - nRF24 CSN  -> GPIO 5
 *   - nRF24 SCK  -> GPIO 18
 *   - nRF24 MISO -> GPIO 19
 *   - nRF24 MOSI -> GPIO 23
 *
 * Data Pipeline:
 *   1. Reads JSON from Laptop 1 (source_transmitter.html) over USB Serial @ 115200.
 *   2. Encodes origin/destination text + resolved GPS coordinates into framed packets.
 *   3. Broadcasts packets over nRF24 (Channel 88 @ RF24_PA_MIN for tabletop perimeter).
 * ==================================================================================
 */

#include <SPI.h>
#include <RF24.h>

#define NRF_CE_PIN     4
#define NRF_CSN_PIN    5
#define STATUS_LED_PIN 2

RF24 radio(NRF_CE_PIN, NRF_CSN_PIN);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

// Compact 32-byte framed RF packet structure
struct FramedRfPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS, 7=Coords
  uint8_t is_emergency;  // 1 = Emergency Active, 2 = Stuck Alert, 0 = Normal
  uint16_t packet_seq;
  char text_payload[28];
};

// Telemetry state cache
String ambLocation    = "Marathahalli Multiplex, Bengaluru";
String ambDestination = "Manipal Hospital, Old Airport Rd";
String ambScale       = "Scale 4 (Code Red Priority)";
String ambCriticality = "Critical - Severe Trauma / Cardiac";
String ambStatus      = "In Transit - Approaching Corridor Wave";
String ambSos         = "EMERGENCY SOS ACTIVE";
bool isStuck          = false;

// Coordinates cache for OSM Trajectory
float originLat = 12.9562;
float originLng = 77.7011;
float destLat   = 12.9582;
float destLng   = 77.6485;

uint16_t seqCounter = 0;
String serialRxBuffer = "";
unsigned long lastBeaconTime = 0;
const unsigned long BEACON_INTERVAL_MS = 250; // Continuous ~4Hz beacon
bool radioOnline = false;

// Resolve known landmark coordinates for OSM trajectory
void resolveCoordinates(const String& loc, const String& dest) {
  String l = loc;  l.toLowerCase();
  String d = dest; d.toLowerCase();

  if (l.indexOf("marathahalli") >= 0) { originLat = 12.9562; originLng = 77.7011; }
  else if (l.indexOf("kundalahalli") >= 0) { originLat = 12.9645; originLng = 77.7123; }
  else if (l.indexOf("indiranagar") >= 0) { originLat = 12.9784; originLng = 77.6408; }
  else if (l.indexOf("koramangala") >= 0) { originLat = 12.9352; originLng = 77.6245; }
  else if (l.indexOf("mg_road") >= 0 || l.indexOf("mg road") >= 0) { originLat = 12.9756; originLng = 77.6066; }
  else if (l.indexOf("domlur") >= 0) { originLat = 12.9609; originLng = 77.6387; }
  else if (l.indexOf("kadubeesanahalli") >= 0) { originLat = 12.9360; originLng = 77.6912; }

  if (d.indexOf("manipal") >= 0) { destLat = 12.9582; destLng = 77.6485; }
  else if (d.indexOf("hal") >= 0) { destLat = 12.9628; destLng = 77.6685; }
  else if (d.indexOf("sakra") >= 0) { destLat = 12.9272; destLng = 77.6835; }
  else if (d.indexOf("bowring") >= 0) { destLat = 12.9830; destLng = 77.6030; }
  else if (d.indexOf("apollo") >= 0) { destLat = 12.8943; destLng = 77.5985; }
}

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

void sendRfFrame(uint8_t fieldId, const String& text) {
  if (!radioOnline) return;

  FramedRfPacket pkt;
  pkt.field_id = fieldId;
  pkt.is_emergency = isStuck ? 2 : (ambSos.indexOf("ACTIVE") >= 0 ? 1 : 0);
  pkt.packet_seq = seqCounter;
  memset(pkt.text_payload, 0, sizeof(pkt.text_payload));
  text.substring(0, sizeof(pkt.text_payload) - 1).toCharArray(pkt.text_payload, sizeof(pkt.text_payload));

  radio.write(&pkt, sizeof(pkt));
  delayMicroseconds(100);
}

void broadcastAllRfFields() {
  seqCounter++;
  digitalWrite(STATUS_LED_PIN, HIGH);

  // Broadcast text fields
  sendRfFrame(1, ambLocation);
  sendRfFrame(2, ambDestination);
  sendRfFrame(3, ambScale);
  sendRfFrame(4, ambCriticality);
  sendRfFrame(5, ambStatus);
  sendRfFrame(6, ambSos);

  // Field 7: Formatted OSM Coordinates: "lat1,lng1;lat2,lng2"
  char coordsBuf[28];
  snprintf(coordsBuf, sizeof(coordsBuf), "%.4f,%.4f;%.4f,%.4f", originLat, originLng, destLat, destLng);
  sendRfFrame(7, String(coordsBuf));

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

  // Initialize hardware VSPI without binding pin 5 to the slave select peripheral
  SPI.begin(18, 19, 23);
  pinMode(NRF_CSN_PIN, OUTPUT);
  digitalWrite(NRF_CSN_PIN, HIGH);
  pinMode(NRF_CE_PIN, OUTPUT);
  digitalWrite(NRF_CE_PIN, LOW);

  if (!radio.begin()) {
    Serial.println(F("[FAIL] nRF24 radio.begin() returned FALSE!"));
    Serial.println(F("  -> Check SPI: SCK=18, MISO=19, MOSI=23, CE=4, CSN=5."));
    Serial.println(F("  -> Check 3.3V rail and capacitor."));
  } else if (!radio.isChipConnected()) {
    Serial.println(F("[WARN] nRF24 carrier chip not responding!"));
  } else {
    radioOnline = true;
    radio.setChannel(88);
    radio.setDataRate(RF24_1MBPS);
    radio.setPALevel(RF24_PA_MIN); // Low power for tabletop proximity range
    radio.setAutoAck(false);
    radio.openWritingPipe(rfPipe);
    radio.stopListening();
    Serial.println(F("[SUCCESS] nRF24 transmitter online! Channel 88 @ RF24_PA_MIN"));
  }

  resolveCoordinates(ambLocation, ambDestination);
  Serial.println(F("[READY] Awaiting telemetry from source_transmitter.html..."));
}

void loop() {
  // Read incoming JSON string from Laptop 1 via USB Serial
  while (Serial.available() > 0) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (serialRxBuffer.length() > 0) {
        String json = serialRxBuffer;
        serialRxBuffer = "";

        String loc  = extractJsonVal(json, "location");
        String dest = extractJsonVal(json, "destination");
        String sc   = extractJsonVal(json, "scale");
        String cr   = extractJsonVal(json, "criticality");
        String st   = extractJsonVal(json, "status");
        String so   = extractJsonVal(json, "sos");

        if (loc.length() > 0)  ambLocation = loc;
        if (dest.length() > 0) ambDestination = dest;
        if (sc.length() > 0)   ambScale = sc;
        if (cr.length() > 0)   ambCriticality = cr;
        if (st.length() > 0)   ambStatus = st;
        if (so.length() > 0)   ambSos = so;

        isStuck = (json.indexOf("\"is_stuck\":true") >= 0) || (st.indexOf("STUCK") >= 0);
        resolveCoordinates(ambLocation, ambDestination);

        Serial.printf("[TX-ACK] #%u | %s -> %s | SOS: %s | Stuck: %s\n",
                      seqCounter + 1, ambLocation.c_str(), ambDestination.c_str(),
                      ambSos.c_str(), isStuck ? "YES" : "NO");

        broadcastAllRfFields();
      }
    } else {
      serialRxBuffer += c;
    }
  }

  // Periodic heartbeat broadcast over nRF24
  unsigned long now = millis();
  if (now - lastBeaconTime >= BEACON_INTERVAL_MS) {
    lastBeaconTime = now;
    broadcastAllRfFields();
  }
}