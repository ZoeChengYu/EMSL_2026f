/**
 * server.js - Remote Dual-Person Authorization Server
 *
 * Endpoints:
 *   GET  /api/auth/status     -> Polled by Qt application to check if remote user clicked "Authorize"
 *   POST /api/auth/request    -> Called by Qt app when user enters valid password & awaits remote approval
 *   POST /api/auth/authorize  -> Called by mobile web UI when family member clicks "Authorize"
 *   POST /api/auth/deny       -> Called by mobile web UI to deny / cancel authorization
 *   POST /api/auth/reset      -> Called by Qt app after vault unlocks or times out
 *   POST /api/system/status   -> Called by Qt app to sync live home status to mobile dashboard
 *   GET  /api/system/status   -> Polled by mobile web UI to show live home/sensor/AI status
 */

const express = require("express");
const path = require("path");

const app = express();
app.use(express.json());
app.use(express.static(path.join(__dirname, "public")));

const state = {
  auth: {
    pending: false,
    authorized: false,
    denied: false,
    requestedAt: null,
    authorizedAt: null,
    requester: "Living Room Console"
  },
  system: {
    mode: "HOME",
    vaultLocked: true,
    alarmActive: false,
    adcValue: 0,
    nightMode: false,
    aiBadgeDetected: false,
    aiMotionDetected: false,
    leds: [false, false, false, false],
    updatedAt: null
  }
};

// Qt polls this endpoint continuously
app.get("/api/auth/status", (req, res) => {
  res.json(state.auth);
});

// Qt calls this when local password is verified and remote confirmation is needed
app.post("/api/auth/request", (req, res) => {
  state.auth.pending = true;
  state.auth.authorized = false;
  state.auth.denied = false;
  state.auth.requestedAt = new Date().toISOString();
  state.auth.authorizedAt = null;
  console.log(`[AUTH] Remote authorization requested at ${state.auth.requestedAt}`);
  res.json({ ok: true, auth: state.auth });
});

// Mobile web page clicks "Authorize"
app.post("/api/auth/authorize", (req, res) => {
  state.auth.authorized = true;
  state.auth.denied = false;
  state.auth.pending = false;
  state.auth.authorizedAt = new Date().toISOString();
  console.log(`[AUTH] AUTHORIZED by remote device at ${state.auth.authorizedAt}`);
  res.json({ ok: true, auth: state.auth });
});

// Mobile web page clicks "Deny / Lock"
app.post("/api/auth/deny", (req, res) => {
  state.auth.authorized = false;
  state.auth.denied = true;
  state.auth.pending = false;
  state.auth.authorizedAt = null;
  console.log(`[AUTH] DENIED by remote device at ${new Date().toISOString()}`);
  res.json({ ok: true, auth: state.auth });
});

// Reset auth state after unlock or lock
app.post("/api/auth/reset", (req, res) => {
  state.auth.pending = false;
  state.auth.authorized = false;
  state.auth.denied = false;
  state.auth.requestedAt = null;
  state.auth.authorizedAt = null;
  res.json({ ok: true, auth: state.auth });
});

// Qt pushes live telemetry
app.post("/api/system/status", (req, res) => {
  const body = req.body || {};
  state.system = {
    ...state.system,
    ...body,
    updatedAt: new Date().toISOString()
  };
  res.json({ ok: true });
});

// Mobile web UI reads live telemetry
app.get("/api/system/status", (req, res) => {
  res.json({ auth: state.auth, system: state.system });
});

const PORT = process.env.PORT || 8080;
app.listen(PORT, "0.0.0.0", () => {
  console.log(`Alpha Smart Home Remote Auth Server listening on http://0.0.0.0:${PORT}`);
});
