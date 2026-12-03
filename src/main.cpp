/*
  Haunted Ghost (BDI310 final project)

  Wiring (breadboard uses the ESP32 3.3V and GND rails; nothing uses 5V):
  - ESP32 3.3V -> far-right + rail; ESP32 GND -> far-right - rail
  - HC-SR04: Vcc -> + rail, Gnd -> - rail, Trig -> GPIO 13, Echo -> GPIO 14
  - Passive buzzer module: S -> GPIO 2, middle -> + rail, minus -> - rail
  - Common-cathode RGB LED: Red -> GPIO 32, Green -> GPIO 15, Blue -> GPIO 33
    One 220 ohm resistor connects the LED's longest/common leg to the - rail.
  - The camera is attached but is not used by this project.
*/

#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <math.h>

// Keep every hardware pin and game threshold together for easy adjustment.
constexpr uint8_t TRIG_PIN = 13;
constexpr uint8_t ECHO_PIN = 14;
constexpr uint8_t BUZZER_PIN = 2;
constexpr uint8_t RED_LED_PIN = 32;
constexpr uint8_t GREEN_LED_PIN = 15;
constexpr uint8_t BLUE_LED_PIN = 33;

constexpr float MIN_HAND_DISTANCE_CM = 5.0f;
constexpr float MAX_HAND_DISTANCE_CM = 45.0f;
constexpr float MIN_GHOST_DISTANCE_CM = 10.0f;
constexpr float MAX_GHOST_DISTANCE_CM = 40.0f;
constexpr float CLOSE_GAP_CM = 5.0f;
constexpr float CAUGHT_GAP_CM = 2.0f;
constexpr float MAX_GAME_GAP_CM = MAX_HAND_DISTANCE_CM - MIN_GHOST_DISTANCE_CM;
constexpr float SOUND_SPEED_CM_PER_MICROSECOND = 0.0343f;

constexpr unsigned long SENSOR_INTERVAL_MS = 100;
constexpr unsigned long ECHO_TIMEOUT_US = 30000;
constexpr unsigned long INTRO_DURATION_MS = 2000;
constexpr unsigned long CAUGHT_HOLD_MS = 2000;
constexpr unsigned long NO_HAND_RESET_MS = 5000;
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 5000;
constexpr unsigned long WIFI_BLINK_INTERVAL_MS = 300;
constexpr unsigned long BEEP_ON_DURATION_MS = 55;
constexpr unsigned long CLOSE_BEEP_INTERVAL_MS = 100;
constexpr unsigned long FAR_BEEP_INTERVAL_MS = 1000;
constexpr unsigned long CLOSE_BEEP_FREQUENCY_HZ = 1200;
constexpr unsigned long FAR_BEEP_FREQUENCY_HZ = 300;

const char *const WIFI_NAME = "HauntedGhost";
const char *const WIFI_PASSWORD = "ghost1234";

AsyncWebServer server(80);
AsyncWebSocket websocket("/ws");

enum class GamePhase {
  WaitingForHand,
  Intro,
  Playing,
  PostCatch
};

GamePhase phase = GamePhase::WaitingForHand;
float lastGoodHandCm = 0.0f;
float currentGapCm = 0.0f;
float ghostSpotCm = 25.0f;
bool currentReadingValid = false;
bool haveCurrentGap = false;

unsigned long lastSensorReadAt = 0;
unsigned long lastStateSentAt = 0;
unsigned long phaseStartedAt = 0;
unsigned long caughtStartedAt = 0;
unsigned long noHandStartedAt = 0;
unsigned long nextBeepAt = 0;
unsigned long beepStartedAt = 0;
unsigned long nextWifiBlinkAt = 0;
unsigned long nextWifiRetryAt = 0;
bool beepIsOn = false;
bool wifiBlinkIsOn = false;
bool postCatchPromptSent = false;
bool accessPointReady = false;
bool webServerStarted = false;
bool littleFsReady = false;

// Set all three colour channels together so colours are easy to read in the game logic.
void setLed(bool red, bool green, bool blue) {
  digitalWrite(RED_LED_PIN, red ? HIGH : LOW);
  digitalWrite(GREEN_LED_PIN, green ? HIGH : LOW);
  digitalWrite(BLUE_LED_PIN, blue ? HIGH : LOW);
}

