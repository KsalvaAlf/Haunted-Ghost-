// Keep the game timing and distance limits here easy to find and adjust.
const MIN_GHOST_DISTANCE_CM = 10;
const MAX_GHOST_DISTANCE_CM = 40;
const MAX_GAP_CM = 40; // Same as MAX_GAME_GAP_CM on the board.
const CLOSE_GHOST_GAP_CM = 5;
const ROUND_LENGTH_MS = 10000;
const CONNECTION_TIMEOUT_MS = 3000;
const RECONNECT_DELAY_MS = 2000;

const $ = (id) => document.getElementById(id);
const scene = $("scene");
const meter = $("meter");
const barBox = $("bars");
const bars = [...barBox.children];
// Stacked texts that CSS cross-fades; the one with .is-on shows.
const heatTexts = [...$("heat").children]; // [Cold, Hot!, Waiting for your hand…]
const huntTexts = [...$("hunt-text").children]; // [far, close]
const muteButton = $("mute");

let socket;
let reconnectTimer;
let connectionWatchdog;
let roundTimer;
let currentPhase = "waiting";
let ghostMoved = false; // From the board: show the "ghost moved" screen.
let currentScreen = "home";
let ghostSpot = (MIN_GHOST_DISTANCE_CM + MAX_GHOST_DISTANCE_CM) / 2;
let tauntSentThisRound = false;
let newGameRequested = false;

// ---------- Screens: chosen ONLY from what the board sends ----------

function showScreen(name) {
  if (name === currentScreen) {
    return;
  }
  $(currentScreen).classList.remove("is-active");
  $(name).classList.add("is-active");
  scene.dataset.screen = name;
  currentScreen = name;
  if (name === "caught") {
    playVictory();
  }
}

function render() {
  // The music plays while a game is on and fades out when it goes back to waiting.
  setMusic(currentPhase !== "waiting");
  if (currentPhase === "intro") {
    showScreen("intro");
  } else if (currentPhase === "playing") {
    showScreen(ghostMoved ? "moved" : "hunt");
  } else if (currentPhase === "post_catch") {
    showScreen("caught");
  } else {
    showScreen("home");
  }
  updateSoundHint();
}

// Move the dot and the bars. No distance numbers are shown anywhere.
// With no valid hand: bars dim grey, dot faded on the left, "Waiting for your hand…".
function updateHand(valid, gap) {
  const hasHand = valid && Number.isFinite(gap);
  const closeness = hasHand ? 1 - Math.min(1, Math.max(0, gap / MAX_GAP_CM)) : 0;
  const lit = hasHand ? Math.max(1, Math.round(closeness * bars.length)) : 0;
  const mode = !hasHand ? 2 : (gap <= CLOSE_GHOST_GAP_CM ? 1 : 0);

  meter.classList.toggle("is-idle", !hasHand);
  barBox.classList.toggle("is-idle", !hasHand);
  meter.style.setProperty("--pos", closeness.toFixed(3));
  bars.forEach((bar, i) => bar.classList.toggle("on", i < lit));
  heatTexts.forEach((text, i) => text.classList.toggle("is-on", i === mode));
  huntTexts.forEach((text, i) => text.classList.toggle("is-on", i === mode));
}

function setGhostSpot(distance) {
  ghostSpot = Math.min(MAX_GHOST_DISTANCE_CM,
    Math.max(MIN_GHOST_DISTANCE_CM, distance));
}

// Game rule, not a screen switch: after 10 s the page asks the board to move
// the ghost. The board then sends "moved", and only that changes the screen.
function startRoundTimer() {
  window.clearTimeout(roundTimer);
  tauntSentThisRound = false;
  roundTimer = window.setTimeout(() => {
    if (currentPhase !== "playing" || tauntSentThisRound) {
      return;
    }
    tauntSentThisRound = true;
    setGhostSpot(MIN_GHOST_DISTANCE_CM +
      Math.random() * (MAX_GHOST_DISTANCE_CM - MIN_GHOST_DISTANCE_CM));
    sendToBoard(`taunt:${ghostSpot.toFixed(1)}`);
  }, ROUND_LENGTH_MS);
}

