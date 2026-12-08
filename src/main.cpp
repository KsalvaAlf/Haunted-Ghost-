/*
  Haunted Ghost (BDI310 final project)

  Wiring (breadboard uses the ESP32 3.3V and GND rails; nothing uses 5V):
  - ESP32 3.3V -> far-right + rail; ESP32 GND -> far-right - rail
  - HC-SR04: Vcc -> + rail, Gnd -> - rail, Trig -> GPIO 13, Echo -> GPIO 14
  - AM312 motion sensor: VCC -> + rail, GND -> - rail, OUT -> GPIO 33
  - 2-leg buzzer (no module, no middle pin): + leg -> GPIO 27, other leg -> - rail.
    GPIO 27 drives the buzzer directly. On the Freenove WROVER board, GPIO 27 is
    also the camera's SIOC line; the camera is never initialized, so it stays idle.
  - Common-cathode RGB LED: Red -> GPIO 32, Green -> GPIO 12, Blue -> GPIO 15
    One 220 ohm resistor connects the LED's longest/common leg to the - rail.
  - The camera is attached but is not used by this project; nothing initializes it.

  Game flow:
  - The game starts on a new motion trigger: the motion pin goes LOW to HIGH and
    stays HIGH for 1000 ms. Shorter pulses are noise (fan, WiFi) and are ignored.
    Motion that never stopped does not start a game. All motion in the first
    10 s after power-on is ignored while the sensor warms up.
  - When the intro starts, the LED flashes blue, red, green once ("ghost woke up").
  - During the hunt, the game stops when there is no valid hand for 8 s, even
    if the motion sensor still sees somebody.
  - In the intro and after a catch, the game stops when the motion sensor
    confirms that nobody is there (LOW for 5 s).
  - After a stop there is a 5 s cooldown. Only a motion trigger that starts
    after the cooldown can start a new game.
  - One value, handValid, decides the buzzer, the LED and the page. A hand is
    valid when it is in range and is not a still object (a reading that stays
    within 1 cm for 3 s is a still object, not a hand).
*/

#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <math.h>
#include <esp_arduino_version.h>

// Keep every hardware pin and game threshold together for easy adjustment.
constexpr uint8_t TRIG_PIN = 13;
constexpr uint8_t ECHO_PIN = 14;
constexpr uint8_t MOTION_PIN = 33;
constexpr uint8_t BUZZER_PIN = 27;
constexpr uint8_t RED_LED_PIN = 32;
constexpr uint8_t GREEN_LED_PIN = 12;
constexpr uint8_t BLUE_LED_PIN = 15;

constexpr float MIN_HAND_DISTANCE_CM = 5.0f;
constexpr float MAX_HAND_DISTANCE_CM = 45.0f;
constexpr float MIN_GHOST_DISTANCE_CM = 10.0f;
constexpr float MAX_GHOST_DISTANCE_CM = 40.0f;
constexpr float CLOSE_GAP_CM = 5.0f;
constexpr float CAUGHT_GAP_CM = 2.0f;
constexpr float MAX_GAME_GAP_CM = MAX_HAND_DISTANCE_CM - MIN_GHOST_DISTANCE_CM;
constexpr float SOUND_SPEED_CM_PER_MICROSECOND = 0.0343f;

// The hand counts as gone only after this many bad distance readings in a row.
constexpr uint8_t BAD_READINGS_BEFORE_HAND_GONE = 3;