void silenceBuzzer() {
  noTone(BUZZER_PIN);
  beepIsOn = false;
}

const char *phaseName() {
  switch (phase) {
    case GamePhase::Intro:
      return "intro";
    case GamePhase::Playing:
      return "playing";
    case GamePhase::PostCatch:
      return "post_catch";
    case GamePhase::WaitingForHand:
    default:
      return "waiting";
  }
}

// Send the latest sensor/game snapshot to one new browser or every open browser.
void sendStateTo(AsyncWebSocketClient *client) {
  char payload[200];
  if (haveCurrentGap) {
    snprintf(payload, sizeof(payload),
             "{\"type\":\"state\",\"phase\":\"%s\",\"valid\":%s,"
             "\"hand\":%.1f,\"gap\":%.1f,\"spot\":%.1f}",
             phaseName(), currentReadingValid ? "true" : "false",
             lastGoodHandCm, currentGapCm, ghostSpotCm);
  } else {
    snprintf(payload, sizeof(payload),
             "{\"type\":\"state\",\"phase\":\"%s\",\"valid\":%s,"
             "\"hand\":%.1f,\"gap\":null,\"spot\":%.1f}",
             phaseName(), currentReadingValid ? "true" : "false",
             lastGoodHandCm, ghostSpotCm);
  }
  if (client != nullptr) {
    client->text(payload);
  } else {
    websocket.textAll(payload);
  }
}

void sendEvent(const char *eventName) {
  char payload[80];
  snprintf(payload, sizeof(payload), "{\"type\":\"event\",\"name\":\"%s\"}",
           eventName);
  websocket.textAll(payload);
}

float chooseGhostSpot() {
  // Select a tenth of a centimetre so the spot can be shared over the socket.
  const long minTenths = static_cast<long>(MIN_GHOST_DISTANCE_CM * 10.0f);
  const long maxTenths = static_cast<long>(MAX_GHOST_DISTANCE_CM * 10.0f);
  return static_cast<float>(random(minTenths, maxTenths)) / 10.0f;
}

// These short tunes use only tone() and noTone(), as required for the buzzer.
void playVictoryTune() {
  const unsigned int notes[] = {523, 659, 784, 1047};
  const unsigned int noteLengths[] = {120, 120, 150, 260};
  for (size_t i = 0; i < 4; ++i) {
    tone(BUZZER_PIN, notes[i]);
    delay(noteLengths[i]);
    noTone(BUZZER_PIN);
    delay(35);
  }
}

void blinkCaughtLed() {
  for (uint8_t blink = 0; blink < 3; ++blink) {
    setLed(true, false, false);
    delay(180);
    setLed(false, false, false);
    delay(180);
  }
}

void playNewGameTune() {
  const unsigned int notes[] = {880, 660, 880};
  const unsigned int noteLengths[] = {100, 100, 180};
  for (size_t i = 0; i < 3; ++i) {
    tone(BUZZER_PIN, notes[i]);
    delay(noteLengths[i]);
    noTone(BUZZER_PIN);
    delay(35);
  }
}

void playTauntBeep() {
  for (uint8_t beep = 0; beep < 3; ++beep) {
    setLed(false, true, false);
    tone(BUZZER_PIN, FAR_BEEP_FREQUENCY_HZ);
    delay(120);
    noTone(BUZZER_PIN);
    setLed(false, false, false);
    delay(90);
  }
}

void resetPlayingState() {
  phase = GamePhase::Playing;
  phaseStartedAt = millis();
  caughtStartedAt = 0;
  haveCurrentGap = false;
  nextBeepAt = phaseStartedAt;
  silenceBuzzer();
  setLed(false, false, false);
}

