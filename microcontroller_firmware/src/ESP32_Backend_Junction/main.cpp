/*
 * ==================================================================================
 * Project: THE GREEN CORRIDOR - Traffic Receiver Unit (ESP32 #2)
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
 *   ESP32 #2 captures framed nRF24 packets from ESP32 #1, reassembles the 6 fields,
 *   and outputs formatted JSON to Destination PC (receiver_console.html) over USB Serial.
 * ==================================================================================
 */

#include <SPI.h>
#include <RF24.h>

#define NRF_CE_PIN     4
#define NRF_CSN_PIN    5
#define STATUS_LED_PIN 2

RF24 radio(NRF_CE_PIN, NRF_CSN_PIN);
const uint8_t rfPipe[5] = {'G', 'C', 'O', 'R', '1'};

struct FramedTelemetryPacket {
  uint8_t field_id;      // 1=Loc, 2=Dest, 3=Scale, 4=Crit, 5=Status, 6=SOS
  uint8_t packet_seq;
  char text_payload[30];
};

String rcvLocation    = "Waiting...";
String rcvDestination = "Waiting...";
String rcvScale       = "Waiting...";
String rcvCriticality = "Waiting...";
String rcvStatus      = "Waiting...";
String rcvSos         = "STANDBY";
uint32_t rxCounter    = 0;
bool hasNewData       = false;
unsigned long lastEmitTime = 0;

void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, LOW);

  Serial.begin(115200);
  delay(500);

  Serial.println(F("\n============================================================"));
  Serial.println(F("     THE GREEN CORRIDOR | TRAFFIC RECEIVER UNIT (ESP32 #2)  "));
  Serial.println(F("============================================================"));

  SPI.begin(18, 19, 23, 5);

  if (!radio.begin()) {
    Serial.println(F("[FAIL] nRF24 radio.begin() returned FALSE! Check wiring."));
  } else if (!radio.isChipConnected()) {
    Serial.println(F("[WARN] nRF24 carrier chip not detected! Check 3.3V rail."));
  } else {
    Serial.println(F("[SUCCESS] nRF24L01+ receiver online!"));
    radio.setChannel(88);
    radio.setDataRate(RF24_2MBPS);
    radio.setPALevel(RF24_PA_MIN);
    radio.setAutoAck(false);
    radio.openReadingPipe(1, rfPipe);
    radio.startListening();
  }

  Serial.println(F("[READY] Listening for V2X packets from Ambulance ESP32..."));
}

void loop() {
  while (radio.available()) {
    FramedTelemetryPacket pkt;
    radio.read(&pkt, sizeof(pkt));

    digitalWrite(STATUS_LED_PIN, HIGH);
    rxCounter++;
    hasNewData = true;

    String content = String(pkt.text_payload);
    content.trim();

    switch (pkt.field_id) {
      case 1: rcvLocation    = content; break;
      case 2: rcvDestination = content; break;
      case 3: rcvScale       = content; break;
      case 4: rcvCriticality = content; break;
      case 5: rcvStatus      = content; break;
      case 6: rcvSos         = content; break;
    }

    digitalWrite(STATUS_LED_PIN, LOW);
  }

  // Stream JSON to Destination PC whenever new frames arrive or every 350ms
  unsigned long now = millis();
  if (hasNewData && (now - lastEmitTime >= 350)) {
    lastEmitTime = now;
    hasNewData = false;

    // Send single-line JSON string over USB Serial for receiver_console.html
    Serial.printf("{\"location\":\"%s\",\"destination\":\"%s\",\"scale\":\"%s\",\"criticality\":\"%s\",\"status\":\"%s\",\"sos\":\"%s\",\"seq\":%u}\n",
                  rcvLocation.c_str(),
                  rcvDestination.c_str(),
                  rcvScale.c_str(),
                  rcvCriticality.c_str(),
                  rcvStatus.c_str(),
                  rcvSos.c_str(),
                  rxCounter);
  }

  delay(2);
}