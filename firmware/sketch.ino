// CribAir v1.1 - sketch.ino (Full Wokwi Firmware)
/*
 * Closed-Room Infant Air Safety & Autonomous SMS-to-Call Escalation
 * Platform: ESP32 DevKitC V4 (Wokwi Simulation)
 *
 * Simulated / Mocked Interfaces:
 *   - Potentiometer 1 (GPIO35): Stand-in for calibrated NDIR CO2 (e.g., SCD41)
 *   - Potentiometer 2 (GPIO32): Stand-in for adjacent ESP-NOW room node
 *   - Serial Monitor (115200):  Mocked 4G VoLTE modem (UART AT commands)
 */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <cstring>
#include "DHTesp.h"

// ---------------- Pin Definitions ----------------
constexpr int PIN_DHT          = 19; // DHT22 data
constexpr int PIN_GAS_AOUT     = 34; // MQ-2 analog out (ADC1)
constexpr int PIN_POT_CO2      = 35; // Simulated CO2 / stale air (ADC1)
constexpr int PIN_POT_NEIGHBOR = 32; // Simulated adjacent room temp (ADC1)
constexpr int PIN_BTN_ACK      = 4;  // Blue ACK button (active LOW, key 'a')

constexpr int PIN_LED_SAFE     = 25; // Green
constexpr int PIN_LED_WARN     = 26; // Yellow
constexpr int PIN_LED_DANGER   = 27; // Red
constexpr int PIN_BUZZER       = 18; // Buzzer via tone()

// ---------------- OLED Display ----------------
constexpr int SCREEN_WIDTH  = 128;
constexpr int SCREEN_HEIGHT = 64;
constexpr int OLED_RESET    = -1;
constexpr uint8_t OLED_ADDR = 0x3C;

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
bool oledOk = false;

// ---------------- Timing Constants ----------------
constexpr unsigned long SAMPLE_INTERVAL_MS = 2000;  // DHT22 min interval ~2s
constexpr unsigned long RISE_WINDOW_MS     = 10000; // Rate-of-rise check window
constexpr unsigned long DEBOUNCE_MS        = 50;    // Pushbutton debounce
constexpr unsigned long ACK_TIMEOUT_MS     = 12000; // 12s demo (60000ms real deployment)
constexpr int           DANGER_CONFIRM_CNT = 2;     // 2 consecutive danger reads
constexpr int           SAFE_RESET_CNT     = 2;     // 2 consecutive safe reads to reset

// ---------------- Thresholds ----------------
constexpr float NEIGHBOR_SAFE_MAX_C = 30.0f; // Above this, fallback to Exit/Balcony
constexpr float TEMP_RISE_LIMIT_C   = 3.0f;  // +3.0 C within 10s flags rapid rise

// ---------------- Escalation State Machine ----------------
enum AlertState {
  ST_SAFE,
  ST_WARNING,
  ST_SMS_SENT,
  ST_VOICE_CALL,
  ST_ACKNOWLEDGED,
  ST_SENSOR_FAULT
};

AlertState currentState = ST_SAFE;

// ---------------- Globals ----------------
DHTesp dht;

unsigned long lastSampleMs    = 0;
unsigned long lastRiseCheckMs = 0;
unsigned long stateEnteredMs  = 0;
unsigned long lastBlinkMs     = 0;
unsigned long lastBeepMs      = 0;
unsigned long lastDebounceMs  = 0;

bool  lastRawBtn       = HIGH;
bool  stableBtn        = HIGH;
bool  blinkPhase       = false;
bool  tonePhase        = false;
bool  hasTempBaseline  = false;
bool  rapidTempRise    = false;

int   gasBaseline        = 0;
int   fumeThreshold      = 150;
int   gasThreshold       = 300;
int   dhtFailCount       = 0;
int   dangerConfirmCount = 0;
int   safeConfirmCount   = 0;
int   lastCountdownSec   = -1;

float tempWindowStartC = 0.0f;

// Latest telemetry snapshot (shared with OLED & modem logs)
float g_tempC      = 22.0f;
float g_humPct     = 45.0f;
float g_heatIndexC = 21.7f;
int   g_gasRaw     = 0;
int   g_gasDelta   = 0;
int   g_co2Ppm     = 400;
float g_neighborC  = 22.0f;
int   g_riskScore  = 0;

char g_cause[40]    = "NONE";
char g_safeZone[24] = "HALLWAY";
char g_safeFull[36] = "Hallway (22.0C)";