constexpr unsigned long SENSOR_INTERVAL_MS = 100;
constexpr unsigned long STATUS_INTERVAL_MS = 200;
constexpr unsigned long SERIAL_STATUS_INTERVAL_MS = 500;
constexpr unsigned long ECHO_TIMEOUT_US = 30000;
constexpr size_t SERIAL_TX_BUFFER_BYTES = 1024;
constexpr int SERIAL_STATUS_LINE_BYTES = 128;
constexpr unsigned long INTRO_DURATION_MS = 2000;
constexpr unsigned long CAUGHT_HOLD_MS = 2000;
// A real person keeps the AM312 HIGH for about 2 s; fan or WiFi noise is short.
constexpr unsigned long MOTION_MIN_HIGH_MS = 1000;
constexpr unsigned long MOTION_WARMUP_MS = 10000;
constexpr unsigned long WAKE_LED_STEP_MS = 200;
constexpr unsigned long TAUNT_SCREEN_MS = 2000;
constexpr unsigned long NOBODY_CONFIRM_LOW_MS = 5000;
constexpr unsigned long NO_HAND_STOP_MS = 8000;
constexpr unsigned long STOP_COOLDOWN_MS = 5000;
constexpr unsigned long STILL_OBJECT_MS = 3000;
constexpr float STILL_OBJECT_RANGE_CM = 1.0f;
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 5000;
constexpr unsigned long WIFI_BLINK_INTERVAL_MS = 300;
constexpr unsigned long STARTUP_TEST_STEP_MS = 300;
constexpr unsigned long STARTUP_BEEP_FREQUENCY_HZ = 1000;
constexpr uint8_t BUZZER_LEDC_CHANNEL = 0;
constexpr uint8_t BUZZER_LEDC_RESOLUTION_BITS = 10;
constexpr unsigned long BUZZER_TEST_A_MS = 500;
constexpr unsigned long BUZZER_TEST_B_MS = 500;
constexpr unsigned long BUZZER_TEST_B_HALF_PERIOD_US = 500;  // 1000 Hz square wave
constexpr unsigned long BEEP_ON_DURATION_MS = 55;
constexpr unsigned long CLOSE_BEEP_INTERVAL_MS = 100;
constexpr unsigned long FAR_BEEP_INTERVAL_MS = 1000;
constexpr unsigned long CLOSE_BEEP_FREQUENCY_HZ = 1200;
constexpr unsigned long FAR_BEEP_FREQUENCY_HZ = 300;
constexpr unsigned long TUNE_NOTE_GAP_MS = 35;
constexpr unsigned long TAUNT_NOTE_GAP_MS = 90;
constexpr unsigned long CAUGHT_LED_STEP_MS = 180;

const char *const WIFI_NAME = "HauntedGhost";
const char *const WIFI_PASSWORD = "ghost1234";

const unsigned int VICTORY_NOTES[] = {523, 659, 784, 1047};
const unsigned int VICTORY_NOTE_LENGTHS_MS[] = {120, 120, 150, 260};
const unsigned int NEW_GAME_NOTES[] = {880, 660, 880};
const unsigned int NEW_GAME_NOTE_LENGTHS_MS[] = {100, 100, 180};
const unsigned int TAUNT_NOTES[] = {300, 300, 300};
const unsigned int TAUNT_NOTE_LENGTHS_MS[] = {120, 120, 120};

AsyncWebServer server(80);
AsyncWebSocket websocket("/ws");

enum class GamePhase {
  WaitingForPlayer,
  Intro,
  Playing,
  PostCatch
};

enum class SoundSequence {
  None,
  Victory,
  NewGame,
  Taunt
};

GamePhase phase = GamePhase::WaitingForPlayer;
SoundSequence soundSequence = SoundSequence::None;
float lastGoodHandCm = 0.0f;
float lastRawDistanceCm = -1.0f;
float currentGapCm = 0.0f;
float ghostSpotCm = 25.0f;
// The ONE hand value. Change it only through setHandValid().
bool handValid = false;
bool haveCurrentGap = false;
bool haveDistanceReading = false;
uint8_t badReadingsInARow = 0;
// Still-object rule: where the reading settled and since when.
float stillAnchorCm = -100.0f;
unsigned long stillSinceAt = 0;
unsigned long lastValidHandAt = 0;
// After a stop, a new game needs a motion trigger that starts at or after this time.
// At power-on this is the end of the sensor warm-up, so warm-up motion never counts.
unsigned long cooldownEndsAt = 0;
bool cooldownEndPending = false;
unsigned long motionWarmupEndsAt = 0;
bool warmupEndPending = true;
// "Ghost woke up" LED effect at the start of the intro: blue, red, green.
bool wakeLedIsActive = false;
uint8_t wakeLedStep = 0;
unsigned long nextWakeLedStepAt = 0;
// While this time is ahead, the page shows the "ghost moved" screen.
unsigned long tauntScreenEndsAt = 0;

// Motion sensor state: the raw pin level and the filtered "somebody is here" result.
bool motionPinWasHigh = false;
unsigned long motionPinChangedAt = 0;
bool personPresent = false;