function sendToBoard(text) {
  if (socket && socket.readyState === WebSocket.OPEN) {
    socket.send(text);
  }
}

function handleState(data) {
  currentPhase = data.phase;
  ghostMoved = data.moved === true;
  if (Number.isFinite(data.spot)) {
    setGhostSpot(data.spot);
  }
  updateHand(data.valid === true, data.gap);
  if (data.phase === "post_catch" && data.valid === true && !newGameRequested) {
    newGameRequested = true;
    sendToBoard("new_game");
  }
  render();
}

function handleEvent(name) {
  if (name === "intro") {
    currentPhase = "intro";
  } else if (name === "playing") {
    currentPhase = "playing";
    ghostMoved = false;
    newGameRequested = false;
    updateHand(false, null); // Neutral until a valid hand arrives.
    startRoundTimer();
  } else if (name === "taunt") {
    startRoundTimer();
  } else if (name === "caught") {
    window.clearTimeout(roundTimer);
    currentPhase = "post_catch";
    newGameRequested = false;
  } else if (name === "new_game_prompt") {
    // The board only sends this prompt after its sensor confirms a hand.
    if (!newGameRequested) {
      newGameRequested = true;
      sendToBoard("new_game");
    }
  } else if (name === "game_stops") {
    currentPhase = "waiting";
    window.clearTimeout(roundTimer);
  }
  render();
}

// ---------- Music (made in the browser, no sound files) ----------

const MUSIC_VOLUME = 0.4;
const FADE_S = 1;
// A slow eerie motif in A minor with a flat second, repeated.
const MOTIF = [440, 523.3, 466.2, 349.2, 440, 311.1, 329.6, 293.7];
const NOTE_GAP_S = 1.6;
const AudioCtx = window.AudioContext || window.webkitAudioContext;
// Made once. Phones keep it "suspended" until a touch.
const audio = AudioCtx ? new AudioCtx() : null;
let master;
let echo;
let muted = false;
let musicWanted = false;
let motifStep = 0;

function tone(freq, at, length, volume, type) {
  const osc = audio.createOscillator();
  const gain = audio.createGain();
  osc.type = type;
  osc.frequency.value = freq;
  gain.gain.setValueAtTime(0.0001, at);
  gain.gain.exponentialRampToValueAtTime(volume, at + length * 0.25);
  gain.gain.exponentialRampToValueAtTime(0.0001, at + length);
  osc.connect(gain);
  gain.connect(master);
  gain.connect(echo);
  osc.start(at);
  osc.stop(at + length + 0.1);
}

function playMotif() {
  if (musicWanted && audio.state === "running") {
    tone(MOTIF[motifStep % MOTIF.length], audio.currentTime, 2.4, 0.22, "sine");
    motifStep += 1;
  }
  window.setTimeout(playMotif, NOTE_GAP_S * 1000);
}

function buildMusic() {
  master = audio.createGain();
  master.gain.value = 0;
  master.connect(audio.destination);

  echo = audio.createDelay();
  echo.delayTime.value = 0.45;
  const feedback = audio.createGain();
  feedback.gain.value = 0.35;
  echo.connect(feedback);
  feedback.connect(echo);
  echo.connect(master);

  // Low drone through a slowly moving filter. 110 Hz and up, so phone
  // speakers can play it.
  const filter = audio.createBiquadFilter();
  filter.type = "lowpass";
  filter.frequency.value = 600;
  const drone = audio.createGain();
  drone.gain.value = 0.3;
  filter.connect(drone);
  drone.connect(master);
  [110, 110.7, 164.8].forEach((freq) => {
    const osc = audio.createOscillator();
    osc.type = "triangle";
    osc.frequency.value = freq;
    osc.connect(filter);
    osc.start();
  });
  const lfo = audio.createOscillator();
  const lfoDepth = audio.createGain();
  lfo.frequency.value = 0.08;
  lfoDepth.gain.value = 250;
  lfo.connect(lfoDepth);
  lfoDepth.connect(filter.frequency);
  lfo.start();

  audio.onstatechange = () => {
    console.log(`audio: ${audio.state}`);
    document.body.classList.toggle("has-audio", audio.state === "running");
    updateSoundHint();
  };
  console.log(`audio: ${audio.state}`);
  playMotif();
}