// ---------------- Helpers ----------------
void appendCause(char* buf, size_t maxLen, const char* tag) {
  size_t used = strlen(buf);
  if (used > 0 && used + 1 < maxLen) {
    buf[used++] = '+';
    buf[used] = '\0';
  }
  if (used + 1 < maxLen) {
    strncat(buf, tag, maxLen - used - 1);
  }
}

void setLeds(bool safeOn, bool warnOn, bool dangerOn) {
  digitalWrite(PIN_LED_SAFE,   safeOn   ? HIGH : LOW);
  digitalWrite(PIN_LED_WARN,   warnOn   ? HIGH : LOW);
  digitalWrite(PIN_LED_DANGER, dangerOn ? HIGH : LOW);
}

const char* stateBadge() {
  switch (currentState) {
    case ST_SAFE:         return "SAFE";
    case ST_WARNING:      return "WARN";
    case ST_SMS_SENT:     return "SMS!";
    case ST_VOICE_CALL:   return "CALL!";
    case ST_ACKNOWLEDGED: return "ACK";
    case ST_SENSOR_FAULT: return "FLT!";
    default:              return "UNK";
  }
}

void updateSafeZone() {
  if (g_neighborC < NEIGHBOR_SAFE_MAX_C) {
    snprintf(g_safeZone, sizeof(g_safeZone), "HALLWAY (%.1fC)", g_neighborC);
    snprintf(g_safeFull, sizeof(g_safeFull), "Hallway (%.1fC)", g_neighborC);
  } else {
    snprintf(g_safeZone, sizeof(g_safeZone), "EXIT/BALCONY");
    snprintf(g_safeFull, sizeof(g_safeFull), "Outdoor Exit / Balcony");
  }
}

void printMockSms() {
  Serial.println();
  Serial.println("---------- STAGE 1: ESCALATION (SMS) ----------");
  Serial.println("[MODEM TX] AT+CMGF=1");
  Serial.println("[MODEM RX] OK");
  Serial.println("[MODEM TX] AT+CMGS=\"+91XXXXXXXXXX\"");
  Serial.printf(
    "[SMS BODY] ALERT: CribAir Nursery Risk (%d/100) | Cause: %s | Go to: %s. Press ACK (key 'a') within %lus.\n",
    g_riskScore, g_cause, g_safeFull, ACK_TIMEOUT_MS / 1000UL
  );
  Serial.println("[MODEM RX] +CMGS: 101 / OK");
  Serial.println("-----------------------------------------------");
}

void printMockVoiceCall() {
  Serial.println();
  Serial.println("========= STAGE 2: ESCALATION (CALL) ==========");
  Serial.printf("[TIMEOUT] Unacknowledged after %lus -> Escalating!\n", ACK_TIMEOUT_MS / 1000UL);
  Serial.println("[MODEM TX] ATD+91XXXXXXXXXX;");
  Serial.println("[MODEM RX] OK (RINGING -> CONNECTED)");
  Serial.printf(
    "[AUDIO] DFPlayer clips: \"ALERT - NURSERY - %s - MOVE TO %s\"\n",
    g_cause, g_safeZone
  );
  Serial.println("===============================================");
}

void renderOled() {
  if (!oledOk) return;

  display.clearDisplay();
  display.setTextWrap(false);
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);

  // Header bar (inverted)
  display.fillRect(0, 0, SCREEN_WIDTH, 10, SSD1306_WHITE);
  display.setTextColor(SSD1306_BLACK);
  display.setCursor(2, 1);
  display.print("CRIBAIR");
  display.setCursor(92, 1);
  display.print(stateBadge());
  display.setTextColor(SSD1306_WHITE);

  // Live sensor telemetry
  display.setCursor(0, 13);
  display.printf("T:%.1fC  RH:%.0f%%", g_tempC, g_humPct);

  display.setCursor(0, 23);
  display.printf("HI:%.1fC CO2:%4d", g_heatIndexC, g_co2Ppm);

  display.setCursor(0, 33);
  display.printf("GAS:%+4d  R:%3d/100", g_gasDelta, g_riskScore);

  display.setCursor(0, 43);
  if (currentState == ST_SAFE) {
    display.printf("GO:%s", g_safeZone);
  } else if (currentState == ST_SENSOR_FAULT) {
    display.print("ERR: DHT22 DISCONN");
  } else {
    display.printf("CAUSE:%s", g_cause);
  }

  // Bottom action / status bar
  display.drawFastHLine(0, 53, SCREEN_WIDTH, SSD1306_WHITE);
  display.setCursor(0, 56);
  if (currentState == ST_SMS_SENT) {
    unsigned long elapsed = millis() - stateEnteredMs;
    long remSec = (long)((ACK_TIMEOUT_MS > elapsed) ? ((ACK_TIMEOUT_MS - elapsed + 999) / 1000) : 0);
    display.printf("ACK in %2lds [Key:a]", remSec);
  } else if (currentState == ST_VOICE_CALL) {
    display.print("CALLING GUARDIAN!!");
  } else if (currentState == ST_ACKNOWLEDGED) {
    display.print("ACKED - Clear room");
  } else if (currentState == ST_WARNING) {
    display.printf("SAFE:%s", g_safeZone);
  } else if (currentState == ST_SENSOR_FAULT) {
    display.print("CHECK SENSOR WIRING");
  } else {
    display.print("All zones normal");
  }

  display.display();
}

