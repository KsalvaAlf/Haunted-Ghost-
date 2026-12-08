// Keep the game timing and distance limits here easy to find and adjust.
const MIN_GHOST_DISTANCE_CM = 10;
const MAX_GHOST_DISTANCE_CM = 40;
const MAX_GAP_CM = 40; // Same as MAX_GAME_GAP_CM on the board.
const CLOSE_GHOST_GAP_CM = 5;
const ROUND_LENGTH_MS = 10000;
const CONNECTION_TIMEOUT_MS = 3000;
const MOVED_SCREEN_MS = 2000;
const RECONNECT_DELAY_MS = 2000;

const $ = (id) => document.getElementById(id);
const scene = $("scene");
const meter = $("meter");
const bars = [...$("bars").children];
const heat = $("heat");
const huntMsg = $("hunt-msg");
const huntSub = $("hunt-sub");
const muteButton = $("mute");

let socket;
let reconnectTimer;
let connectionWatchdog;
let roundTimer;
let movedTimer;
let movedUntil = 0;
let currentPhase = "waiting";
let currentScreen = "home";
let ghostSpot = (MIN_GHOST_DISTANCE_CM + MAX_GHOST_DISTANCE_CM) / 2;
let tauntSentThisRound = false;
let newGameRequested = false;
let isClose = null;

// ---------- Screens ----------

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
  if (currentPhase === "intro") {
    showScreen("intro");
  } else if (currentPhase === "playing") {
    showScreen(Date.now() < movedUntil ? "moved" : "hunt");
  } else if (currentPhase === "post_catch") {
    showScreen("caught");
  } else {
    showScreen("home");
  }
}

function showMoved() {
  movedUntil = Date.now() + MOVED_SCREEN_MS;
  render();
  window.clearTimeout(movedTimer);
  movedTimer = window.setTimeout(render, MOVED_SCREEN_MS);
}

// Move the dot and the bars. No distance numbers are shown anywhere.
function updateHand(valid, gap) {
  const hasHand = valid && Number.isFinite(gap);
  meter.classList.toggle("is-idle", !hasHand);
  if (!hasHand) {
    return; // The dot fades and stays where it was.
  }
  const closeness = 1 - Math.min(1, Math.max(0, gap / MAX_GAP_CM));
  meter.style.setProperty("--pos", closeness.toFixed(3));
  const lit = Math.max(1, Math.round(closeness * bars.length));
  bars.forEach((bar, i) => bar.classList.toggle("on", i < lit));

  const close = gap <= CLOSE_GHOST_GAP_CM;
  if (close !== isClose) {
    isClose = close;
    heat.textContent = close ? "Hot!" : "Cold";
    heat.classList.toggle("hot", close);
    huntMsg.textContent = close ? "You're getting close!" : "You're far away….";
    huntSub.textContent = close ? "Something is hiding nearby…." :
      "The ghost is hiding somewhere else";
  }
}

function setGhostSpot(distance) {
  ghostSpot = Math.min(MAX_GHOST_DISTANCE_CM,
    Math.max(MIN_GHOST_DISTANCE_CM, distance));
}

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
    showMoved();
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
    newGameRequested = false;
    movedUntil = 0;
    startRoundTimer();
  } else if (name === "taunt") {
    showMoved();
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

let audio;
let master;
let echo;
let muted = false;
// A minor with a flat second and a tritone sounds eerie.
const EERIE_NOTES = [220, 233.1, 261.6, 311.1, 329.6, 440, 466.2];

function tone(freq, at, length, volume, type) {
  const osc = audio.createOscillator();
  const gain = audio.createGain();
  osc.type = type;
  osc.frequency.value = freq;
  gain.gain.setValueAtTime(0.0001, at);
  gain.gain.exponentialRampToValueAtTime(volume, at + length * 0.3);
  gain.gain.exponentialRampToValueAtTime(0.0001, at + length);
  osc.connect(gain);
  gain.connect(master);
  gain.connect(echo);
  osc.start(at);
  osc.stop(at + length + 0.1);
}

function eerieNote() {
  const freq = EERIE_NOTES[Math.floor(Math.random() * EERIE_NOTES.length)];
  tone(freq, audio.currentTime, 3, 0.05, "sine");
  window.setTimeout(eerieNote, 2500 + Math.random() * 3500);
}

function startAudio() {
  if (audio) {
    audio.resume();
    return;
  }
  const AudioCtx = window.AudioContext || window.webkitAudioContext;
  if (!AudioCtx) {
    return;
  }
  audio = new AudioCtx();
  master = audio.createGain();
  master.gain.value = 0.5;
  master.connect(audio.destination);

  echo = audio.createDelay();
  echo.delayTime.value = 0.45;
  const feedback = audio.createGain();
  feedback.gain.value = 0.35;
  echo.connect(feedback);
  feedback.connect(echo);
  echo.connect(master);

  // Low drone: three soft tones through a slowly moving filter.
  const filter = audio.createBiquadFilter();
  filter.type = "lowpass";
  filter.frequency.value = 240;
  const drone = audio.createGain();
  drone.gain.value = 0.07;
  filter.connect(drone);
  drone.connect(master);
  [55, 55.4, 82.4].forEach((freq) => {
    const osc = audio.createOscillator();
    osc.type = "triangle";
    osc.frequency.value = freq;
    osc.connect(filter);
    osc.start();
  });
  const lfo = audio.createOscillator();
  const lfoDepth = audio.createGain();
  lfo.frequency.value = 0.07;
  lfoDepth.gain.value = 90;
  lfo.connect(lfoDepth);
  lfoDepth.connect(filter.frequency);
  lfo.start();

  eerieNote();
  document.body.classList.add("has-audio");
}

function playVictory() {
  if (!audio || muted) {
    return;
  }
  const now = audio.currentTime;
  [440, 523.3, 622.3, 880, 1244.5].forEach((freq, i) => {
    tone(freq, now + i * 0.13, i === 4 ? 1.2 : 0.4, 0.12, "triangle");
  });
}

$("start").addEventListener("click", startAudio);
muteButton.addEventListener("click", () => {
  muted = !muted;
  master.gain.setTargetAtTime(muted ? 0 : 0.5, audio.currentTime, 0.05);
  muteButton.classList.toggle("is-muted", muted);
  muteButton.setAttribute("aria-label", muted ? "Unmute music" : "Mute music");
});
// Phones pause audio in the background; any tap brings it back.
document.addEventListener("pointerdown", () => {
  if (audio && audio.state === "suspended") {
    audio.resume();
  }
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
