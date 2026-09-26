#include <WiFi.h>
#include <esp_now.h>

/*
 * =====================================================================
 * THE GREEN CORRIDOR — NODE 3: SIGNAL 2 + WEBSERIAL GATEWAY (DUAL ROLE)
 * Hardware: ESP32 DevKit #2 + Active Buzzer (+ USB to Presentation Laptop)
 * Function: Receives direct ESP-NOW relay packet from Signal 1 (< 3ms),
 *           executes calibrated 40ms cascade delay, sounds alert chirp,
 *           flips Signal 2 Green, and streams JSON out of USB Serial (115200)
 *           directly to Google Chrome running the simulation!
 * =====================================================================
 */

// Active Buzzer Pin (GPIO 18)
#define PIN_BUZZER 18

// Optional Local Mini Traffic Head LEDs:
#define PIN_LED_RED 25   // Wire via 220 ohm resistor to GND
#define PIN_LED_GREEN 26 // Wire via 220 ohm resistor to GND

// Struct matching Signal 1's broadcast frame
struct __attribute__((packed)) InterSignalRelayFrame
{
    char eventType[16];
    uint16_t vehicleId;
    uint8_t sourceSignalId;
    uint8_t targetSignalId;
    uint16_t staggerDelayMs;
    uint32_t sendTimestamp;
};

// Non-blocking trigger and alert state machine
bool pendingCascade = false;
uint32_t cascadeTriggerTime = 0;
uint16_t activeVehicleId = 0;
uint32_t corridorReleaseTime = 0;
const uint32_t SIGNAL_GREEN_DURATION = 5000; // Hold Green for 5 seconds

void soundBuzzerDoubleChirp()
{
    // Audible high-pitch double chirp indicating offline green wave arrival
    digitalWrite(PIN_BUZZER, HIGH);
    delay(50);
    digitalWrite(PIN_BUZZER, LOW);
    delay(35);
    digitalWrite(PIN_BUZZER, HIGH);
    delay(65);
    digitalWrite(PIN_BUZZER, LOW);
}

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
void onDataRecv(const esp_now_recv_info *info, const uint8_t *incomingData, int len)
{
#else
void onDataRecv(const uint8_t *mac, const uint8_t *incomingData, int len)
{
#endif
    if (len == sizeof(InterSignalRelayFrame))
    {
        InterSignalRelayFrame frame;
        memcpy(&frame, incomingData, sizeof(frame));

        if (strcmp(frame.eventType, "RELAY_TRIGGER") == 0)
        {
            uint32_t now = millis();
            activeVehicleId = frame.vehicleId;

            // Schedule the 40ms stagger execution
            pendingCascade = true;
            cascadeTriggerTime = now + frame.staggerDelayMs;

            // Print immediate debug receipt
            Serial.print(F("[ESP-NOW PACKET IN] Source: Sig "));
            Serial.print(frame.sourceSignalId);
            Serial.print(F(" | Vehicle: AMB-"));
            Serial.print(frame.vehicleId);
            Serial.print(F(" | Scheduling "));
            Serial.print(frame.staggerDelayMs);
            Serial.println(F("ms stagger cascade..."));
        }
    }
}

void setup()
{
    // Connect at 115200 baud for WebSerial compatibility with Web Dashboard
    Serial.begin(115200);
    delay(300);

    pinMode(PIN_BUZZER, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);

    pinMode(PIN_LED_RED, OUTPUT);
    pinMode(PIN_LED_GREEN, OUTPUT);

    // Initial State: Red Light Active
    digitalWrite(PIN_LED_RED, HIGH);
    digitalWrite(PIN_LED_GREEN, LOW);

    Serial.println();
    Serial.println(F("=================================================="));
    Serial.println(F("THE GREEN CORRIDOR - SIGNAL 2 + GATEWAY (NODE 3)"));
    Serial.println(F("=================================================="));

    // Initialize ESP-NOW in Station Mode
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();

    if (esp_now_init() != ESP_OK)
    {
        Serial.println(F("[-] Error initializing ESP-NOW on Node 3!"));
        return;
    }

    // Register receive callback
    esp_now_register_recv_cb(onDataRecv);

    Serial.println(F("[+] Signal 2 Mesh Receiver Active."));
    Serial.println(F("[+] WebSerial JSON Bridge Ready @ 115200 baud."));
    Serial.println(F("[i] Plug USB into Laptop and launch Chrome Web Simulator!"));
}

void loop()
{
    uint32_t now = millis();

    // 1. Process 40ms stagger countdown
    if (pendingCascade && now >= cascadeTriggerTime)
    {
        pendingCascade = false;

        // Flip physical LEDs: RED -> GREEN
        digitalWrite(PIN_LED_RED, LOW);
        digitalWrite(PIN_LED_GREEN, HIGH);

        // Sound audible double chirp
        soundBuzzerDoubleChirp();

        corridorReleaseTime = now + SIGNAL_GREEN_DURATION;

        // Output formatted single-line JSON string over USB Serial for Chrome
        Serial.print(
            F("{\"event\":\"CORRIDOR_ACTIVE\",\"source\":\"SIG_01\",\"target\":\"SIG_02\",\"vehicle\":\"AMB-"));
        Serial.print(activeVehicleId);
        Serial.print(F("\",\"stagger_delay_ms\":40,\"signal1_state\":\"GREEN\",\"signal2_state\":\"GREEN\",\"status\":"
                       "\"PRE_ARMED\"}\n"));
    }

    // 2. Return to normal municipal red state after timeout
    if (corridorReleaseTime > 0 && now >= corridorReleaseTime)
    {
        corridorReleaseTime = 0;
        digitalWrite(PIN_LED_GREEN, LOW);
        digitalWrite(PIN_LED_RED, HIGH);

        // Stream reset event to dashboard
        Serial.print(F("{\"event\":\"CORRIDOR_RESET\",\"signal1_state\":\"CYCLE\",\"signal2_state\":\"CYCLE\"}\n"));
    }
}
