// Keep the game timing and distance limits here easy to find and adjust.
const MIN_HAND_DISTANCE_CM = 5;
const MAX_HAND_DISTANCE_CM = 45;
const MIN_GHOST_DISTANCE_CM = 10;
const MAX_GHOST_DISTANCE_CM = 40;
const HIDE_GHOST_GAP_CM = 28;
const CLOSE_GHOST_GAP_CM = 5;
const ROUND_LENGTH_MS = 10000;
const CONNECTION_TIMEOUT_MS = 3000;
const MESSAGE_DURATION_MS = 2200;
const RECONNECT_DELAY_MS = 1200;

const scene = document.getElementById("scene");
const beam = document.getElementById("beam");
const ghost = document.getElementById("ghost");
const rings = document.getElementById("rings");
const message = document.getElementById("message");

let socket;
let reconnectTimer;
let connectionWatchdog;
let roundTimer;
let messageTimer;
let gameStopsUntil = 0;
let handIsValid = false;
let currentPhase = "waiting";
let latestHandDistance = null;
let ghostSpot = (MIN_GHOST_DISTANCE_CM + MAX_GHOST_DISTANCE_CM) / 2;
let tauntSentThisRound = false;
let newGameRequested = false;

function showMessage(text, duration = 0) {
  message.textContent = text;
  message.classList.toggle("is-visible", Boolean(text));
  window.clearTimeout(messageTimer);
  if (duration > 0) {
    messageTimer = window.setTimeout(() => {
      message.classList.remove("is-visible");
    }, duration);
  }
}

function setGhostSpot(distance) {
  ghostSpot = Math.min(MAX_GHOST_DISTANCE_CM,
    Math.max(MIN_GHOST_DISTANCE_CM, distance));
  // Leave a margin so the ghost does not get clipped at the screen edges.
  const position = 10 + ((ghostSpot - MIN_GHOST_DISTANCE_CM) /
    (MAX_GHOST_DISTANCE_CM - MIN_GHOST_DISTANCE_CM)) * 80;
  document.documentElement.style.setProperty("--ghost-x", `${position}%`);
}

function updateHand(distance, valid, gap) {
  handIsValid = valid;
  latestHandDistance = Number.isFinite(distance) ? distance : latestHandDistance;
  beam.classList.toggle("is-visible", valid);

  if (!valid) {
    ghost.style.setProperty("--ghost-opacity", "0");
    ghost.style.setProperty("--ghost-heat", "0");
    ghost.classList.remove("is-hot");
    return;
  }

  const distanceFraction = (latestHandDistance - MIN_HAND_DISTANCE_CM) /
    (MAX_HAND_DISTANCE_CM - MIN_HAND_DISTANCE_CM);
  const beamPosition = 12 + Math.min(1, Math.max(0, distanceFraction)) * 76;
  document.documentElement.style.setProperty("--beam-x", `${beamPosition}%`);

  if (Number.isFinite(gap)) {
    const heat = Math.min(1, Math.max(0,
      (HIDE_GHOST_GAP_CM - gap) /
      (HIDE_GHOST_GAP_CM - CLOSE_GHOST_GAP_CM)));
    ghost.style.setProperty("--ghost-opacity", String(heat));
    ghost.style.setProperty("--ghost-heat", String(heat));
    ghost.classList.toggle("is-hot", heat > 0.55);
  }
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
    showMessage("Haha better luck next time", MESSAGE_DURATION_MS);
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
  updateHand(data.hand, data.valid === true, data.gap);

  if (data.phase === "waiting") {
    rings.classList.remove("is-active");
    if (Date.now() >= gameStopsUntil) {
      showMessage("Waiting for someone");
    }
  } else if (data.phase === "post_catch" && data.valid === true &&
      !newGameRequested) {
    showMessage("You won't get me this time");
    newGameRequested = true;
    sendToBoard("new_game");
  } else if (data.phase === "playing" && data.valid === false) {
    const tauntMessageIsVisible =
      message.textContent === "Haha better luck next time" &&
      message.classList.contains("is-visible");
    if (!tauntMessageIsVisible) {
      showMessage("No hand detected");
    }
  } else if (data.valid === true && message.textContent === "No hand detected") {
    showMessage("");
  }
}

function handleEvent(name) {
  if (name === "intro") {
    rings.classList.remove("is-active");
    ghost.style.setProperty("--ghost-opacity", "1");
    ghost.style.setProperty("--ghost-heat", "0");
    ghost.classList.remove("is-hot");
    showMessage("Find me if you can");
  } else if (name === "playing") {
    currentPhase = "playing";
    newGameRequested = false;
    rings.classList.remove("is-active");
    ghost.style.setProperty("--ghost-opacity", "0");
    ghost.style.setProperty("--ghost-heat", "0");
    ghost.classList.remove("is-hot");
    showMessage("");
    startRoundTimer();
  } else if (name === "no_hand") {
    if (currentPhase === "playing" && !handIsValid) {
      showMessage("No hand detected");
    }
  } else if (name === "taunt") {
    showMessage("Haha better luck next time", MESSAGE_DURATION_MS);
    startRoundTimer();
  } else if (name === "caught") {
    window.clearTimeout(roundTimer);
    newGameRequested = false;
    ghost.style.setProperty("--ghost-opacity", "1");
    ghost.style.setProperty("--ghost-heat", "1");
    ghost.classList.add("is-hot");
    rings.classList.add("is-active");
    showMessage("You got me");
  } else if (name === "new_game_prompt") {
    showMessage("You won't get me this time");
    // The board only sends this prompt after its sensor confirms a hand.
    if (!newGameRequested) {
      newGameRequested = true;
      sendToBoard("new_game");
    }
  } else if (name === "game_stops") {
    currentPhase = "waiting";
    gameStopsUntil = Date.now() + MESSAGE_DURATION_MS;
    rings.classList.remove("is-active");
    ghost.style.setProperty("--ghost-opacity", "0");
    showMessage("Game Stops", MESSAGE_DURATION_MS);
    window.setTimeout(() => {
      if (currentPhase === "waiting") {
        showMessage("Waiting for someone");
      }
    }, MESSAGE_DURATION_MS);
  }
}

function scheduleDisconnectTimer() {
  window.clearTimeout(connectionWatchdog);
  connectionWatchdog = window.setTimeout(() => {
    connectionWatchdog = null;
    scene.classList.add("is-offline");
    if (socket && socket.readyState !== WebSocket.CLOSED) {
      socket.close();
    }
  }, CONNECTION_TIMEOUT_MS);
}

function receivedMessage() {
  scene.classList.remove("is-offline");
  scheduleDisconnectTimer();
}

function connect() {
  window.clearTimeout(reconnectTimer);
  if (connectionWatchdog === null) {
    scheduleDisconnectTimer();
  }
  socket = new WebSocket("ws://" + location.host + "/ws");

  socket.addEventListener("message", (event) => {
    receivedMessage();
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
  });
  socket.addEventListener("close", () => {
    if (connectionWatchdog === null) {
      scheduleDisconnectTimer();
    }
    reconnectTimer = window.setTimeout(connect, RECONNECT_DELAY_MS);
  });
  socket.addEventListener("error", () => {
    socket.close();
  });
}

setGhostSpot(ghostSpot);
connectionWatchdog = null;
scheduleDisconnectTimer();
connect();
