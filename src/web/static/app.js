// app.js - robot control webpage (owner: Joban)
//
// Shows the camera frames the robot pushes over the WebSocket, draws the
// detection boxes on top, shows the robot's status, and sends mode/settings
// and clicks back. Message formats: docs/interfaces.md.
//
// Opened without a robot (straight from disk), it animates fake boxes from
// mock.js so the overlay can be worked on anywhere; there is no fake video.

"use strict";

const view = document.getElementById("view");
const videoCanvas = document.getElementById("video");
const videoCtx = videoCanvas.getContext("2d");
const overlay = document.getElementById("overlay");
const ctx = overlay.getContext("2d");

const BOX_HISTORY_MS = 3000;     // keep this much box history for matching the video frame
const VIDEO_STALE_MS = 2000;     // no camera frame for this long = "no video"
const FRAME_SLACK = 3;           // same tolerance as the robot's click matching
const PENDING_SELECT_MS = 3000;  // how long a click stays "selecting..." before we give up

const NO_BOXES = { frame: 0, target_id: -1, boxes: [] }; // same fields as vision_to_web_t

// Simulated data is always labelled: when the page is opened straight from disk (mock.js animates
// fake boxes), or when the address has ?demo (the one web_demo prints; its Vision boxes are fake).
const demoMode = location.protocol === "file:" || new URLSearchParams(location.search).has("demo");
document.getElementById("demo-banner").hidden = !demoMode;

let socket = null;
let latestBoxes = NO_BOXES;
let boxHistory = [];             // [{ t, msg }], newest last
let robotStatus = null;          // last "status" message
let displayedFrame = null;       // Vision frame number tagged on the camera frame on screen
let lastVideoTime = -Infinity;   // never received a camera frame yet
let videoFrameCounter = 0;       // numbers incoming camera frames so a slow decode can't show an older one
let lastDrawnVideo = 0;
let pendingSelect = null;        // { id, t }: the person just clicked, before Vision confirms
let lastLocalModeChange = 0;
let authenticated = false;       // the robot accepted our control token on this connection

// The token is kept only for this tab (sessionStorage, gone when the tab closes), so a reload or a
// reconnect can unlock again without retyping it. It is never put in the URL.
const TOKEN_KEY = "robotControlToken";
function storedToken() {
  try {
    return sessionStorage.getItem(TOKEN_KEY);
  } catch (e) {
    return null;
  }
}
function storeToken(token) {
  try {
    if (token) {
      sessionStorage.setItem(TOKEN_KEY, token);
    } else {
      sessionStorage.removeItem(TOKEN_KEY);
    }
  } catch (e) {
    // storage blocked: the user just types it again after a reload
  }
}

// ---- Status panel -----------------------------------------------------------

function setText(id, text, cls) {
  const el = document.getElementById(id);
  el.textContent = text;
  el.className = cls || "";
}

function videoIsLive() {
  return performance.now() - lastVideoTime < VIDEO_STALE_MS;
}

function updateStatusPanel() {
  const s = robotStatus;
  if (!s) {
    // no connection (or nothing received yet): don't leave the last robot's values on screen
    for (const id of ["st-mode", "st-distance", "st-height", "st-target", "st-vision", "st-clients"]) {
      setText(id, "-");
    }
    return;
  }
  setText("st-mode", s.mode);
  setText("st-distance", `${s.set_distance_m.toFixed(2)} m`);
  setText("st-height", `${s.person_height_m.toFixed(2)} m`);
  const receiving = demoMode ? "receiving SIMULATED detections" : "receiving detections";
  setText("st-vision", s.vision ? receiving : "not publishing (no detections)", s.vision ? "good" : "bad");
  setText("st-clients", String(s.clients));

  const tgt = s.target_id > 0 ? s.target_id : null;
  if (pendingSelect && performance.now() - pendingSelect.t > PENDING_SELECT_MS) {
    pendingSelect = null; // Vision never confirmed it
  }
  if (pendingSelect && tgt !== pendingSelect.id) {
    setText("st-target", `selecting #${pendingSelect.id}...`);
  } else {
    if (pendingSelect) {
      pendingSelect = null; // confirmed
    }
    setText("st-target", tgt ? `#${tgt}` : "none");
  }
}

function updateVideoStatus() {
  if (!socket) {
    setText("st-video", "-");
  } else if (videoIsLive()) {
    setText("st-video", "live", "good");
  } else {
    setText("st-video", "no signal (no camera frames arriving)", "bad");
  }
}

function setActiveModeButton(mode) {
  document.querySelectorAll("#controls button").forEach((b) => {
    b.classList.toggle("active", b.dataset.mode === mode);
  });
}

// ---- WebSocket ---------------------------------------------------------------