void handleAckPress() {
  if (currentState == ST_SMS_SENT) {
    noTone(PIN_BUZZER);
    currentState = ST_ACKNOWLEDGED;
    Serial.println("[ACK] Guardian pressed ACK! Voice-call escalation CANCELLED.");
    renderOled();
  } else if (currentState == ST_VOICE_CALL) {
    noTone(PIN_BUZZER);
    currentState = ST_ACKNOWLEDGED;
    Serial.println("[MODEM TX] ATH");
    Serial.println("[ACK] Call ended & acknowledged by guardian. Clear hazard to re-arm.");
    renderOled();
  } else if (currentState == ST_WARNING) {
    tone(PIN_BUZZER, 1600, 60);
    Serial.println("[BTN] ACK pressed during WARNING (no active SMS timer yet).");
  } else {
    tone(PIN_BUZZER, 1800, 60);
    Serial.println("[BTN] ACK test OK.");
  }
}

void pollAckButton(unsigned long now) {
  bool rawBtn = digitalRead(PIN_BTN_ACK);
  if (rawBtn != lastRawBtn) {
    lastDebounceMs = now;
    lastRawBtn = rawBtn;
  }
  if ((now - lastDebounceMs) > DEBOUNCE_MS) {
    if (rawBtn != stableBtn) {
      stableBtn = rawBtn;
      if (stableBtn == LOW) {
        handleAckPress();
      }
    }
  }
}

