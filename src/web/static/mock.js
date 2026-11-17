// mock.js - FAKE DATA for working on the webpage without the robot.
//
// Only used when the page is opened straight from disk (file://). When served
// by the robot, nothing in this file runs, and no box or video frame on the page
// is invented: it all comes from the robot over the WebSocket.

"use strict";

function startFakeBoxes(onBoxes) {
  const start = performance.now();
  setInterval(() => {
    const t = (performance.now() - start) / 1000;
    const h = 0.6 + 0.15 * Math.sin(t / 2);
    const w = h * 0.35;
    onBoxes({
      type: "boxes",
      frame: Math.floor(t * 30),
      target_id: 1,
      boxes: [
        { id: 1, x: 0.5 + 0.3 * Math.sin(t / 1.3) - w / 2, y: 0.5 - h / 2, w, h },
        { id: 2, x: (t / 10) % 1 * (1 - 0.1), y: 0.35, w: 0.1, h: 0.3 },
      ],
    });
  }, 1000 / 30);
}