function connect() {
  if (location.protocol === "file:") {
    setText("st-connection", "no robot (opened from file): fake boxes, no video", "bad");
    startFakeBoxes(handleBoxes);
    return;
  }
  socket = new WebSocket(`ws://${location.host}/ws`, "robot-protocol");
  socket.binaryType = "arraybuffer";
  socket.onopen = () => {
    setText("st-connection", "connected", "good");
    setAuthenticated(false); // connected, but view-only until the robot accepts the token
    const token = storedToken();
    if (token) {
      send({ type: "auth", token }); // settings follow once the robot says it is unlocked
    }
  };
  socket.onclose = () => {
    setText("st-connection", "disconnected, retrying...", "bad");
    socket = null;
    robotStatus = null;
    setAuthenticated(false);
    // Forget what the old connection showed: stale boxes and a frozen picture would look live.
    latestBoxes = NO_BOXES;
    boxHistory = [];
    displayedFrame = null;
    pendingSelect = null;
    lastVideoTime = -Infinity;
    videoCtx.clearRect(0, 0, videoCanvas.width, videoCanvas.height);
    // The robot stops when the last browser disconnects, so don't silently resume
    // FOLLOW/MANUAL on reconnect: the user has to choose the mode again.
    currentMode = "STOP";
    setActiveModeButton(currentMode);
    setTimeout(connect, 1000);
  };
  socket.onmessage = (event) => {
    if (typeof event.data !== "string") {
      handleVideoFrame(event.data);
      return;
    }
    let msg;
    try {
      msg = JSON.parse(event.data);
    } catch (e) {
      console.warn("bad message from robot", e);
      return;
    }
    if (msg.type === "boxes") {
      handleBoxes(msg);
    } else if (msg.type === "status") {
      handleStatus(msg);
    } else if (msg.type === "auth") {
      handleAuthReply(msg);
    }
  };
}

function send(msg) {
  if (socket && socket.readyState === WebSocket.OPEN) {
    socket.send(JSON.stringify(msg));
  } else {
    console.log("(not connected) would send", msg);
  }
}

function handleBoxes(msg) {
  latestBoxes = msg;
  const now = performance.now();
  boxHistory.push({ t: now, msg });
  while (boxHistory.length && now - boxHistory[0].t > BOX_HISTORY_MS) {
    boxHistory.shift();
  }
}

function handleStatus(msg) {
  robotStatus = msg;
  // Follow the robot's mode so several open pages agree, unless this page just changed it
  // (the robot may not have processed our change yet).
  if (authenticated && performance.now() - lastLocalModeChange > 1500 && msg.mode !== currentMode) {
    currentMode = msg.mode;
    setActiveModeButton(currentMode);
  }
  updateStatusPanel();
}

// A camera frame: 4 bytes (big-endian) = the Vision frame number of the picture, then the JPEG.
// Normally that is the picture's real frame number (Web encodes Vision's own frames); with the
// GStreamer source it is the newest Vision frame the robot had when the picture arrived. Using it
// to pick the boxes (and to tag clicks) keeps them lined up with the picture, which lags the camera.
//
// The JPEG is decoded with createImageBitmap and drawn on a canvas. (Not an <img> with a
// blob: URL: the page's Content-Security-Policy only allows images from 'self' and data:.)
function handleVideoFrame(buffer) {
  if (buffer.byteLength <= 4) {
    return;
  }
  const frame = new DataView(buffer).getUint32(0, false);
  const number = ++videoFrameCounter;
  createImageBitmap(new Blob([buffer.slice(4)], { type: "image/jpeg" })).then((bitmap) => {
    if (number < lastDrawnVideo) {
      bitmap.close(); // an older frame finished decoding late
      return;
    }
    lastDrawnVideo = number;
    if (videoCanvas.width !== bitmap.width || videoCanvas.height !== bitmap.height) {
      videoCanvas.width = bitmap.width;
      videoCanvas.height = bitmap.height;
      // make the view the same shape as the picture so 0-1 box coordinates line up with it
      view.style.aspectRatio = `${bitmap.width} / ${bitmap.height}`;
      resizeOverlay();
    }
    videoCtx.drawImage(bitmap, 0, 0);
    bitmap.close();
    displayedFrame = frame;
    lastVideoTime = performance.now();
  }).catch(() => {
    // a corrupt frame: drop it and keep showing the last good one
  });
}

// ---- Unlocking control ------------------------------------------------------

function setAuthenticated(value) {
  authenticated = value;
  for (const id of ["mode-follow", "mode-manual", "set-distance", "person-height"]) {
    document.getElementById(id).disabled = !value; // Stop is never disabled
  }
  if (value) {
    setText("unlock-state", "unlocked: you are controlling the robot", "good");
  } else if (!socket) {
    setText("unlock-state", "locked: not connected", "bad");
  } else {
    setText("unlock-state", "locked: view only (Stop always works)", "bad");
  }
}

function handleAuthReply(msg) {
  const input = document.getElementById("token");
  if (msg.ok) {
    setAuthenticated(true);
    // Start from what the robot is doing now, so unlocking never changes its mode by itself.
    if (robotStatus) {
      currentMode = robotStatus.mode;
      setActiveModeButton(currentMode);
    }
    sendSettings(currentMode);
    input.value = "";
  } else {
    setAuthenticated(false);
    storeToken(null);
    setText("unlock-state", "wrong control token", "bad");
  }
}

