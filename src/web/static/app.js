// app.js - webpage stub (owner: Joban)
//
// Draws detection boxes over the video, sends clicks and mode changes to the
// robot. Message formats are proposals; see docs/interfaces.md.
//
// Opened without a robot (e.g. straight from disk), it animates a fake box so
// the overlay and click handling can be worked on anywhere.

"use strict";

const overlay = document.getElementById("overlay");
const ctx = overlay.getContext("2d");
const statusEl = document.getElementById("status");

let socket = null;
let latestBoxes = { frame: 0, target_id: -1, boxes: [] }; // same fields as vision_to_web_t

// ---- WebSocket ---------------------------------------------------------------

function connect() {
  // TODO(Joban): pick the real WebSocket port/path once the server exists.
  if (location.protocol === "file:") {
    statusEl.textContent = "no robot (opened from file): showing fake boxes";
    startFakeBoxes();
    return;
  }
  socket = new WebSocket(`ws://${location.host}/ws`, "robot-protocol");
  socket.onopen = () => {
    statusEl.textContent = "connected";
    sendSettings(currentMode);
  };
  socket.onclose = () => {
    statusEl.textContent = "disconnected, retrying...";
    socket = null;
    setTimeout(connect, 1000);
  };
  socket.onmessage = (event) => {
    const msg = JSON.parse(event.data);
    if (msg.type === "boxes") {
      latestBoxes = msg;
    } else if (msg.type === "status") {
      // TODO(Joban): show mode, tilt, distance, battery, target.
      statusEl.textContent = JSON.stringify(msg, null, 2);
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

// ---- Overlay -----------------------------------------------------------------

function resizeOverlay() {
  overlay.width = overlay.clientWidth;
  overlay.height = overlay.clientHeight;
}

function draw() {
  ctx.clearRect(0, 0, overlay.width, overlay.height);
  for (const b of latestBoxes.boxes) {
    const isTarget = b.id === latestBoxes.target_id;
    ctx.strokeStyle = isTarget ? "#2f6" : "#fc3";
    ctx.lineWidth = isTarget ? 3 : 2;
    ctx.strokeRect(b.x * overlay.width, b.y * overlay.height, b.w * overlay.width, b.h * overlay.height);
    ctx.fillStyle = ctx.strokeStyle;
    ctx.font = "14px monospace";
    ctx.fillText(`#${b.id}${isTarget ? " target" : ""}`, b.x * overlay.width + 4, b.y * overlay.height + 16);
  }
  requestAnimationFrame(draw);
}

// Click: send the click position (0-1) and the frame number currently on screen.
overlay.addEventListener("click", (event) => {
  const rect = overlay.getBoundingClientRect();
  send({
    type: "click",
    frame: latestBoxes.frame, // TODO(Joban): use the frame number of the video frame actually displayed
    x: (event.clientX - rect.left) / rect.width,
    y: (event.clientY - rect.top) / rect.height,
  });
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
    currentMode = button.dataset.mode;
    document.querySelectorAll("#controls button").forEach((b) => b.classList.toggle("active", b === button));
    sendSettings(currentMode);
  });
}
document.getElementById("set-distance").addEventListener("change", () => sendSettings(currentMode));
document.getElementById("person-height").addEventListener("change", () => sendSettings(currentMode));
setInterval(() => {
  if (socket && socket.readyState === WebSocket.OPEN) {
    sendSettings(currentMode);
  }
}, 500);
// ---- Fake boxes for working without the robot -------------------------------

function startFakeBoxes() {
  const start = performance.now();
  setInterval(() => {
    const t = (performance.now() - start) / 1000;
    const h = 0.6 + 0.15 * Math.sin(t / 2);
    const w = h * 0.35;
    latestBoxes = {
      frame: Math.floor(t * 30),
      target_id: 1,
      boxes: [
        { id: 1, x: 0.5 + 0.3 * Math.sin(t / 1.3) - w / 2, y: 0.5 - h / 2, w, h },
        { id: 2, x: (t / 10) % 1 * (1 - 0.1), y: 0.35, w: 0.1, h: 0.3 },
      ],
    };
  }, 1000 / 30);
}

window.addEventListener("resize", resizeOverlay);
resizeOverlay();
connect();
draw();
