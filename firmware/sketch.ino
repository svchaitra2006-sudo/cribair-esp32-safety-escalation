/*
 * CribAir - Stage 1: Hardware & Sensor Verification
 * Platform: ESP32 DevKitC V4 (Wokwi Simulation)
 */

#include "DHTesp.h"

// ---------------- Pin Definitions ----------------
constexpr int PIN_DHT          = 19; // DHT22 data pin
constexpr int PIN_GAS_AOUT     = 34; // MQ-2 analog out (ADC1)
constexpr int PIN_POT_CO2      = 35; // Simulated CO2 / stale air (ADC1)
constexpr int PIN_POT_NEIGHBOR = 32; // Simulated neighboring room temp (ADC1)
constexpr int PIN_BTN_ACK      = 4;  // Blue button (active LOW with INPUT_PULLUP)

constexpr int PIN_LED_SAFE     = 25; // Green
constexpr int PIN_LED_WARN     = 26; // Yellow
constexpr int PIN_LED_DANGER   = 27; // Red
constexpr int PIN_BUZZER       = 18; // Passive/active buzzer via tone()

// ---------------- Globals ----------------
DHTesp dht;
unsigned long lastSampleMs = 0;
constexpr unsigned long SAMPLE_INTERVAL_MS = 2000;

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_LED_SAFE, OUTPUT);
  pinMode(PIN_LED_WARN, OUTPUT);
  pinMode(PIN_LED_DANGER, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BTN_ACK, INPUT_PULLUP);

  dht.setup(PIN_DHT, DHTesp::DHT22);

  // Boot test: blink all 3 LEDs once and chirp
  digitalWrite(PIN_LED_SAFE, HIGH);
  digitalWrite(PIN_LED_WARN, HIGH);
  digitalWrite(PIN_LED_DANGER, HIGH);
  tone(PIN_BUZZER, 1200, 150);
  delay(400);
  digitalWrite(PIN_LED_SAFE, LOW);
  digitalWrite(PIN_LED_WARN, LOW);
  digitalWrite(PIN_LED_DANGER, LOW);
  digitalWrite(PIN_LED_SAFE, HIGH);

  Serial.println("===================================================");
  Serial.println("CribAir Stage 1: Sensor Verification Started");
  Serial.println("Adjust DHT22, MQ-2, Knobs, or press ACK (key 'a')");
  Serial.println("===================================================");
}

void loop() {
  // 1. Check ACK button continuously (non-blocking)
  static bool prevBtnState = HIGH;
  bool btnState = digitalRead(PIN_BTN_ACK);

  if (prevBtnState == HIGH && btnState == LOW) {
    Serial.println("[BTN] ACK pressed! (Will cancel SMS->Call timer in Stage 2)");
    digitalWrite(PIN_LED_WARN, HIGH);
    tone(PIN_BUZZER, 1800, 80);
  } else if (prevBtnState == LOW && btnState == HIGH) {
    digitalWrite(PIN_LED_WARN, LOW);
  }
  prevBtnState = btnState;

  // 2. Poll sensors every 2 seconds without blocking loop()
  unsigned long now = millis();
  if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
    lastSampleMs = now;

    TempAndHumidity env = dht.getTempAndHumidity();
    if (isnan(env.temperature) || isnan(env.humidity)) {
      Serial.print("[SENSOR FAULT] DHT22 read failed: ");
      Serial.println(dht.getStatusString());
      return;
    }

    float heatIndexC = dht.computeHeatIndex(env.temperature, env.humidity, false);
    int gasRaw       = analogRead(PIN_GAS_AOUT);
    int co2Raw       = analogRead(PIN_POT_CO2);
    int neighborRaw  = analogRead(PIN_POT_NEIGHBOR);

    int co2Ppm       = map(co2Raw, 0, 4095, 400, 2500);
    float neighborC  = map(neighborRaw, 0, 4095, 160, 450) / 10.0f;

    Serial.printf(
      "[OK] Nursery: %.1f C | RH: %.1f%% | HI: %.1f C | MQ2(raw): %4d | CO2(sim): %4d ppm | Neighbor(sim): %.1f C\n",
      env.temperature, env.humidity, heatIndexC, gasRaw, co2Ppm, neighborC
    );
  }
}