// Browser commands are small text messages; taunt includes the page's new ghost spot.
void handleSocketMessage(const String &message) {
  if (message.startsWith("taunt:") && phase == GamePhase::Playing) {
    const float requestedSpot = message.substring(6).toFloat();
    if (requestedSpot >= MIN_GHOST_DISTANCE_CM &&
        requestedSpot <= MAX_GHOST_DISTANCE_CM) {
      ghostSpotCm = requestedSpot;
      caughtStartedAt = 0;
      haveCurrentGap = false;
      playTauntBeep();
      nextBeepAt = millis() + FAR_BEEP_INTERVAL_MS;
      sendEvent("taunt");
      sendStateTo(nullptr);
    }
    return;
  }

  if (message == "new_game" && phase == GamePhase::PostCatch) {
    playNewGameTune();
    ghostSpotCm = chooseGhostSpot();
    resetPlayingState();
    sendEvent("playing");
    sendStateTo(nullptr);
  }
}

void onWebSocketEvent(AsyncWebSocket *socket, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data,
                      size_t length) {
  (void)socket;
  if (type == WS_EVT_CONNECT) {
    sendStateTo(client);
    return;
  }

  if (type != WS_EVT_DATA) {
    return;
  }

  AwsFrameInfo *frameInfo = static_cast<AwsFrameInfo *>(arg);
  if (frameInfo->opcode != WS_TEXT || !frameInfo->final ||
      frameInfo->index != 0 || frameInfo->len != length) {
    return;
  }

  String message;
  message.reserve(length);
  for (size_t i = 0; i < length; ++i) {
    message += static_cast<char>(data[i]);
  }
  handleSocketMessage(message);
}

// The HTML, CSS, and JavaScript are uploaded separately into the LittleFS filesystem.
void startWebServer() {
  websocket.onEvent(onWebSocketEvent);
  server.addHandler(&websocket);

  if (littleFsReady) {
    server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
  } else {
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
      request->send(500, "text/plain", "LittleFS could not be mounted.");
    });
  }

  server.begin();
  webServerStarted = true;
  Serial.print("Open the Haunted Ghost page at http://");
  Serial.println(WiFi.softAPIP());
  if (!littleFsReady) {
    Serial.println("ERROR: LittleFS could not be mounted; upload the filesystem image.");
  }
}

bool startAccessPoint() {
  WiFi.mode(WIFI_AP);
  const bool started = WiFi.softAP(WIFI_NAME, WIFI_PASSWORD);
  if (started) {
    accessPointReady = true;
    Serial.println("WiFi access point started.");
    if (!webServerStarted) {
      startWebServer();
    }
    setLed(false, false, false);
    return true;
  }

  accessPointReady = false;
  Serial.println("WiFi access point start failed; retrying in five seconds.");
  nextWifiBlinkAt = millis();
  nextWifiRetryAt = millis() + WIFI_RETRY_INTERVAL_MS;
  return false;
}

// Trigger the ultrasonic module, then convert the echo pulse into centimetres.
float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  const unsigned long echoTime = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  if (echoTime == 0) {
    return -1.0f;
  }
  return (static_cast<float>(echoTime) * SOUND_SPEED_CM_PER_MICROSECOND) / 2.0f;
}