void updateSensors(unsigned long now) {
  // Read DHT22
  TempAndHumidity env = dht.getTempAndHumidity();
  if (isnan(env.temperature) || isnan(env.humidity)) {
    dhtFailCount++;
    Serial.printf("[SENSOR WARN] DHT22 read failed (%d): %s\n", dhtFailCount, dht.getStatusString());
    if (dhtFailCount >= 2 && currentState != ST_SENSOR_FAULT) {
      currentState = ST_SENSOR_FAULT;
      noTone(PIN_BUZZER);
      tone(PIN_BUZZER, 900, 200);
      Serial.println("[FAULT] DHT22 offline! Cannot mark room SAFE.");
    }
    renderOled();
    return;
  }

  dhtFailCount = 0;
  if (currentState == ST_SENSOR_FAULT) {
    currentState = ST_SAFE;
    Serial.println("[RECOVERED] DHT22 back online.");
  }

  g_tempC      = env.temperature;
  g_humPct     = env.humidity;
  g_heatIndexC = dht.computeHeatIndex(g_tempC, g_humPct, false);

  // Rolling 10-second temperature rate-of-rise check
  if (!hasTempBaseline) {
    tempWindowStartC = g_tempC;
    lastRiseCheckMs  = now;
    hasTempBaseline  = true;
  } else if (now - lastRiseCheckMs >= RISE_WINDOW_MS) {
    float deltaT = g_tempC - tempWindowStartC;
    rapidTempRise    = (deltaT >= TEMP_RISE_LIMIT_C);
    tempWindowStartC = g_tempC;
    lastRiseCheckMs  = now;
  } else {
    if ((g_tempC - tempWindowStartC) >= TEMP_RISE_LIMIT_C) {
      rapidTempRise = true;
    }
  }

  // Read MQ-2 (delta vs boot baseline) & potentiometers (12-bit ADC: 0..4095)
  g_gasRaw   = analogRead(PIN_GAS_AOUT);
  g_gasDelta = g_gasRaw - gasBaseline;
  if (g_gasDelta < 0) g_gasDelta = 0;

  int co2Raw      = analogRead(PIN_POT_CO2);
  int neighborRaw = analogRead(PIN_POT_NEIGHBOR);

  g_co2Ppm    = map(co2Raw, 0, 4095, 400, 2500);
  g_neighborC = map(neighborRaw, 0, 4095, 180, 420) / 10.0f;

  updateSafeZone();

  // ---------------- Composite Risk Scoring (0..100) ----------------
  int score = 0;
  bool critical = false;
  g_cause[0] = '\0';

  // 1. Heat / Thermal stress
  if (g_heatIndexC >= 38.0f || g_tempC >= 36.0f) {
    score += 35;
    critical = true;
    appendCause(g_cause, sizeof(g_cause), "HEAT");
  } else if (g_heatIndexC >= 31.0f || g_tempC >= 30.0f) {
    score += 18;
    appendCause(g_cause, sizeof(g_cause), "WARM");
  }

  if (rapidTempRise) {
    score += 25;
    appendCause(g_cause, sizeof(g_cause), "RISE");
  }

  // 2. Humidity (stuffy dampness or overly dry air)
  if (g_humPct >= 75.0f || g_humPct <= 20.0f) {
    score += 15;
    appendCause(g_cause, sizeof(g_cause), "RH");
  } else if (g_humPct >= 65.0f || g_humPct <= 28.0f) {
    score += 8;
    appendCause(g_cause, sizeof(g_cause), "RH!");
  }

  // 3. Stale air / CO2 buildup (simulated)
  if (g_co2Ppm >= 1800) {
    score += 40;
    critical = true;
    appendCause(g_cause, sizeof(g_cause), "CO2");
  } else if (g_co2Ppm >= 1200) {
    score += 22;
    appendCause(g_cause, sizeof(g_cause), "STALE");
  } else if (g_co2Ppm >= 1000) {
    score += 10;
    appendCause(g_cause, sizeof(g_cause), "VENT");
  }

  // 4. Smoke / LPG / Gas (adaptive to boot baseline & ADC headroom)
  if (g_gasDelta >= gasThreshold) {
    score += 50;
    critical = true;
    appendCause(g_cause, sizeof(g_cause), "GAS");
  } else if (g_gasDelta >= fumeThreshold) {
    score += 25;
    appendCause(g_cause, sizeof(g_cause), "FUME");
  }

  if (score > 100) score = 100;
  if (g_cause[0] == '\0') {
    snprintf(g_cause, sizeof(g_cause), "NONE");
  }
  g_riskScore = score;

  bool isDanger  = (g_riskScore >= 50) || critical;
  bool isWarning = (!isDanger) && (g_riskScore >= 22);

  // ---------------- State Transitions ----------------
  if (isDanger) {
    safeConfirmCount = 0;
    dangerConfirmCount++;

    if (currentState == ST_SAFE || currentState == ST_WARNING) {
      if (dangerConfirmCount >= DANGER_CONFIRM_CNT) {
        currentState     = ST_SMS_SENT;
        stateEnteredMs   = now;
        lastCountdownSec = -1;
        printMockSms();
      } else {
        Serial.printf("[CHECK] Danger condition (%d/%d) - confirming...\n",
                      dangerConfirmCount, DANGER_CONFIRM_CNT);
      }
    }
  } else if (isWarning) {
    dangerConfirmCount = 0;
    safeConfirmCount   = 0;

    if (currentState == ST_SAFE) {
      currentState = ST_WARNING;
      tone(PIN_BUZZER, 1100, 120);
      Serial.printf("[WARN] Risk %d/100 (%s). Monitor airflow.\n", g_riskScore, g_cause);
    }
  } else {
    // Environment looks SAFE
    dangerConfirmCount = 0;
    safeConfirmCount++;

    if (currentState == ST_WARNING && safeConfirmCount >= SAFE_RESET_CNT) {
      currentState = ST_SAFE;
      noTone(PIN_BUZZER);
      Serial.println("[SAFE] Room returned to normal.");
    } else if ((currentState == ST_SMS_SENT || currentState == ST_VOICE_CALL || currentState == ST_ACKNOWLEDGED)
               && safeConfirmCount >= SAFE_RESET_CNT) {
      currentState = ST_SAFE;
      noTone(PIN_BUZZER);
      Serial.println("[RESOLVED] Hazard cleared. CribAir re-armed to SAFE.");
    }
  }

  // Compact single-line telemetry output
  Serial.printf(
    "[%s] T:%.1f RH:%.0f%% HI:%.1f CO2:%d G:%d(+%d) R:%d %s -> %s\n",
    stateBadge(), g_tempC, g_humPct, g_heatIndexC, g_co2Ppm,
    g_gasRaw, g_gasDelta, g_riskScore, g_cause, g_safeZone
  );

  renderOled();
}