unsigned long lastSensorReadAt = 0;
unsigned long lastStateSentAt = 0;
unsigned long lastSerialStatusAt = 0;
unsigned long phaseStartedAt = 0;
unsigned long caughtStartedAt = 0;
unsigned long nextBeepAt = 0;
unsigned long beepStartedAt = 0;
unsigned long nextWifiBlinkAt = 0;
unsigned long nextWifiRetryAt = 0;
unsigned long soundStepAt = 0;
unsigned long nextCaughtLedStepAt = 0;
size_t soundNoteIndex = 0;
uint8_t caughtBlinksCompleted = 0;
bool beepIsOn = false;
bool wifiBlinkIsOn = false;
bool soundNoteIsOn = false;
bool caughtBlinkIsActive = false;
bool caughtLedIsOn = false;
bool postCatchPromptSent = false;
bool accessPointReady = false;
bool webServerStarted = false;
bool littleFsReady = false;
volatile bool pendingTauntCommand = false;
volatile bool pendingNewGameCommand = false;
volatile float pendingTauntSpotCm = 0.0f;

// Set all three colour channels together so colours are easy to read in the game logic.
void setLed(bool red, bool green, bool blue) {
  digitalWrite(RED_LED_PIN, red ? HIGH : LOW);
  digitalWrite(GREEN_LED_PIN, green ? HIGH : LOW);
  digitalWrite(BLUE_LED_PIN, blue ? HIGH : LOW);
}

// Buzzer driver. The installed core is Arduino-ESP32 2.0.17. Its tone()/noTone()
// touch the LEDC hardware before it is set up ("LEDC is not initialized"), so the
// buzzer uses the LEDC API of the core directly: set up once, then only change
// the frequency or the duty. Start and stop do nothing if the state is already right.
bool buzzerReady = false;
bool buzzerSounding = false;
unsigned int buzzerFrequencyHz = 0;

void buzzerBegin() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  buzzerReady = ledcAttach(BUZZER_PIN, STARTUP_BEEP_FREQUENCY_HZ,
                           BUZZER_LEDC_RESOLUTION_BITS);
  if (buzzerReady) {
    ledcWrite(BUZZER_PIN, 0);
  }
#else
  buzzerReady = ledcSetup(BUZZER_LEDC_CHANNEL, STARTUP_BEEP_FREQUENCY_HZ,
                          BUZZER_LEDC_RESOLUTION_BITS) != 0;
  if (buzzerReady) {
    ledcAttachPin(BUZZER_PIN, BUZZER_LEDC_CHANNEL);
    ledcWrite(BUZZER_LEDC_CHANNEL, 0);
  }
#endif
  if (!buzzerReady) {
    Serial.println("ERROR: buzzer LEDC setup failed.");
  }
}

void buzzerStart(unsigned int frequencyHz) {
  if (!buzzerReady || frequencyHz == 0) {
    return;
  }
  if (buzzerSounding && frequencyHz == buzzerFrequencyHz) {
    return;
  }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWriteTone(BUZZER_PIN, frequencyHz);
#else
  ledcWriteTone(BUZZER_LEDC_CHANNEL, frequencyHz);
#endif
  buzzerSounding = true;
  buzzerFrequencyHz = frequencyHz;
}

void buzzerStop() {
  if (!buzzerReady || !buzzerSounding) {
    return;
  }
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(BUZZER_PIN, 0);
#else
  ledcWrite(BUZZER_LEDC_CHANNEL, 0);
#endif
  buzzerSounding = false;
  buzzerFrequencyHz = 0;
}

void silenceBuzzer() {
  buzzerStop();
  beepIsOn = false;
}

const char *phaseName(GamePhase value) {
  switch (value) {
    case GamePhase::Intro:
      return "intro";
    case GamePhase::Playing:
      return "playing";
    case GamePhase::PostCatch:
      return "post_catch";
    case GamePhase::WaitingForPlayer:
    default:
      return "waiting";
  }
}

const char *soundName(SoundSequence value) {
  switch (value) {
    case SoundSequence::Victory:
      return "victory";
    case SoundSequence::NewGame:
      return "new game";
    case SoundSequence::Taunt:
      return "taunt";
    case SoundSequence::None:
    default:
      return "none";
  }
}

