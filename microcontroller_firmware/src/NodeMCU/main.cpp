#include <SPI.h>
#include <nRF24L01.h>
#include <RF24.h>

/*
 * =====================================================================
 * THE GREEN CORRIDOR — NODE 1: MOBILE AMBULANCE ON-BOARD UNIT (OBU)
 * Hardware: NodeMCU (ESP8266) + NRF24L01+ Transceiver
 * Power: 5V Battery Bank or 3.7V LiPo via VIN/5V pin
 * Function: Broadcasts continuous low-power tabletop V2X priority beacons.
 * =====================================================================
 */

// NodeMCU ESP8266 Hardware SPI Pin Mapping:
// NRF24 VCC  -> NodeMCU 3.3V  (IMPORTANT: Add a 10uF capacitor across VCC and GND!)
// NRF24 GND  -> NodeMCU GND
// NRF24 CE   -> GPIO 4  (Pin D2)
// NRF24 CSN  -> GPIO 15 (Pin D8)
// NRF24 SCK  -> GPIO 14 (Pin D5)
// NRF24 MOSI -> GPIO 13 (Pin D7)
// NRF24 MISO -> GPIO 12 (Pin D6)

#define PIN_CE   4   // D2
#define PIN_CSN  15  // D8
#define PIN_LED  2   // Onboard Blue LED (GPIO 2 / D4) - active LOW

RF24 radio(PIN_CE, PIN_CSN);

// Fixed 5-byte communication pipe for Emergency V2X
const uint64_t V2X_PIPE_ADDRESS = 0xE8E8F0F0E1LL;

// Tabletop V2X Packet Struct
struct __attribute__((packed)) V2XBeaconPayload {
  uint16_t vehicleId;    // 9020 = Lead ALS Ambulance
  uint8_t  priorityTier; // 1 = Critical Emergency Priority
  uint32_t seqNumber;    // Incrementing heartbeat sequence
  uint16_t speedKmh;     // Calibrated simulated velocity (48 km/h)
};

V2XBeaconPayload beaconData;
uint32_t lastTxMillis = 0;
const uint16_t TX_INTERVAL_MS = 60; // Transmit beacon every 60ms

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.println(F("=========================================="));
  Serial.println(F("THE GREEN CORRIDOR - AMBULANCE OBU (NODE 1)"));
  Serial.println(F("=========================================="));

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, HIGH); // Turn off LED initially (Active LOW)

  // Initialize NRF24L01 Radio
  if (!radio.begin()) {
    Serial.println(F("[-] ERROR: NRF24L01 hardware not detected! Check 3.3V wiring & SPI lines."));
    while (1) {
      // Fast error blink
      digitalWrite(PIN_LED, !digitalRead(PIN_LED));
      delay(100);
    }
  }

  // CRUCIAL FOR TABLETOP TESTING:
  // 1. Lowest transmission power drops radiation to -18 dBm.
  // 2. High 2 Mbps data rate demands higher SNR, limiting range to ~0.5m - 1.2m.
  radio.setPALevel(RF24_PA_MIN);
  radio.setDataRate(RF24_2MBPS);
  radio.setChannel(76); // Channel 76 (2.476 GHz) avoids common home Wi-Fi congestion
  radio.setAutoAck(false); // Broadcast mode without waiting for ACK packets
  radio.openWritingPipe(V2X_PIPE_ADDRESS);
  radio.stopListening(); // Put into TX mode

  // Populate static payload attributes
  beaconData.vehicleId = 9020;
  beaconData.priorityTier = 1;
  beaconData.seqNumber = 0;
  beaconData.speedKmh = 48;

  Serial.println(F("[+] NRF24L01 Initialized in RF24_PA_MIN (Tabletop Mode)."));
  Serial.println(F("[+] V2X Beacon Active on Pipe: 0xE8E8F0F0E1"));
}

void loop() {
  uint32_t currentMillis = millis();

  if (currentMillis - lastTxMillis >= TX_INTERVAL_MS) {
    lastTxMillis = currentMillis;
    beaconData.seqNumber++;

    // Transmit priority packet
    bool success = radio.write(&beaconData, sizeof(beaconData));

    // Heartbeat pulse: brief blink on transmission
    digitalWrite(PIN_LED, LOW);  // LED ON
    delay(4);
    digitalWrite(PIN_LED, HIGH); // LED OFF

    if (beaconData.seqNumber % 20 == 0) {
      Serial.print(F("[TX] Seq: "));
      Serial.print(beaconData.seqNumber);
      Serial.print(F(" | Vehicle: KA-01-EA-"));
      Serial.print(beaconData.vehicleId);
      Serial.print(F(" | PA: MIN | Status: "));
      Serial.println(success ? F("SENT") : F("FAILED"));
    }
  }
}