function tryUnlock() {
  const input = document.getElementById("token");
  const token = input.value.trim();
  if (!token) {
    return;
  }
  storeToken(token);
  send({ type: "auth", token });
}
document.getElementById("unlock-btn").addEventListener("click", tryUnlock);
document.getElementById("token").addEventListener("keydown", (event) => {
  if (event.key === "Enter") {
    tryUnlock();
  }
});

// ---- Overlay -----------------------------------------------------------------

function resizeOverlay() {
  overlay.width = overlay.clientWidth;
  overlay.height = overlay.clientHeight;
}

// The boxes that belong to the picture on screen (nearest stored frame), else the newest.
function boxesForDisplay() {
  if (robotStatus && !robotStatus.vision) {
    return NO_BOXES; // Vision has gone quiet: its last boxes describe a scene that is gone
  }
  if (!videoIsLive() || displayedFrame === null) {
    return latestBoxes;
  }
  let best = null;
  let bestDiff = FRAME_SLACK + 1;
  for (const entry of boxHistory) {
    const diff = Math.abs(entry.msg.frame - displayedFrame);
    if (diff < bestDiff) {
      best = entry.msg;
      bestDiff = diff;
    }
  }
  return best || latestBoxes;
}

function draw() {
  ctx.clearRect(0, 0, overlay.width, overlay.height);
  const shown = boxesForDisplay();
  const live = videoIsLive();

  if (!live) {
    ctx.fillStyle = "#888";
    ctx.font = "16px sans-serif";
    ctx.fillText(socket ? "No camera video" : "Not connected to the robot", 12, 24);
  }
  if (demoMode) {
    // also on the picture itself, so a screenshot or recording of the view can't pass as real
    ctx.fillStyle = "#f9f";
    ctx.font = "bold 14px monospace";
    ctx.textAlign = "right";
    ctx.fillText("SIMULATED DETECTIONS", overlay.width - 8, 20);
    ctx.textAlign = "left";
  }

  for (const b of shown.boxes) {
    const isTarget = b.id === shown.target_id;
    const isPending = pendingSelect && b.id === pendingSelect.id && !isTarget;
    ctx.strokeStyle = isTarget ? "#2f6" : isPending ? "#4af" : "#fc3";
    ctx.lineWidth = isTarget || isPending ? 3 : 2;
    ctx.strokeRect(b.x * overlay.width, b.y * overlay.height, b.w * overlay.width, b.h * overlay.height);
    ctx.fillStyle = ctx.strokeStyle;
    ctx.font = "14px monospace";
    const label = `#${b.id}${isTarget ? " target" : isPending ? " selecting" : ""}`;
    ctx.fillText(label, b.x * overlay.width + 4, b.y * overlay.height + 16);
  }
  requestAnimationFrame(draw);
}

// Click: send the click position (0-1) and the Vision frame number of the picture on screen.
// The robot works out which person was hit; we also highlight our guess straight away.
overlay.addEventListener("click", (event) => {
  if (!authenticated) {
    setText("unlock-state", "locked: unlock control to choose who to follow", "bad");
    return;
  }
  const rect = overlay.getBoundingClientRect();
  const x = (event.clientX - rect.left) / rect.width;
  const y = (event.clientY - rect.top) / rect.height;
  const shown = boxesForDisplay();
  const frame = videoIsLive() && displayedFrame !== null ? displayedFrame : shown.frame;

  const hit = shown.boxes.find((b) => x >= b.x && x <= b.x + b.w && y >= b.y && y <= b.y + b.h);
  if (hit) {
    pendingSelect = { id: hit.id, t: performance.now() };
  }
  send({ type: "click", frame, x, y });
});

// ---- Mode buttons and settings ----------------------------------------------

function sendSettings(mode) {
  send({
    type: "settings",
    mode: mode,
    set_distance_m: parseFloat(document.getElementById("set-distance").value),
    person_height_m: parseFloat(document.getElementById("person-height").value),
  });
}

let currentMode = "STOP";
for (const button of document.querySelectorAll("#controls button")) {
  button.addEventListener("click", () => {
    const mode = button.dataset.mode;
    if (!authenticated && mode !== "STOP") {
      return;
    }
    currentMode = mode;
    lastLocalModeChange = performance.now();
    setActiveModeButton(currentMode);
    if (authenticated) {
      sendSettings(currentMode);
    } else {
      send({ type: "settings", mode: "STOP" }); // the only thing a locked page may do
    }
  });
}
document.getElementById("set-distance").addEventListener("change", () => sendSettings(currentMode));
document.getElementById("person-height").addEventListener("change", () => sendSettings(currentMode));
// The heartbeat: only a page that has unlocked control sends it. A locked page that kept sending
// "STOP" every 500 ms would fight whoever is actually controlling the robot.
setInterval(() => {
  if (authenticated && socket && socket.readyState === WebSocket.OPEN) {
    sendSettings(currentMode);
  }
}, 500);

// The text panel changes slowly: refresh it a few times a second (and on each status message)
// rather than on every animation frame.
setInterval(() => {
  updateVideoStatus();
  updateStatusPanel();
}, 250);

window.addEventListener("resize", resizeOverlay);
resizeOverlay();
setActiveModeButton(currentMode);
setAuthenticated(false);
connect();
draw();