// This state machine moves through waiting, introduction, play, and post-catch.
void readSensorAndUpdateGame(unsigned long now) {
  const float measuredDistance = readDistanceCm();
  currentReadingValid = measuredDistance >= MIN_HAND_DISTANCE_CM &&
                        measuredDistance <= MAX_HAND_DISTANCE_CM;

  if (currentReadingValid) {
    lastGoodHandCm = measuredDistance;
  }

  if (phase == GamePhase::WaitingForHand) {
    if (currentReadingValid) {
      phase = GamePhase::Intro;
      phaseStartedAt = now;
      sendEvent("intro");
    }
    return;
  }

  if (phase == GamePhase::Intro) {
    if (now - phaseStartedAt >= INTRO_DURATION_MS) {
      ghostSpotCm = chooseGhostSpot();
      resetPlayingState();
      sendEvent("playing");
    }
    return;
  }

  if (phase == GamePhase::Playing) {
    if (!currentReadingValid) {
      currentGapCm = 0.0f;
      haveCurrentGap = false;
      caughtStartedAt = 0;
      silenceBuzzer();
      setLed(false, false, false);
      sendStateTo(nullptr);
      return;
    }

    currentGapCm = fabsf(lastGoodHandCm - ghostSpotCm);
    haveCurrentGap = true;
    if (currentGapCm <= CAUGHT_GAP_CM) {
      if (caughtStartedAt == 0) {
        caughtStartedAt = now;
      } else if (now - caughtStartedAt >= CAUGHT_HOLD_MS) {
        silenceBuzzer();
        setLed(false, false, false);
        sendEvent("caught");
        playVictoryTune();
        blinkCaughtLed();
        phase = GamePhase::PostCatch;
        phaseStartedAt = millis();
        noHandStartedAt = 0;
        postCatchPromptSent = false;
        currentReadingValid = false;
        haveCurrentGap = false;
        sendEvent("caught_ready");
        sendStateTo(nullptr);
        return;
      }
    } else {
      caughtStartedAt = 0;
    }

    sendStateTo(nullptr);
    return;
  }

  if (phase == GamePhase::PostCatch) {
    if (currentReadingValid) {
      noHandStartedAt = 0;
      if (!postCatchPromptSent) {
        postCatchPromptSent = true;
        sendEvent("new_game_prompt");
      }
    } else {
      if (noHandStartedAt == 0) {
        noHandStartedAt = now;
      } else if (now - noHandStartedAt >= NO_HAND_RESET_MS) {
        phase = GamePhase::WaitingForHand;
        postCatchPromptSent = false;
        noHandStartedAt = 0;
        sendEvent("game_stops");
      }
    }
    sendStateTo(nullptr);
  }
}

void updatePlayingIndicators(unsigned long now) {
  if (phase != GamePhase::Playing || !currentReadingValid || !haveCurrentGap) {
    return;
  }

  const bool closeToGhost = currentGapCm <= CLOSE_GAP_CM;
  setLed(closeToGhost, false, !closeToGhost);

  const float gapFraction = constrain(currentGapCm / MAX_GAME_GAP_CM, 0.0f, 1.0f);
  const unsigned long beepInterval =
      CLOSE_BEEP_INTERVAL_MS + static_cast<unsigned long>(
          gapFraction * (FAR_BEEP_INTERVAL_MS - CLOSE_BEEP_INTERVAL_MS));
  const unsigned long frequency =
      CLOSE_BEEP_FREQUENCY_HZ - static_cast<unsigned long>(
          gapFraction * (CLOSE_BEEP_FREQUENCY_HZ - FAR_BEEP_FREQUENCY_HZ));

  if (beepIsOn && now - beepStartedAt >= BEEP_ON_DURATION_MS) {
    silenceBuzzer();
  }
  if (!beepIsOn && now >= nextBeepAt) {
    tone(BUZZER_PIN, frequency);
    beepIsOn = true;
    beepStartedAt = now;
    nextBeepAt = now + beepInterval;
  }
}

// A failed access point is shown with a red blink and retried on a timer.
void updateWifiRetry(unsigned long now) {
  if (accessPointReady) {
    return;
  }

  if (now >= nextWifiBlinkAt) {
    wifiBlinkIsOn = !wifiBlinkIsOn;
    setLed(wifiBlinkIsOn, false, false);
    nextWifiBlinkAt = now + WIFI_BLINK_INTERVAL_MS;
  }
  if (now >= nextWifiRetryAt) {
    startAccessPoint();
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  setLed(false, false, false);
  silenceBuzzer();

  randomSeed(esp_random());
  littleFsReady = LittleFS.begin(true);
  if (!littleFsReady) {
    Serial.println("ERROR: LittleFS mount failed.");
  }

  startAccessPoint();
  phaseStartedAt = millis();
}

void loop() {
  const unsigned long now = millis();
  updateWifiRetry(now);

  if (accessPointReady && now - lastSensorReadAt >= SENSOR_INTERVAL_MS) {
    lastSensorReadAt = now;
    readSensorAndUpdateGame(now);
    lastStateSentAt = now;
  }

  if (phase == GamePhase::Playing) {
    updatePlayingIndicators(now);
  } else if (!accessPointReady) {
    silenceBuzzer();
  }

  if (accessPointReady && now - lastStateSentAt >= SENSOR_INTERVAL_MS) {
    sendStateTo(nullptr);
    lastStateSentAt = now;
  }
  websocket.cleanupClients();
}
