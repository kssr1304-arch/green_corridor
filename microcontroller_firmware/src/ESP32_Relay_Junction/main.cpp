#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <RF24.h>
#include <SPI.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <nRF24L01.h>

/*
 * =====================================================================
 * THE GREEN CORRIDOR — NODE 2: SIGNAL 1 (JUNCTION A)
 * Hardware: ESP32 DevKit #1 + NRF24L01+ Rx + 0.96" I2C OLED (SSD1306)
 * Function: Monitors perimeter breach using NRF24, updates OLED HUD,
 *           and dispatches direct zero-backend ESP-NOW relay frame to Node 3.
 * =====================================================================
 */

// OLED I2C Pin Mapping:
// OLED VCC -> ESP32 3V3
// OLED GND -> ESP32 GND
// OLED SDA -> GPIO 21
// OLED SCL -> GPIO 22
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// NRF24L01 SPI Pin Mapping:
// NRF24 VCC  -> ESP32 3V3 (Place a 10uF-100uF capacitor across VCC/GND!)
// NRF24 GND  -> ESP32 GND
// NRF24 CE   -> GPIO 4
// NRF24 CSN  -> GPIO 5
// NRF24 SCK  -> GPIO 18
// NRF24 MOSI -> GPIO 23
// NRF24 MISO -> GPIO 19
#define PIN_NRF_CE 4
#define PIN_NRF_CSN 5

RF24 radio(PIN_NRF_CE, PIN_NRF_CSN);
const uint64_t V2X_PIPE_ADDRESS = 0xE8E8F0F0E1LL;

struct __attribute__((packed)) V2XBeaconPayload
{
    uint16_t vehicleId;
    uint8_t priorityTier;
    uint32_t seqNumber;
    uint16_t speedKmh;
};

// Direct Offline Inter-Signal Relay Frame
struct __attribute__((packed)) InterSignalRelayFrame
{
    char eventType[16];      // "RELAY_TRIGGER"
    uint16_t vehicleId;      // 9020
    uint8_t sourceSignalId;  // 1 (Junction A)
    uint8_t targetSignalId;  // 2 (Junction B)
    uint16_t staggerDelayMs; // 40 ms
    uint32_t sendTimestamp;
};

// Universal Broadcast Peer (Works without pre-pairing MAC addresses)
uint8_t broadcastAddress[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// Phasing and detection states
enum SignalState
{
    STATE_NORMAL_CYCLE,
    STATE_GREEN_CORRIDOR
};
SignalState currentMode = STATE_NORMAL_CYCLE;

uint32_t lastBreachPacketMillis = 0;
const uint32_t CORRIDOR_HOLD_TIME_MS = 4000; // Hold corridor green 4s after last beacon
bool relayDispatched = false;
uint32_t cycleTimer = 0;

void updateOledDisplay(bool isBreach, uint16_t vehId, uint32_t seq)
{
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // Top header banner
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print(F("THE GREEN CORRIDOR"));
    display.drawLine(0, 10, 127, 10, SSD1306_WHITE);

    if (isBreach)
    {
        // High-visibility Emergency Pre-emption HUD
        display.setTextSize(1);
        display.setCursor(0, 15);
        display.print(F("V2X BEACON DETECTED!"));

        display.setTextSize(2);
        display.setCursor(0, 27);
        display.print(F("AMB-"));
        display.print(vehId);

        display.setTextSize(1);
        display.setCursor(0, 47);
        display.print(F("SIG 1: LOCKED GREEN"));
        display.setCursor(0, 56);
        display.print(F("ESP-NOW RELAY -> SIG2"));
    }
    else
    {
        // Normal autonomous municipal round-robin HUD
        display.setTextSize(1);
        display.setCursor(0, 16);
        display.print(F("STATUS: SCANNING RF..."));

        display.setCursor(0, 28);
        display.print(F("Perimeter: PA_MIN"));

        display.setCursor(0, 42);
        display.print(F("Signal 1: "));
        // Alternate simulated cycle for visual indicator
        if ((millis() / 2500) % 2 == 0)
        {
            display.print(F("[ RED ]"));
        }
        else
        {
            display.print(F("[ GREEN ]"));
        }

        display.setCursor(0, 55);
        display.print(F("Awaiting OBU Beacon..."));
    }

    display.display();
}

void setup()
{
    Serial.begin(115200);
    delay(200);

    Serial.println(F("\n=========================================="));
    Serial.println(F("THE GREEN CORRIDOR - SIGNAL 1 (NODE 2)"));
    Serial.println(F("=========================================="));

    // 1. Initialize OLED Display (I2C on GPIO 21 & 22)
    Wire.begin(21, 22);
    if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C))
    {
        Serial.println(F("[-] Warning: OLED 0x3C not found. Checking 0x3D..."));
        display.begin(SSD1306_SWITCHCAPVCC, 0x3D);
    }
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(10, 25);
    display.print(F("Initializing Sig 1..."));
    display.display();

    // 2. Initialize ESP-NOW on native 2.4 GHz channel
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    if (esp_now_init() != ESP_OK)
    {
        Serial.println(F("[-] Error initializing ESP-NOW"));
    }
    else
    {
        Serial.println(F("[+] ESP-NOW Mesh Stack Ready."));
    }

    // Register broadcast peer
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, broadcastAddress, 6);
    peerInfo.channel = 1;
    peerInfo.encrypt = false;
    if (esp_now_add_peer(&peerInfo) != ESP_OK)
    {
        Serial.println(F("[-] Failed to register broadcast peer"));
    }
    else
    {
        Serial.println(F("[+] Broadcast Peer Registered (FF:FF:FF:FF:FF:FF)"));
    }

    // 3. Initialize NRF24L01 Receiver
    if (!radio.begin())
    {
        Serial.println(F("[-] ERROR: NRF24L01 Receiver hardware not found on SPI!"));
    }
    else
    {
        radio.setPALevel(RF24_PA_MIN);
        radio.setDataRate(RF24_2MBPS);
        radio.setChannel(76);
        radio.setAutoAck(false);
        radio.openReadingPipe(1, V2X_PIPE_ADDRESS);
        radio.startListening();
        Serial.println(F("[+] NRF24L01 Rx Listening on Ch 76."));
    }

    updateOledDisplay(false, 0, 0);
}