function resumeAudio() {
  if (audio && audio.state !== "running") {
    audio.resume()
      .then(() => console.log(`audio: ${audio.state}`))
      .catch(() => console.log(`audio: ${audio.state}`));
  }
}

// Fade the music in or out over 1 s.
function applyVolume() {
  if (!audio) {
    return;
  }
  const now = audio.currentTime;
  master.gain.cancelScheduledValues(now);
  master.gain.setValueAtTime(master.gain.value, now);
  master.gain.linearRampToValueAtTime(
    musicWanted && !muted ? MUSIC_VOLUME : 0, now + FADE_S);
}

function setMusic(on) {
  if (on === musicWanted) {
    return;
  }
  musicWanted = on;
  if (on) {
    resumeAudio();
  }
  applyVolume();
}

// Small corner hint when a game is on but the phone still blocks sound.
function updateSoundHint() {
  const blocked = Boolean(audio) && audio.state !== "running";
  document.body.classList.toggle("show-hint",
    blocked && currentPhase !== "waiting");
}

function playVictory() {
  if (!audio || muted || audio.state !== "running") {
    return;
  }
  const now = audio.currentTime;
  [440, 523.3, 622.3, 880, 1244.5].forEach((freq, i) => {
    tone(freq, now + i * 0.13, i === 4 ? 1.2 : 0.4, 0.3, "triangle");
  });
}

if (audio) {
  buildMusic();
}
muteButton.addEventListener("click", () => {
  muted = !muted;
  applyVolume();
  muteButton.classList.toggle("is-muted", muted);
  muteButton.setAttribute("aria-label", muted ? "Unmute music" : "Mute music");
});
// Phones block sound until the first touch, and pause it in the background.
// Any touch, click or key anywhere on the page turns it on. No button.
["pointerdown", "touchend", "click", "keydown"].forEach((type) => {
  document.addEventListener(type, resumeAudio, { passive: true });
});

// ---------- Connection to the detector ----------

// The board sends a state message every 200 ms. If no message of any kind
// arrives for 3 seconds, show the disconnected notice and start a new socket.
function resetDisconnectTimer() {
  window.clearTimeout(connectionWatchdog);
  connectionWatchdog = window.setTimeout(() => {
    scene.classList.add("is-offline");
    scheduleReconnect();
  }, CONNECTION_TIMEOUT_MS);
}

function scheduleReconnect() {
  window.clearTimeout(reconnectTimer);
  reconnectTimer = window.setTimeout(connect, RECONNECT_DELAY_MS);
}

// Detach the old socket's handlers first, so that a late close or error
// from it can never close the new socket or start a second reconnect.
function closeOldSocket() {
  if (!socket) {
    return;
  }
  const oldSocket = socket;
  socket = null;
  oldSocket.onmessage = null;
  oldSocket.onclose = null;
  oldSocket.onerror = null;
  if (oldSocket.readyState === WebSocket.CONNECTING ||
      oldSocket.readyState === WebSocket.OPEN) {
    oldSocket.close();
  }
}

function connect() {
  window.clearTimeout(reconnectTimer);
  closeOldSocket();
  resetDisconnectTimer();

  const newSocket = new WebSocket("ws://" + location.host + "/ws");
  socket = newSocket;

  newSocket.onmessage = (event) => {
    // Every message proves the detector is alive, so reset the timer first.
    resetDisconnectTimer();
    scene.classList.remove("is-offline");
    try {
      const data = JSON.parse(event.data);
      if (data.type === "state") {
        handleState(data);
      } else if (data.type === "event") {
        handleEvent(data.name);
      }
    } catch (error) {
      console.error("Could not read a message from the detector:", error);
    }
  };
  newSocket.onclose = () => {
    if (socket !== newSocket) {
      return;
    }
    socket = null;
    scheduleReconnect();
  };
  newSocket.onerror = () => {
    // The browser fires close after error; onclose starts the reconnect.
    newSocket.close();
  };
}

connect();