void updateEscalationTimer(unsigned long now) {
  if (currentState != ST_SMS_SENT) return;

  unsigned long elapsed = now - stateEnteredMs;
  if (elapsed >= ACK_TIMEOUT_MS) {
    currentState = ST_VOICE_CALL;
    printMockVoiceCall();
    renderOled();
    return;
  }

  int remSec = (int)((ACK_TIMEOUT_MS - elapsed + 999) / 1000);
  if (remSec != lastCountdownSec) {
    lastCountdownSec = remSec;
    Serial.printf("[TIMER] Waiting for ACK... %2ds remaining (press blue button / key 'a')\n", remSec);
    renderOled();
  }
}

void updateIndicators(unsigned long now) {
  switch (currentState) {
    case ST_SAFE:
      setLeds(true, false, false);
      break;

    case ST_WARNING:
      setLeds(false, true, false);
      break;

    case ST_SMS_SENT:
      if (now - lastBlinkMs >= 400) {
        lastBlinkMs = now;
        blinkPhase = !blinkPhase;
        setLeds(false, blinkPhase, !blinkPhase);
      }
      if (now - lastBeepMs >= 2000) {
        lastBeepMs = now;
        tone(PIN_BUZZER, 1400, 120);
      }
      break;

    case ST_VOICE_CALL:
      setLeds(false, false, true);
      if (now - lastBeepMs >= 300) {
        lastBeepMs = now;
        tonePhase = !tonePhase;
        tone(PIN_BUZZER, tonePhase ? 1320 : 880, 260);
      }
      break;

    case ST_ACKNOWLEDGED:
      if (now - lastBlinkMs >= 1000) {
        lastBlinkMs = now;
        blinkPhase = !blinkPhase;
        setLeds(blinkPhase, !blinkPhase, false);
      }
      break;

    case ST_SENSOR_FAULT:
      if (now - lastBlinkMs >= 250) {
        lastBlinkMs = now;
        blinkPhase = !blinkPhase;
        setLeds(false, blinkPhase, false);
      }
      break;
  }
}

// ---------------- Arduino Entry Points ----------------
void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_LED_SAFE, OUTPUT);
  pinMode(PIN_LED_WARN, OUTPUT);
  pinMode(PIN_LED_DANGER, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BTN_ACK, INPUT_PULLUP);

  // Initialize I2C + SSD1306 OLED
  Wire.begin(21, 22);
  oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (!oledOk) {
    Serial.println("[OLED FAULT] SSD1306 not found at 0x3C - running headless.");
  }

  // Initialize DHT22
  dht.setup(PIN_DHT, DHTesp::DHT22);

  // Calibrate MQ-2 baseline (average 8 quick samples) and scale thresholds to ADC headroom
  long sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(PIN_GAS_AOUT);
    delay(25);
  }
  gasBaseline   = (int)(sum / 8);
  int headroom  = max(100, 4095 - gasBaseline);
  fumeThreshold = constrain(headroom / 4, 100, 350);
  gasThreshold  = constrain(headroom / 2, 200, 700);

  // Boot LED + buzzer test
  setLeds(true, true, true);
  tone(PIN_BUZZER, 1200, 120);
  delay(350);
  setLeds(true, false, false);

  Serial.println("===================================================");
  Serial.println("CribAir v1.1 - Infant Air Safety & Escalation Ready");
  Serial.printf("MQ-2 baseline: %d | FUME: +%d | GAS: +%d | ACK timeout: %lus\n",
                gasBaseline, fumeThreshold, gasThreshold, ACK_TIMEOUT_MS / 1000UL);
  Serial.println("Tip: Set CO2 knob LEFT (~400ppm) & Neighbor ~22C");
  Serial.println("===================================================");

  // Force immediate first sample
  lastSampleMs = millis() - SAMPLE_INTERVAL_MS;
}

void loop() {
  unsigned long now = millis();

  pollAckButton(now);         // Always instant, non-blocking
  updateEscalationTimer(now); // Checks SMS -> Call timeout
  updateIndicators(now);      // Drives LEDs & buzzer patterns

  if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {
    lastSampleMs = now;
    updateSensors(now);
  }
}