void loop()
{
    uint32_t now = millis();

    // Check if NRF24 received an ambulance packet
    if (radio.available())
    {
        V2XBeaconPayload rxPacket;
        radio.read(&rxPacket, sizeof(rxPacket));

        if (rxPacket.vehicleId == 9020)
        {
            lastBreachPacketMillis = now;
            currentMode = STATE_GREEN_CORRIDOR;

            // First breach: dispatch the direct offline ESP-NOW relay frame to Signal 2
            if (!relayDispatched)
            {
                relayDispatched = true;

                InterSignalRelayFrame relayMsg;
                strncpy(relayMsg.eventType, "RELAY_TRIGGER", sizeof(relayMsg.eventType));
                relayMsg.vehicleId = rxPacket.vehicleId;
                relayMsg.sourceSignalId = 1;
                relayMsg.targetSignalId = 2;
                relayMsg.staggerDelayMs = 40; // 40ms stagger cascade
                relayMsg.sendTimestamp = now;

                esp_err_t result = esp_now_send(broadcastAddress, (uint8_t *)&relayMsg, sizeof(relayMsg));

                Serial.println(F("--------------------------------------------------"));
                Serial.print(F("[!] V2X PERIMETER BREACH! AMB-"));
                Serial.print(rxPacket.vehicleId);
                Serial.println(F(" DETECTED IN RANGE!"));
                Serial.print(F("[>] DISPATCHING DIRECT ESP-NOW RELAY FRAME (40ms Stagger)... Result: "));
                Serial.println(result == ESP_OK ? F("SUCCESS") : F("FAILED"));
                Serial.println(F("--------------------------------------------------"));
            }

            updateOledDisplay(true, rxPacket.vehicleId, rxPacket.seqNumber);
        }
    }

    // Check timeout to return to autonomous phasing
    if (currentMode == STATE_GREEN_CORRIDOR && (now - lastBreachPacketMillis > CORRIDOR_HOLD_TIME_MS))
    {
        currentMode = STATE_NORMAL_CYCLE;
        relayDispatched = false;
        Serial.println(F("[i] Ambulance cleared perimeter. Signal 1 returning to cycle."));
        updateOledDisplay(false, 0, 0);
    }

    // Refresh periodic OLED state in idle
    if (currentMode == STATE_NORMAL_CYCLE && (now - cycleTimer > 1000))
    {
        cycleTimer = now;
        updateOledDisplay(false, 0, 0);
    }
}