// Every phase change goes through here so that each one is printed to Serial.
void setPhase(GamePhase newPhase, unsigned long now) {
  if (newPhase != phase) {
    Serial.print("Phase: ");
    Serial.print(phaseName(phase));
    Serial.print(" -> ");
    Serial.println(phaseName(newPhase));
  }
  phase = newPhase;
  phaseStartedAt = now;
}

// Every change of the one hand value goes through here and is printed to Serial.
void setHandValid(bool valid, const char *reason) {
  if (valid == handValid) {
    return;
  }
  handValid = valid;
  Serial.print("Hand valid: ");
  Serial.print(valid ? "yes" : "no");
  Serial.print(" (");
  Serial.print(reason);
  Serial.println(")");
}

// Send the latest sensor/game snapshot to one new browser or every open browser.
void sendStateTo(AsyncWebSocketClient *client) {
  char payload[220];
  // The page shows the "ghost moved" screen only while the board says so.
  const char *moved = (phase == GamePhase::Playing &&
                       static_cast<long>(tauntScreenEndsAt - millis()) > 0)
                          ? "true" : "false";
  if (haveCurrentGap) {
    snprintf(payload, sizeof(payload),
             "{\"type\":\"state\",\"phase\":\"%s\",\"valid\":%s,"
             "\"hand\":%.1f,\"gap\":%.1f,\"spot\":%.1f,\"moved\":%s}",
             phaseName(phase), handValid ? "true" : "false",
             lastGoodHandCm, currentGapCm, ghostSpotCm, moved);
  } else {
    snprintf(payload, sizeof(payload),
             "{\"type\":\"state\",\"phase\":\"%s\",\"valid\":%s,"
             "\"hand\":%.1f,\"gap\":null,\"spot\":%.1f,\"moved\":%s}",
             phaseName(phase), handValid ? "true" : "false",
             lastGoodHandCm, ghostSpotCm, moved);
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

// Start a tune without waiting, so the status heartbeat can keep running.
void beginSoundSequence(SoundSequence sequence) {
  silenceBuzzer();
  soundSequence = sequence;
  soundNoteIndex = 0;
  soundNoteIsOn = false;
  soundStepAt = millis();
  Serial.print("Tune start: ");
  Serial.println(soundName(sequence));
  if (sequence == SoundSequence::Taunt) {
    setLed(false, true, false);
  }
}

void serviceSoundSequence(unsigned long now) {
  const unsigned int *notes = nullptr;
  const unsigned int *noteLengths = nullptr;
  size_t noteCount = 0;
  unsigned long noteGap = TUNE_NOTE_GAP_MS;

  switch (soundSequence) {
    case SoundSequence::Victory:
      notes = VICTORY_NOTES;
      noteLengths = VICTORY_NOTE_LENGTHS_MS;
      noteCount = sizeof(VICTORY_NOTES) / sizeof(VICTORY_NOTES[0]);
      break;
    case SoundSequence::NewGame:
      notes = NEW_GAME_NOTES;
      noteLengths = NEW_GAME_NOTE_LENGTHS_MS;
      noteCount = sizeof(NEW_GAME_NOTES) / sizeof(NEW_GAME_NOTES[0]);
      break;
    case SoundSequence::Taunt:
      notes = TAUNT_NOTES;
      noteLengths = TAUNT_NOTE_LENGTHS_MS;
      noteCount = sizeof(TAUNT_NOTES) / sizeof(TAUNT_NOTES[0]);
      noteGap = TAUNT_NOTE_GAP_MS;
      setLed(false, true, false);
      break;
    case SoundSequence::None:
      return;
  }

  if (soundNoteIsOn) {
    if (now >= soundStepAt) {
      buzzerStop();
      soundNoteIsOn = false;
      soundStepAt = now + noteGap;
    }
    return;
  }

  if (now < soundStepAt) {
    return;
  }
  if (soundNoteIndex >= noteCount) {
    soundSequence = SoundSequence::None;
    return;
  }

  buzzerStart(notes[soundNoteIndex]);
  soundStepAt = now + noteLengths[soundNoteIndex];
  ++soundNoteIndex;
  soundNoteIsOn = true;
}

// Blink the red LED over several loop turns instead of pausing the whole program.
void startCaughtLedBlink() {
  caughtBlinkIsActive = true;
  caughtLedIsOn = true;
  caughtBlinksCompleted = 0;
  nextCaughtLedStepAt = millis() + CAUGHT_LED_STEP_MS;
  setLed(true, false, false);
}

void serviceCaughtLedBlink(unsigned long now) {
  if (!caughtBlinkIsActive || now < nextCaughtLedStepAt) {
    return;
  }

  caughtLedIsOn = !caughtLedIsOn;
  setLed(caughtLedIsOn, false, false);
  if (!caughtLedIsOn) {
    ++caughtBlinksCompleted;
    if (caughtBlinksCompleted >= 3) {
      caughtBlinkIsActive = false;
      return;
    }
  }
  nextCaughtLedStepAt = now + CAUGHT_LED_STEP_MS;
}

// "Ghost woke up": blue, red, green once, 200 ms each, without pausing the loop.
void startWakeLed(unsigned long now) {
  wakeLedIsActive = true;
  wakeLedStep = 0;
  nextWakeLedStepAt = now;
}

void serviceWakeLed(unsigned long now) {
  if (!wakeLedIsActive || now < nextWakeLedStepAt) {
    return;
  }
  switch (wakeLedStep) {
    case 0: setLed(false, false, true); break;  // blue
    case 1: setLed(true, false, false); break;  // red
    case 2: setLed(false, true, false); break;  // green
    default:
      setLed(false, false, false);
      wakeLedIsActive = false;
      return;
  }
  ++wakeLedStep;
  nextWakeLedStepAt = now + WAKE_LED_STEP_MS;
}

void resetPlayingState() {
  wakeLedIsActive = false;
  setPhase(GamePhase::Playing, millis());
  caughtStartedAt = 0;
  haveCurrentGap = false;
  nextBeepAt = phaseStartedAt;
  // The 8 s no-hand timer starts with the round.
  lastValidHandAt = phaseStartedAt;
  silenceBuzzer();
  setLed(false, false, false);
}

// Return to the waiting phase with the buzzer quiet and the LED off, then
// start the cooldown before a new motion trigger can start another game.
void stopGame(unsigned long now, const char *reason) {
  Serial.print("Game stopped: ");
  Serial.print(reason);
  Serial.print(". Cooldown ");
  Serial.print(STOP_COOLDOWN_MS / 1000);
  Serial.println(" s.");
  cooldownEndsAt = now + STOP_COOLDOWN_MS;
  cooldownEndPending = true;
  wakeLedIsActive = false;
  tauntScreenEndsAt = 0;
  setPhase(GamePhase::WaitingForPlayer, now);
  soundSequence = SoundSequence::None;
  soundNoteIsOn = false;
  caughtBlinkIsActive = false;
  caughtStartedAt = 0;
  postCatchPromptSent = false;
  haveCurrentGap = false;
  silenceBuzzer();
  setLed(false, false, false);
  sendEvent("game_stops");
}

// Browser commands are small text messages; taunt includes the page's new ghost spot.
void handleSocketMessage(const String &message) {
  if (message.startsWith("taunt:")) {
    const float requestedSpot = message.substring(6).toFloat();
    if (requestedSpot >= MIN_GHOST_DISTANCE_CM &&
        requestedSpot <= MAX_GHOST_DISTANCE_CM) {
      pendingTauntSpotCm = requestedSpot;
      pendingTauntCommand = true;
    }
    return;
  }

  if (message == "new_game") {
    pendingNewGameCommand = true;
  }
}

// Handle browser requests in loop(), not inside the networking callback.
void servicePendingCommands() {
  if (soundSequence != SoundSequence::None) {
    return;
  }

  if (pendingTauntCommand) {
    const float requestedSpot = pendingTauntSpotCm;
    pendingTauntCommand = false;
    if (phase == GamePhase::Playing &&
        requestedSpot >= MIN_GHOST_DISTANCE_CM &&
        requestedSpot <= MAX_GHOST_DISTANCE_CM) {
      ghostSpotCm = requestedSpot;
      caughtStartedAt = 0;
      haveCurrentGap = false;
      silenceBuzzer();
      beginSoundSequence(SoundSequence::Taunt);
      tauntScreenEndsAt = millis() + TAUNT_SCREEN_MS;
      nextBeepAt = millis() + FAR_BEEP_INTERVAL_MS;
      sendEvent("taunt");
      sendStateTo(nullptr);
    }
  }

  if (pendingNewGameCommand) {
    pendingNewGameCommand = false;
    if (phase == GamePhase::PostCatch) {
      ghostSpotCm = chooseGhostSpot();
      resetPlayingState();
      beginSoundSequence(SoundSequence::NewGame);
      sendEvent("playing");
      sendStateTo(nullptr);
    }
  }
}

void onWebSocketEvent(AsyncWebSocket *socket, AsyncWebSocketClient *client,
                      AwsEventType type, void *arg, uint8_t *data,
                      size_t length) {
  (void)socket;
  if (type == WS_EVT_CONNECT) {
    Serial.println("WS client connected");
    sendStateTo(client);
    return;
  }

  if (type == WS_EVT_DISCONNECT) {
    Serial.println("WS client disconnected");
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

// Buzzer test without LEDC: it must run before buzzerBegin() gives the pin to LEDC.
// Test A holds the pin HIGH (an active buzzer beeps, a passive one only clicks).
// Test B makes a 1000 Hz square wave by hand (a passive buzzer beeps).
void runBuzzerHardwareTest() {
  Serial.println("Buzzer test A");
  digitalWrite(BUZZER_PIN, HIGH);
  delay(BUZZER_TEST_A_MS);
  digitalWrite(BUZZER_PIN, LOW);

  Serial.println("Buzzer test B");
  const unsigned long startedAt = millis();
  while (millis() - startedAt < BUZZER_TEST_B_MS) {
    digitalWrite(BUZZER_PIN, HIGH);
    delayMicroseconds(BUZZER_TEST_B_HALF_PERIOD_US);
    digitalWrite(BUZZER_PIN, LOW);
    delayMicroseconds(BUZZER_TEST_B_HALF_PERIOD_US);
  }
}

// Startup test: one beep, then red, green and blue, so every output can be checked.
void runStartupTest() {
  Serial.println("Startup test: beep, then red, green, blue.");
  Serial.print("Beep start: startup test, ");
  Serial.print(STARTUP_BEEP_FREQUENCY_HZ);
  Serial.println(" Hz");
  buzzerStart(STARTUP_BEEP_FREQUENCY_HZ);
  delay(STARTUP_TEST_STEP_MS);
  buzzerStop();

  setLed(true, false, false);
  delay(STARTUP_TEST_STEP_MS);
  setLed(false, true, false);
  delay(STARTUP_TEST_STEP_MS);
  setLed(false, false, true);
  delay(STARTUP_TEST_STEP_MS);
  setLed(false, false, false);
  Serial.println("Startup test complete.");
}

// AM312 filter: motion counts after 1000 ms of continuous HIGH that started after
// the 10 s warm-up; nobody counts after 5 s of LOW.
void updateMotionSensor(unsigned long now) {
  const bool pinIsHigh = digitalRead(MOTION_PIN) == HIGH;
  const bool warmedUp = now >= motionWarmupEndsAt;
  if (pinIsHigh != motionPinWasHigh) {
    // A HIGH pulse that ends before 1000 ms is noise, not a person.
    const unsigned long pulseMs = now - motionPinChangedAt;
    if (!pinIsHigh && warmedUp && pulseMs < MOTION_MIN_HIGH_MS) {
      Serial.print("motion ignored (too short: ");
      Serial.print(pulseMs);
      Serial.println(" ms)");
    }
    motionPinWasHigh = pinIsHigh;
    motionPinChangedAt = now;
  }

  const unsigned long timeAtThisLevel = now - motionPinChangedAt;
  if (!personPresent && warmedUp && pinIsHigh &&
      static_cast<long>(motionPinChangedAt - motionWarmupEndsAt) >= 0 &&
      timeAtThisLevel >= MOTION_MIN_HIGH_MS) {
    personPresent = true;
    Serial.println("Motion: yes");
  } else if (personPresent && !pinIsHigh &&
             timeAtThisLevel >= NOBODY_CONFIRM_LOW_MS) {
    personPresent = false;
    Serial.println("Motion: no (nobody here)");
  }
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

// The motion pin went LOW to HIGH at or after the cooldown (or the warm-up),
// and has stayed HIGH for 1000 ms. Motion that was already going on before that does not count.
bool newMotionTriggered(unsigned long now) {
  return now >= cooldownEndsAt && motionPinWasHigh &&
         static_cast<long>(motionPinChangedAt - cooldownEndsAt) >= 0 &&
         now - motionPinChangedAt >= MOTION_MIN_HIGH_MS;
}

// Decide the one hand value.
// - One bad reading keeps the last good one; three bad readings in a row mean the hand is gone.
// - A reading that stays within 1 cm for 3 s is a still object, not a hand. It counts
//   as a hand again as soon as it moves more than 1 cm.
void updateHandFromDistance(float measuredDistance, unsigned long now) {
  lastRawDistanceCm = measuredDistance;
  haveDistanceReading = true;

  const bool readingIsGood = measuredDistance >= MIN_HAND_DISTANCE_CM &&
                             measuredDistance <= MAX_HAND_DISTANCE_CM;
  if (readingIsGood) {
    badReadingsInARow = 0;
    lastGoodHandCm = measuredDistance;
    if (fabsf(measuredDistance - stillAnchorCm) > STILL_OBJECT_RANGE_CM) {
      stillAnchorCm = measuredDistance;
      stillSinceAt = now;
    }
    if (now - stillSinceAt >= STILL_OBJECT_MS) {
      setHandValid(false, "still object: within 1 cm for 3 s");
    } else {
      setHandValid(true, "moving reading in range");
    }
  } else {
    if (badReadingsInARow < BAD_READINGS_BEFORE_HAND_GONE) {
      ++badReadingsInARow;
    }
    if (badReadingsInARow >= BAD_READINGS_BEFORE_HAND_GONE) {
      // Forget the anchor, so a hand that comes back is valid at once.
      stillAnchorCm = -100.0f;
      setHandValid(false, "3 bad readings in a row");
    }
  }

  if (handValid) {
    lastValidHandAt = now;
  }
}

// This state machine moves through waiting, introduction, play, and post-catch.
void readSensorAndUpdateGame(unsigned long now) {
  updateHandFromDistance(readDistanceCm(), now);

  if (phase == GamePhase::WaitingForPlayer) {
    if (newMotionTriggered(now)) {
      Serial.println("New motion trigger: starting the intro.");
      setPhase(GamePhase::Intro, now);
      startWakeLed(now);
      sendEvent("intro");
    }
    return;
  }

  // In the intro and after a catch, the game stops when the motion sensor
  // confirms nobody is here. During the hunt only the hand decides (below).
  if (!personPresent && phase != GamePhase::Playing) {
    stopGame(now, "motion sensor saw nobody for 5 s");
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
    if (!handValid) {
      currentGapCm = 0.0f;
      haveCurrentGap = false;
      caughtStartedAt = 0;
      if (now - lastValidHandAt >= NO_HAND_STOP_MS) {
        stopGame(now, "no valid hand for 8 s");
      }
      // updatePlayingIndicators() keeps the buzzer silent and the LED off.
      return;
    }

    currentGapCm = fabsf(lastGoodHandCm - ghostSpotCm);
    haveCurrentGap = true;
    if (currentGapCm <= CAUGHT_GAP_CM) {
      if (caughtStartedAt == 0) {
        caughtStartedAt = now;
      } else if (now - caughtStartedAt >= CAUGHT_HOLD_MS) {
        silenceBuzzer();
        sendEvent("caught");
        beginSoundSequence(SoundSequence::Victory);
        startCaughtLedBlink();
        setPhase(GamePhase::PostCatch, millis());
        postCatchPromptSent = false;
        // A new game needs a fresh hand reading after the catch.
        setHandValid(false, "ghost caught, waiting for a new hand");
        haveCurrentGap = false;
        sendEvent("caught_ready");
        return;
      }
    } else {
      caughtStartedAt = 0;
    }

    return;
  }

  if (phase == GamePhase::PostCatch) {
    if (handValid && !postCatchPromptSent) {
      postCatchPromptSent = true;
      sendEvent("new_game_prompt");
    }
  }
}

void updatePlayingIndicators(unsigned long now) {
  if (phase != GamePhase::Playing) {
    return;
  }
  // No valid hand: the page shows no hand, so the buzzer is silent (tunes too)
  // and the LED is off. This runs every loop, so it is never late.
  if (!handValid) {
    if (soundSequence != SoundSequence::None) {
      soundSequence = SoundSequence::None;
      soundNoteIsOn = false;
    }
    silenceBuzzer();
    setLed(false, false, false);
    return;
  }
  if (soundSequence == SoundSequence::Taunt) {
    setLed(false, true, false);
    return;
  }
  if (soundSequence != SoundSequence::None || !haveCurrentGap) {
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
    buzzerStart(frequency);
    beepIsOn = true;
    beepStartedAt = now;
    nextBeepAt = now + beepInterval;
    Serial.print("Beep start: ");
    Serial.print(frequency);
    Serial.println(" Hz");
  }
}

// Print motion and distance twice a second so the sensors can be checked on Serial.
void printSerialStatus(unsigned long now) {
  if (now - lastSerialStatusAt < SERIAL_STATUS_INTERVAL_MS) {
    return;
  }
  lastSerialStatusAt = now;

  // Skip this status line if the buffer is nearly full, so printing never waits.
  if (Serial.availableForWrite() < SERIAL_STATUS_LINE_BYTES) {
    return;
  }

  Serial.print("Motion: ");
  Serial.print(personPresent ? "yes" : "no");
  Serial.print(" | Distance: ");
  if (!haveDistanceReading) {
    Serial.print("not read yet");
  } else if (lastRawDistanceCm < 0.0f) {
    Serial.print("no echo");
  } else {
    Serial.print(lastRawDistanceCm, 1);
    Serial.print(" cm");
  }
  Serial.print(" | Hand: ");
  if (handValid) {
    Serial.print(lastGoodHandCm, 1);
    Serial.print(" cm");
    if (badReadingsInARow > 0) {
      Serial.print(" (kept, bad ");
      Serial.print(badReadingsInARow);
      Serial.print("/");
      Serial.print(BAD_READINGS_BEFORE_HAND_GONE);
      Serial.print(")");
    }
  } else {
    Serial.print("gone");
  }
  Serial.print(" | Phase: ");
  Serial.println(phaseName(phase));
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
  // A large transmit buffer lets Serial.print() return at once instead of
  // waiting for the UART; it must be set before Serial.begin().
  Serial.setTxBufferSize(SERIAL_TX_BUFFER_BYTES);
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(MOTION_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  setLed(false, false, false);

  runBuzzerHardwareTest();
  buzzerBegin();
  runStartupTest();

  motionPinWasHigh = digitalRead(MOTION_PIN) == HIGH;
  motionPinChangedAt = millis();
  // Ignore all motion for the first 10 s while the AM312 warms up.
  motionWarmupEndsAt = millis() + MOTION_WARMUP_MS;
  cooldownEndsAt = motionWarmupEndsAt;
  Serial.println("Motion sensor warm-up: ignoring motion for 10 s.");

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
  updateMotionSensor(now);
  if (warmupEndPending && now >= motionWarmupEndsAt) {
    warmupEndPending = false;
    Serial.println("Motion sensor warm-up done.");
  }
  if (cooldownEndPending && now >= cooldownEndsAt) {
    cooldownEndPending = false;
    Serial.println("Cooldown ended: waiting for a new motion trigger "
                   "(pin LOW then HIGH for 500 ms).");
  }
  servicePendingCommands();

  if (accessPointReady && now - lastSensorReadAt >= SENSOR_INTERVAL_MS) {
    lastSensorReadAt = now;
    readSensorAndUpdateGame(now);
  }

  const unsigned long currentTime = millis();
  serviceSoundSequence(currentTime);
  serviceCaughtLedBlink(currentTime);
  serviceWakeLed(currentTime);
  updatePlayingIndicators(currentTime);
  printSerialStatus(currentTime);

  if (!accessPointReady) {
    silenceBuzzer();
  }

  // Send the state to all browsers every 200 ms, even when no hand is present or
  // a tune is playing. If a slow phone still has a full queue, skip this one
  // message: the library would otherwise drop that phone's connection.
  if (accessPointReady &&
      currentTime - lastStateSentAt >= STATUS_INTERVAL_MS) {
    lastStateSentAt = currentTime;
    if (websocket.count() > 0 && websocket.availableForWriteAll()) {
      sendStateTo(nullptr);
    }
  }
  websocket.cleanupClients();
}
