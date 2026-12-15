// SPDX-License-Identifier: MIT
// Verra live page: draws the floor, the cells and the counters from the hub's feed (live or replay).
// Every number on this page comes from telemetry; nothing is hard-coded.
"use strict";
(function () {
  let CM = 0.5;                                     // grid cell, metres: from brain map.fixed.grid_m (v2.0: 0.75)
  // capture mode (film frames): ?capture=1&replay=<run>&t=<s>. Time comes from a virtual clock advanced by verra.advance(ms).
  const CAPTURE = new URLSearchParams(location.search).get("capture") === "1";
  // owner Dec 14: the agents' charts (Agents results, Engineer self-improvement) sit at the bottom of Analyze. Film capture keeps the old places.
  const AN_AGENTS = !CAPTURE;
  function anAgentsPlace() { if (!AN_AGENTS) return; const an = document.getElementById("an-left") || document.getElementById("an-run"), res = document.getElementById("ag-results"), si = document.getElementById("si"); if (!an) return;
    let h = document.getElementById("an-agents-h"); if (!h) { h = document.createElement("h3"); h.className = "an-grp"; h.id = "an-agents-h"; h.textContent = "What the AI agents changed"; }
    if (h.parentNode !== an || (res && res.parentNode !== an) || (si && si.parentNode !== an)) { an.append(h); if (res) an.append(res); if (si) an.append(si); const det = document.getElementById("an-platdet"); if (det && det.parentNode === an) an.append(det); } }
  function vtPlace() { if (!AN_AGENTS) return; const en = document.getElementById("m-engineer"), vt = document.getElementById("vt"); if (!en || !vt) return;
    const prob = document.getElementById("vt-prob"), after = prob && prob.parentNode === en ? prob : en.querySelector(".an-head");
    if (after && after.nextElementSibling !== vt) after.after(vt); }
  if (AN_AGENTS) { const b = document.querySelector('#modes button[data-m="agents"]'); if (b) b.hidden = true; }
  function logPlace() { if (!AN_AGENTS) return; const run = document.getElementById("an-run"), lg = document.querySelector(".an-log"); if (!run || !lg) return;   // owner Dec 14: charts left, What happened sidebar right
    document.body.classList.add("an2");
    let wrap = document.getElementById("an-2col"); if (!wrap) { wrap = document.createElement("div"); wrap.id = "an-2col"; wrap.className = "an-2col";
      const left = document.createElement("div"); left.id = "an-left"; const grid = document.createElement("div"); grid.id = "an-grid"; grid.className = "an-grid"; left.append(grid);
      const side = document.createElement("aside"); side.id = "an-side"; wrap.append(left, side); const figs = document.getElementById("an-figs"); (figs ? figs.after(wrap) : run.prepend(wrap));
      const det = document.createElement("details"); det.id = "an-platdet"; det.className = "an-platdet"; const sm = document.createElement("summary"); sm.textContent = "Platform details"; det.append(sm, Object.assign(document.createElement("div"), { className: "an-platdet-b" }));
      wrap._det = det;
      const fs = lg.querySelector(".feed-sel"); if (fs && !lg.querySelector(".feed-tg")) { const tg = document.createElement("button"); tg.type = "button"; tg.className = "chip feed-tg"; tg.textContent = "filters";
        tg.addEventListener("click", () => { lg.classList.toggle("fs-open"); tg.classList.toggle("sel"); }); const chips = lg.querySelector("#feed-chips"); if (chips) chips.append(tg); } }
    const grid = document.getElementById("an-grid"), left = document.getElementById("an-left"), side = document.getElementById("an-side");
    for (const [hid, label, box] of [["an-h-plat", "Platform", "plots"], ["an-h-pick", "Picking", "plots-pick"], ["an-h-floor", "Floor", "plots-floor"]]) {
      let h = document.getElementById(hid); if (!h) { h = document.createElement("h3"); h.id = hid; h.className = "an-grp"; h.textContent = label; }
      const b = document.getElementById(box); if (h.parentNode !== grid) grid.append(h); if (b && b.parentNode !== grid) grid.append(b); }
    const more = document.querySelector("#an-run > .an-more"); if (more) more.hidden = true;
    if (lg.parentNode !== side) side.append(lg);
    for (const id of ["an-agents-h", "ag-results", "si"]) { const el = document.getElementById(id); if (el && el.parentNode !== left) left.append(el); }
    const det = wrap._det || document.getElementById("an-platdet"); if (det && (det.parentNode !== left || left.lastElementChild !== det)) left.append(det);
    const late = document.getElementById("pl-late"), db = det && det.querySelector(".an-platdet-b"); const bp = document.getElementById("br-plat"); if (late && bp) { for (const o of bp.querySelectorAll(".plot")) if (o !== late) o.remove(); if (late.parentNode !== bp) bp.append(late); if (det) det.hidden = true; } else if (late && db && late.parentNode !== db) db.append(late); }
  anAgentsPlace(); logPlace(); setInterval(() => { anAgentsPlace(); logPlace(); vtPlace(); }, 1500);   // other blocks may build later and move these; put them back
  const CINEMA = CAPTURE && new URLSearchParams(location.search).get("cinema") === "1";      // full-frame 3D for the film
  const V2MODELS = new URLSearchParams(location.search).get("v2") !== "0";     // film/models_v2 everywhere (arm tip checked: 0.07 mm); ?v2=0 = the old models
  if (CINEMA) document.body.classList.add("cinema");
  let VCLOCK = 0;                                   // ms of virtual time since the run's first line
  const vnow = () => (CAPTURE ? VCLOCK : performance.now());
  const ARM = { H0: 0.55, L1: 0.80, L2: 0.70, L3: 0.22 };   // verra.h VR_ARM_* (v1.1)
  const STATE_NAMES = ["idle", "moving", "loading", "at a cell", "charging", "down", "stopped for a person"];
  const STATE_COL = ["#8a9794", "#257de0", "#f2a600", "#f47230", "#00b894", "#dc3c3d", "#f18a59"];   // DESIGN.md series + status
  // Organisers' rule (licence 4.6(i), Dec 13): no evaluation or comparison of QNX-provided software and no other OS on anything a
  // visitor or judge sees. The page shows measurements of OUR software only. ?internal=1 from the hub host shows the rest.
  const INTERNAL = new URLSearchParams(location.search).get("internal") === "1" && /^(10\.77\.0\.14|127\.0\.0\.1|localhost)$/.test(location.hostname);
  if (!INTERNAL) document.documentElement.classList.add("public");
  function cleanTxt(t) {               // text written by programs and agents, made fit to show: no tool or vendor names, no work folders, no OS claims
    if (t == null || INTERNAL) return t; return String(t)
      .replace(/,? ?(QNX reported it|the brain knew) [\d.]+ ms later/g, " (QNX told the brain)")   // public build: no timing of QNX itself
      .replace(/(?:\/tmp|\/home)\/[^\s\]\)"']*/g, "(work folder)")
      .replace(/claude[-_ ]?(?:opus|sonnet|haiku|fable)?[-_ ]?[\d.-]*/gi, "AI agent").replace(/\b(?:Opus|Sonnet|Haiku) \d[\d.]*/g, "AI agent").replace(/\bAnthropic\b/g, "")
      .replace(/\bLinux\b/g, "development build"); }
  const TARGETS = { "qnx-qemu": "QNX 8.0 in an emulator", "qnx-kvm": "QNX 8.0 in a virtual machine", "qnx-pi4": "QNX 8.0 on a Raspberry Pi 4", "qnx-pi5": "QNX 8.0 on a Raspberry Pi 5", "linux": INTERNAL ? "Linux" : "development build" };
  const $ = (id) => document.getElementById(id);

  // ------------------------------------------------------------------ state
  const S = {
    mode: "connecting", run: null, map: null, mapKey: "", robots: new Map(), totes: new Map(), bins: new Map(),
    skus: [], joints: new Map(), vision: new Map(), loop: new Map(), metric: null, helps: [], person: null,
    rx: 0, now: 0, lastBatchWall: 0, lastRxChangeWall: 0, sel: null, basket: [], replay: null, answers: new Map(),
    feed: [], t0rx: 0, tool: new Map(), helpBy: new Map(), sawException: false, held: new Map(),
    focus: null, cid: null, ulog: new Map(), traces: new Map(), routes: new Map(), watch: new Map(), watchDropped: null,
  };
  let es = null;
  const itemCache = new Map();                       // item id -> last known [item,kind,x,y,z,rz,sx,sy,sz] (attach may arrive after the bin update)

  // frame times as a visitor sees them: gaps between animation frames from 6 s to 36 s after the 3D view starts, and long tasks
  const FT = { gaps: [], last: 0, longN: 0, longMs: 0, t0: 0 };
  if (!CAPTURE) { const tick = (t) => { if (!FT.t0) FT.t0 = t; if (FT.last && t - FT.t0 > 6000 && t - FT.t0 < 36000 && document.visibilityState === "visible") FT.gaps.push(t - FT.last); FT.last = t; if (t - FT.t0 < 36500) requestAnimationFrame(tick); };
    requestAnimationFrame(tick);
    try { new PerformanceObserver((l) => { for (const e of l.getEntries()) { FT.longN++; FT.longMs += e.duration; } }).observe({ type: "longtask", buffered: false }); } catch (e) { /* no long-task timing in this browser */ } }
  window.__VERRA_FT = FT;
  // a pick program an arm switched off (cell skill strike / rollback / rearm, qnx3 Dec 13): per (cell, program); off from the rollback
  // until a rearm for the same cell and name, or until that cell's process restarts. The page never shows it as running there.
  const SKOFF = new Map(), SKSTRIKE = new Map();
  function skillOffEvent(e) {
    const key = e.cell + "|" + e.skill;
    if (e.ev === "strike") SKSTRIKE.set(key, { why: e.why, ms: e.ms, budget: e.budget_ms, strikes: e.strikes });
    else if (e.ev === "rollback") { const st = SKSTRIKE.get(key) || {}; SKOFF.set(key, { cell: e.cell, skill: e.skill, kind: e.kind, why: st.why || e.why, budget: st.budget, strikes: e.strikes || st.strikes, rx: e.rx }); }
    else if (e.ev === "rearm") SKOFF.delete(key);
    else if (e.ev === "plan") SKSTRIKE.delete(key);
  }
  // the live hub forwards the cell's plain-word traces (skill_strike / skill_rollback / skill_rearm), not its skill lines: read those too
  function skillTrace(e) {
    const m = /skill (\S+)/.exec(e.why || ""); if (!m) return; const why = String(e.why);
    const reason = /did not answer within|too slow|late/.test(why) ? "late" : /not running|no answer|did not reply/.test(why) ? "no_answer" : /outside|out of range|garbage|invalid/.test(why) ? "garbage" : /busy/.test(why) ? "busy" : null;
    const key = e.cell + "|" + m[1];
    if (e.ev === "skill_strike") { const o = SKSTRIKE.get(key); if (!o || !o.budget) SKSTRIKE.set(key, Object.assign({}, o, { why: reason || (o && o.why), budget: (/within (\d+) ms/.exec(why) || [])[1] })); }
    else if (e.ev === "skill_rollback") skillOffEvent({ cell: e.cell, skill: m[1], ev: "rollback", rx: e.rx, strikes: (/(\d+) times/.exec(why) || [])[1] });
    else if (e.ev === "skill_rearm") SKOFF.delete(key);
  }
  function skillOffClear(cell) { for (const k of [...SKOFF.keys()]) if (k.startsWith(cell + "|")) SKOFF.delete(k); for (const k of [...SKSTRIKE.keys()]) if (k.startsWith(cell + "|")) SKSTRIKE.delete(k); }
  function skillOff(cell, skill) { return skill && skill !== "builtin" ? SKOFF.get(cell + "|" + skill) || null : null; }
  function skillOffText(o) {
    const w = String(o.why || "");
    if (/late/.test(w)) return "switched off on this arm: it answered too slowly (" + (o.strikes || 3) + " times over " + (o.budget || 50) + " ms)";
    if (/no_answer|not running/.test(w)) return "switched off on this arm: it was not running";
    if (/garbage|out_of_range/.test(w)) return "switched off on this arm: it answered with moves outside the safe limits";
    if (/busy/.test(w)) return "switched off on this arm: it was busy and did not answer in time";
    return "switched off on this arm";
  }
  const SHB = { base: { lines_done: 0, orders_done: 0, orders_shipped: 0, exceptions: 0, lines_manual: 0 }, last: null, restocks: [] };
  // a late joiner learns which programs the arms switched off earlier in the run: each arm's whole-run log once, a few seconds apart
  if (!CAPTURE) setTimeout(() => { const run = "current"; let i = 0; const go = () => { const cl = S.map && (S.map.cells || [])[i++]; if (!cl || S.mode !== "live") return;
    fetch("api/unitlog?run=" + run + "&u=c" + cl.id).then((r) => r.ok ? r.json() : null).then((j) => { if (j && j.lines) for (const x of j.lines) if (/^skill_(strike|rollback|rearm)$/.test(x[1])) skillTrace({ cell: cl.id, ev: x[1], why: x[2], rx: x[0] }); }).catch(() => {});
    setTimeout(go, 2500); }; go(); }, 6000);
  const VIS_HIST = new Map(), VIS_BY_FRAME = new Map(), EVF = new Map();   // the cells' camera tries (vision events with a saved frame), for the engineer's evidence
  const RT = new Map();                              // tote -> latest brain retry event
  function reset() {
    if (gl3d && gl3d.resetState) gl3d.resetState();
    RT.clear(); try { SHAPE_C.clear(); } catch (e) { /* not set up yet */ } if (gl3d && gl3d.tagKeys) for (const k of gl3d.tagKeys()) gl3d.tag(k, null, null);
    S.brainStartRx = 0; S.restockPending = false; shiftReset(); SKOFF.clear(); SKSTRIKE.clear(); S.sixCells = null; S.toolRack = null; S.map = null; S.mapKey = ""; S.robots.clear(); S.totes.clear(); S.bins.clear(); S.ulog.clear(); S.personStopM = 0; S.personStopAt = 0; S.contacts = []; S.contactN = 0; S.touchN = 0; S.loadLine = null; S.skus = []; S.joints.clear();
    S.vision.clear(); S.loop.clear(); S.metric = null; S.helps = []; S.person = null; S.feed = []; S.answers.clear();
    $("feed").textContent = ""; staticLayer = null; $("truth").hidden = true; $("floor-empty").hidden = false;
    if (!gl3dLoading) $("floor-empty").textContent = S.mode === "replay" ? "Loading the recording..." : WAIT_TXT; S.agent = null; agShown = ""; codeFor = null; S.held.clear(); S.traces.clear(); S.routes.clear(); S.watch.clear();
  }

  function apply(b, isSnap) {
    const wall = vnow();
    if (b.rx && b.rx !== S.rx) { S.lastRxChangeWall = wall; }
    if (b.rx) { S.rx = b.rx;
      // the hub's receive clock (ns) -> page clock (ms): the smallest offset seen, relaxing 1 ms/s so drift is followed
      const cand = wall - b.rx / 1e6; S.rxOff = S.rxOff == null || cand < S.rxOff ? cand : S.rxOff + Math.min(cand - S.rxOff, 0.001 * Math.max(0, wall - (S.rxOffT || wall))); S.rxOffT = wall;
      S.poseTs = b.rx / 1e6 + S.rxOff; }
    if (b.now) S.now = b.now;
    S.lastBatchWall = wall;
    if (b.map) setMap(b.map);
    if (b.robots) for (const r of b.robots) setRobot(r[0], r[1], r[2], r[3], r[4], r[5], wall, true);
    if (b.rs) for (const r of b.rs) { const o = S.robots.get(r[0]); if (o) { o.st = r[1]; o.tote = r[2]; } else { setRobot(r[0], 0, 0, 0, r[1], r[2], wall, true); S.robots.get(r[0]).nopose = true; } }   // no pose yet: not drawn
    if (b.rp) for (let i = 0; i + 3 < b.rp.length; i += 4) {
      const o = S.robots.get(b.rp[i]);
      setRobot(b.rp[i], b.rp[i + 1] / 100, b.rp[i + 2] / 100, b.rp[i + 3] / 100, o ? o.st : 0, o ? o.tote : 0, wall, false);
    }
    if (b.totes) for (const t of b.totes) { const o = S.totes.get(t[0]); if (o && o[3] === 5 && t[3] !== 5 && t[0] >= 5000 && S.bins.has(t[0])) S.bins.set(t[0], []); }
    if (b.totes) { if (!isSnap || CAPTURE) storyTotes(b.totes); else for (const t of b.totes) STORY.lastWhere.set(t[0], t[3]); for (const t of b.totes) S.totes.set(t[0], t); }
    if (b.bins) for (const k in b.bins) { S.bins.set(+k, b.bins[k]);
      for (const it of b.bins[k] || []) { itemCache.set(it[0], it); if (itemCache.size > 3000) itemCache.delete(itemCache.keys().next().value); } }
    if (b.skus) { S.skus = b.skus; renderSkus(); }
    if (b.joints) for (const k in b.joints) { const jj = b.joints[k]; S.joints.set(+k, jj);
      if (jj && /^baby/.test(jj.arm || "")) { if (!S.sixCells) S.sixCells = new Set(); if (!S.sixCells.has(+k)) { S.sixCells.add(+k); if (S.toolRack) S.toolRack.delete(+k); } } }   // a new arm: a rack seen before it is stale
    if (b.vision) for (const k in b.vision) S.vision.set(+k, b.vision[k]);
    if (b.loop) for (const k in b.loop) { const old = S.loop.get(+k), nw = b.loop[k];
      if (old && nw && nw.ticks != null && old.ticks != null && nw.ticks + 50 < old.ticks) skillOffClear(+k);   // the cell process restarted: it starts with nothing switched off
      S.loop.set(+k, nw); }
    if (b.metric) { epochTrack(b.metric); S.metric = b.metric; renderKpis(); }
    if (b.helps) { S.helps = b.helps; renderHelp(); }
    if ("person" in b) S.person = b.person;
    if (b.person_stop_at > 0) S.personStopAt = b.person_stop_at;
    if (b.agent) { S.agent = b.agent; renderAgent(); }
    if (b.cases) { S.cases = JSON.parse(JSON.stringify(b.cases)); if (S.pageMode === "agents") renderAgents(); }
    if (b.cid) S.cid = b.cid;
    if (b.stats) { STATSD = b.stats; window.__VERRA_STATS = STATSD; }   // read-only hook for the Brain tab
    if (b.tote_size) S.toteSize = b.tote_size;
    if (b.skus_meta && b.skus_meta.zfloor != null) S.zfloor = b.skus_meta.zfloor;
    if (b.traces) { for (const k in b.traces) { S.traces.set(k, b.traces[k]); for (const x of b.traces[k] || []) if (typeof x.why === "string") { ulogAdd(k, [x.rx, x.ev || "", x.why]); if (x.src === "brain") ulogAdd("b", [x.rx, x.ev || "", x.why]); } }   // replay snapshot
      if (isSnap && S.focus) setTimeout(loadUnitLog, 0); }
    if (b.tr) for (const x of b.tr) { const k = x.robot != null ? "r" + x.robot : "c" + x.cell; const l = S.traces.get(k) || []; l.push(x); if (l.length > 30) l.shift(); S.traces.set(k, l);
      if (typeof x.why === "string") { ulogAdd(k, [x.rx, x.ev || "", x.why]); if (x.src === "brain") ulogAdd("b", [x.rx, x.ev || "", x.why]); }   // owner Dec 14: the brain shows its own log
      // a robot stopped for a person (brain trace "robot N stopped: a person is D m away"): its stop light shows for 2 s
      // brain traces stop_person / go_person: the light stays on from the stop until the robot goes on (at most 30 s)
      if (x.robot != null && (x.ev === "go_person" || /goes on: the person/.test(x.why || ""))) { const r = S.robots.get(x.robot); if (r) r.pstopUntil = 0; }
      else if (x.robot != null && typeof x.why === "string" && /person/.test(x.why) && /stop|wait|hold|brak/.test(x.why + " " + (x.ev || ""))) { const r = S.robots.get(x.robot); if (r) r.pstopUntil = (x.rx || S.rx) + 30e9;
        const dm = /a person is ([0-9.]+) m away/.exec(x.why); if (dm) S.personStopM = Math.max(S.personStopM || 0, +dm[1]); } }   // the distance the brain really stops at
    if (b.routes) for (const k in b.routes) S.routes.set(+k, b.routes[k]);
    if (b.wl) for (const x of b.wl) S.watch.set(x.robot != null ? "r" + x.robot : "c" + x.cell, x);
    if (b.ev) for (const e of b.ev) { onEvent(e, isSnap); logTap(e); }
    if (b.t_s != null && S.replay) S.replay.t = b.t_s;
    if (b.scn_wait != null && b.scn_wait !== S.scnWait) { S.scnWait = b.scn_wait; syncApply(); }
  }

  // Robots look driven: the drawn body follows the reported pose like a vehicle - it turns to face where it goes before
  // it drives, speeds up and slows down within a limit, and never slides sideways. Reports are the truth; the drawing
  // only eases between them (qnx2 adds acceleration and turning to the robot's own loop; then the two agree).
  // the drawing's anti-overlap guard is off for the stress runs (Fable: robots drawn exactly where the brain puts them) or with &guard=0
  function noGuard() { return /stress/.test(S.run || "") || new URLSearchParams(location.search).get("guard") === "0"; }
  // the drawn robot plays the brain's reports PLAYOUT_MS behind (live: batches arrive every ~100 ms with jitter; a delay of
  // 3-4 batches lets every frame interpolate between two real reports, so nothing ever stops-and-goes or jumps). Capture: the
  // virtual clock feeds reports exactly on time, the same delay keeps the film identical to the live look.
  const PLAYOUT_MS = new URLSearchParams(location.search).has("playout") ? +new URLSearchParams(location.search).get("playout") : 350;   // ?playout=0 for an A/B measurement
  const DRIVE = { vmax: 3.2, acc: 3.0, wmax: 7.0, corner: 0.35, start: 0.10, snap: 3.0 };   // quick turns: a slow spin sweeps into neighbours
  function setRobot(id, x, y, h, st, tote, wall, jump) {
    const old = S.robots.get(id);
    const o = old || { id, d: null, q: [], dx: drive };
    if (o.nopose) { o.nopose = false; jump = true; }            // first real pose: appear there, do not drive from (0,0)
    if (old) { o.px = old.x; o.py = old.y; o.ph = old.h; o.pt = old.t; }
    o.x = x; o.y = y; o.h = h; o.st = st; o.tote = tote; o.t = wall;
    // playout buffer: each report kept with the time the hub received it (not when the browser got the batch, which comes in
    // bursts); the robot is drawn PLAYOUT ms in the past, interpolated between the two reports around that time
    const ts = S.poseTs != null ? S.poseTs : wall; if (!o.buf || jump) o.buf = [];
    const lb = o.buf[o.buf.length - 1];
    if (lb && Math.hypot(x - lb[1], y - lb[2]) > 3) o.buf = [];          // a restart or a seek: no slide across the floor
    const lb2 = o.buf[o.buf.length - 1];
    // after standing still (no report for a while) motion starts one report interval before this report, not at the old one
    if (lb2 && ts - lb2[0] > 300 && Math.hypot(x - lb2[1], y - lb2[2]) > 0.005) o.buf.push([ts - 120, lb2[1], lb2[2], lb2[3]]);
    const lb3 = o.buf[o.buf.length - 1];
    if (!lb3 || ts > lb3[0] + 0.5) o.buf.push([ts, x, y, h]); else { lb3[1] = x; lb3[2] = y; lb3[3] = h; }
    if (o.buf.length > 40) o.buf.splice(0, o.buf.length - 40);
    if (!old || jump || !o.d) { o.d = { x, y, h, v: 0, t: wall }; o.q = []; }
    else { const L = o.q.length ? o.q[o.q.length - 1] : o.d;
      if (Math.hypot(x - L.x, y - L.y) > 0.02) {
        // robots drive on grid axes: two reports that differ in x AND y straddle a corner the brain turned at a cell centre;
        // put that corner back instead of cutting across it (a cut corner ran robots and their totes through rack posts)
        const dx = x - L.x, dy = y - L.y;
        if (Math.abs(dx) > 0.03 && Math.abs(dy) > 0.03) { const P = o.q.length > 1 ? o.q[o.q.length - 2] : null;
          const alongX = P ? Math.abs(L.x - P.x) >= Math.abs(L.y - P.y) : Math.abs(Math.cos(o.d.h)) > 0.7;
          o.q.push(alongX ? { x, y: L.y } : { x: L.x, y }); }
        o.q.push({ x, y }); }
      if (o.q.length > 64) o.q.splice(0, o.q.length - 64); }
    S.robots.set(id, o);
  }
  function angd(a) { while (a > Math.PI) a -= 2 * Math.PI; while (a < -Math.PI) a += 2 * Math.PI; return a; }
  // The drawn robot drives along the reported positions, in order, like a vehicle: it slows to a stop before a corner,
  // turns on the spot, then speeds up again; it never moves sideways. Reports stay the truth: it only trails them.
  function drive(wall) {
    const d = this.d, q = this.q;
    {
      // Drawn pose = the brain's reports, interpolated between the last two (never more than one report behind, so robots
      // are never drawn closer together than the brain put them, and nothing ever has to jump to catch up). Two reports
      // that differ in x and y straddle a grid corner: the path goes through that corner. Heading: the direction of travel
      // on the current leg while moving (no sideways sliding); standing, it turns to the reported heading.
      if (!d) return { x: this.x, y: this.y, h: this.h };
      const B = this.buf || [], T = wall - PLAYOUT_MS;
      let i = B.length - 1; while (i > 0 && B[i][0] > T) i--;
      const A0 = B[i] || [wall, this.x, this.y, this.h], B0 = B[i + 1] || A0;
      const k = B0 === A0 ? 1 : Math.max(0, Math.min(1, (T - A0[0]) / (B0[0] - A0[0] || 1)));
      const ax = A0[1], ay = A0[2], bx = B0[1], by = B0[2]; const phRef = A0[3];
      let px = bx, py = by, mv = null;
      if (Math.abs(bx - ax) > 0.03 && Math.abs(by - ay) > 0.03) {
        const alongX = phRef != null ? Math.abs(Math.cos(phRef)) > 0.7 : true, cx = alongX ? bx : ax, cy = alongX ? ay : by;
        const l1 = Math.hypot(cx - ax, cy - ay), l2 = Math.hypot(bx - cx, by - cy), L = l1 + l2, s0 = k * L;
        if (s0 <= l1) { px = ax + (cx - ax) * (s0 / (l1 || 1)); py = ay + (cy - ay) * (s0 / (l1 || 1)); mv = [cx - ax, cy - ay]; }
        else { const f = (s0 - l1) / (l2 || 1); px = cx + (bx - cx) * f; py = cy + (by - cy) * f; mv = [bx - cx, by - cy]; }
      } else { px = ax + (bx - ax) * k; py = ay + (by - ay) * k; if (Math.hypot(bx - ax, by - ay) > 0.01 && k < 1) mv = [bx - ax, by - ay]; }
      const hRep = B0[3] != null ? B0[3] : this.h;
      let want = mv ? Math.atan2(mv[1], mv[0]) : hRep;
      if (mv && Math.abs(angd(want - hRep)) > 2.4) want = angd(want + Math.PI);    // reversing: keep the body's heading
      const dt2 = Math.max(0, Math.min(0.2, (wall - (d.t || wall)) / 1000)); const e = angd(want - d.h); d.h = angd(d.h + Math.sign(e) * Math.min(Math.abs(e), 12 * dt2 + (dt2 === 0 ? 0 : 0)));
      d.x = px; d.y = py; d.t = wall; q.length = 0; return d;
    }
    if (!d) return { x: this.x, y: this.y, h: this.h };
    let dt = (wall - d.t) / 1000;
    if (dt <= 0) return d;
    if (dt > 1.5 || Math.hypot(this.x - d.x, this.y - d.y) > DRIVE.snap) { d.x = this.x; d.y = this.y; d.h = this.h; d.v = 0; d.t = wall; q.length = 0; return d; }   // a seek or a restart: jump
    d.t = wall;
    while (dt > 0) {
      const st = Math.min(dt, 0.02); dt -= st;
      while (q.length && Math.hypot(q[0].x - d.x, q[0].y - d.y) < 0.005) q.shift();
      if (!q.length) {                                                     // standing: face the reported heading
        d.v = 0; const e = angd(this.h - d.h); d.h = angd(d.h + Math.sign(e) * Math.min(Math.abs(e), DRIVE.wmax * st)); continue;
      }
      // never trail the brain far: the path still to drive (to the newest report) sets the pace; past 1.2 m the oldest corners are cut
      let rem = Math.hypot(q[0].x - d.x, q[0].y - d.y); for (let i = 1; i < q.length; i++) rem += Math.hypot(q[i].x - q[i - 1].x, q[i].y - q[i - 1].y);
      while (rem > 3.0 && q.length > 1) { const a0 = q.shift(); rem -= Math.hypot(q[0].x - a0.x, q[0].y - a0.y); d.x = a0.x; d.y = a0.y; d.h = Math.atan2(q[0].y - a0.y, q[0].x - a0.x); }
      const hurry = Math.min(4, Math.max(1, rem / 0.35));                    // behind: drive and turn faster, up to 4x
      const ex = q[0].x - d.x, ey = q[0].y - d.y, seg = Math.hypot(ex, ey), dir = Math.atan2(ey, ex);
      let face = dir, back = 1;
      if (d.v < 0.05 && seg < 1.0 && Math.abs(angd(dir - d.h)) > 2.6) { face = angd(dir + Math.PI); back = -1; }   // a short reverse (out of a dock)
      const err = angd(face - d.h);
      d.h = angd(d.h + Math.sign(err) * Math.min(Math.abs(err), DRIVE.wmax * hurry * st));
      // distance to the next stop: the end of the reports or a corner sharper than DRIVE.corner
      let stop = seg, px = q[0].x, py = q[0].y, pa = dir;
      for (let i = 1; i < q.length; i++) { const a2 = Math.atan2(q[i].y - py, q[i].x - px); if (Math.abs(angd(a2 - pa)) > DRIVE.corner) break; stop += Math.hypot(q[i].x - px, q[i].y - py); px = q[i].x; py = q[i].y; pa = a2; }
      let vdes = Math.min(DRIVE.vmax * hurry, Math.sqrt(2 * DRIVE.acc * hurry * stop));
      const gate = d.v < 0.3 ? DRIVE.start : DRIVE.corner;                // from standstill: face the way first
      if (Math.abs(err) > gate) vdes = 0;                                  // turn on the spot first
      d.v += Math.max(-DRIVE.acc * 2 * st, Math.min(DRIVE.acc * st, vdes - d.v));
      if (Math.abs(err) > gate) d.v = Math.min(d.v, 0.15);
      const step = Math.min(seg, Math.max(0, d.v) * st * Math.max(0, Math.cos(err)));
      if (step > 0) { d.x += ex / seg * step; d.y += ey / seg * step; }
      void back;
    }
    return d;
  }

  function setMap(m) {
    const key = m.w + "x" + m.h + ":" + (m.rows || []).join("") + ":" + JSON.stringify(m.cells || []);
    for (const cl of m.cells || []) if (Array.isArray(cl.arm_base) && !cl.dock_base) { cl.dock_base = cl.base; cl.base = cl.arm_base; }   // v2.2: the arm stands at arm_base, the cell frame's origin
    S.map = m; window.VERRA_MAP = m; window.__VERRA_S = S;   // read-only hook for smoothness measurements
    const g = m.fixed && +m.fixed.grid_m; if (g > 0 && g !== CM) { CM = g; staticLayer = null; ISO.layer = null; }
    if (key !== S.mapKey) { S.mapKey = key; staticLayer = null; }
    const tgt = TARGETS[m.target] || ("unknown target: " + m.target);
    const stmt = { "qnx-qemu": "Running on QNX 8.0 (in an emulator)", "qnx-kvm": "Running on QNX 8.0 (virtual machine)", "qnx-pi4": "Running on QNX 8.0 (Raspberry Pi 4)", "qnx-pi5": "Running on QNX 8.0 (Raspberry Pi 5)", "linux": !INTERNAL ? "Running on a development build" : "Running on Linux (development build)" }[m.target] || ("Running on " + tgt);
    $("target").textContent = stmt;
    $("truth-target").textContent = stmt.replace("Running on", "The control software runs on");
    const ban = $("banner");
    { const tr = $("truth"), tx = truthText(); if (tr && tr.firstChild && tr.firstChild.nodeType === 3 && tr.firstChild.nodeValue !== tx) tr.firstChild.nodeValue = tx; }   // owner Dec 14: say what is real
    $("truth").hidden = !!m.synthetic;            // with the generator nothing real runs: the sentence would be false
    if (m.synthetic) { ban.hidden = false; ban.textContent = "SYNTHETIC TEST DATA - this feed comes from a generator used to build the page, not from the robots' software. Its numbers mean nothing."; }
    else ban.hidden = true;
    $("floor-empty").hidden = true;
    renderCellsDom(); renderSetup(); renderPresets();
  }

  // ------------------------------------------------------------------ events -> feed
  function skuName(s) { const k = S.skus.find((x) => x.sku === s); return k ? k.name : "SKU " + s; }
  // Start over (v2.1): the button shows only when the brain lists "reset"; one press per 60 s for everyone (the hub enforces it)
  let resetLockUntil = 0;
  // owner Dec 14 ("stutters"): set each property only when it changes, and keep both hidden on the Pi floor (its hub refuses them
  // for visitors) - before, this un-hid them every second and another timer hid them again, so the Send command list jumped
  const setIf = (el, k, v) => { if (el[k] !== v) el[k] = v; };
  // owner Dec 14: "say whats real qnx on rasberry pi controlling bots and vision etc"
  function truthText() { const m = S.map || {}, t = m.target || "", nr = m.robots || 60, na = m.ncells || 8;
    const where = /pi5/.test(t) ? "QNX 8.0 on a Raspberry Pi 5" : /pi4/.test(t) ? "QNX 8.0 on a Raspberry Pi 4" : /qnx/.test(t) ? "QNX 8.0" : "";
    return where ? "Real: " + where + " runs the brain, a control process for each of the " + nr + " robots, and the " + na + " arms with their vision (finding the grasp in each camera picture). Simulated: robot bodies, camera pictures, items and physics."
      : "Real: our control software. Simulated: robot bodies, camera pictures, items and physics."; }
  function syncReset() { const pi = /pi5/.test((S.map && S.map.target) || "");
    const sw = $("w-start"); if (sw) { const supS = S.map && Array.isArray(S.map.commands) && S.map.commands.includes("start"); setIf(sw, "hidden", pi || !(supS && S.parked && S.mode === "live")); }
    const b = $("w-reset"); if (!b) return; const sup = S.map && Array.isArray(S.map.commands) && S.map.commands.includes("reset");
    setIf(b, "hidden", pi || !sup || S.mode !== "live"); const left = Math.ceil((resetLockUntil - Date.now()) / 1000);
    setIf(b, "disabled", left > 0); setIf(b, "textContent", left > 0 ? "Start over (" + left + " s)" : "Start over"); }
  setInterval(syncReset, 1000);
  $("w-start").addEventListener("click", () => { $("w-start").disabled = true; setTimeout(() => { $("w-start").disabled = false; }, 5000); cmd({ cmd: "start" }, "Work starts: robots leave parking one by one."); });
  $("w-reset").addEventListener("click", () => { resetLockUntil = Date.now() + 60000; syncReset(); cmd({ cmd: "reset" }, "Starting over: the robots drive back to parking."); });
  function parkedBanner() { if (!S.parked || S.mode !== "live" || CAPTURE) return;    // a recording plays its own story: no live prompt over it const left = S.autoAt ? Math.max(0, Math.ceil((S.autoAt - Date.now()) / 1000)) : 0;
    showResetBanner(S.restock && S.restock.phase === "done" ? "Shelves restocked. Work starts again by itself" + (S.autoAt ? " in " + left + " s" : "") + "." : "All robots are in parking. Press Start work to begin" + (S.autoAt ? " - starts by itself in " + left + " s" : "") + "."); }
  setInterval(parkedBanner, 1000);
  function showResetBanner(t) { const b = $("reset-banner"); b.textContent = t; b.hidden = false; }
  function hideResetBanner() { $("reset-banner").hidden = true; }
  // after a start or a reset the floor stays behind a cover ("Loading the floor") until the world has announced every stock tote
  // (world preloaded), at most 35 s; then the floor shows with every tote's real contents, nothing swapped in view
  let loadCoverT = null;
  function floorLoading(on) { if (on && !(S.mode === "live" && !CAPTURE && S.map && Array.isArray(S.map.commands) && S.map.commands.includes("reset"))) return;   // v2.1 floors only, live only
    const w = $("gl-wrap"); clearTimeout(loadCoverT); w.classList.toggle("loading-floor", on); const b = $("reset-banner");
    if (on) { b.textContent = "Loading the floor"; b.hidden = false; loadCoverT = setTimeout(() => floorLoading(false), 35000); } else if (b.textContent === "Loading the floor") b.hidden = true; }
  function resetFade() { const w = $("gl-wrap"); w.classList.add("fading"); setTimeout(() => w.classList.remove("fading"), 1200); }   // out in 0.2 s, held while the restarted brain re-sends the floor, back in
  // shelved totes on their way back to the arm that could not pick them (brain retry {tote, sku, kind, robot, arm, state}):
  // a tag rides on the tote, the arm wears "retry with <program>" until the tote is picked or given up
  setInterval(() => { if (RT.size) retryTags(); }, 1000);
  function retrySeen(e) { RT.set(e.tote, { ...e }); retryTags(); }
  function retryProgram(kind) { let best = null; for (const c of Object.values(S.cases || {})) { const o = c.events.find((x) => x.stage === "opened"); if (kind && o && o.kind !== kind) continue; const p = progOf(c); if (p) best = p; } if (!best && kind && S.skillKind && S.skillKind.get(kind)) best = S.skillKind.get(kind); if (!best && kind) { const sk = skillsFor(kind); best = sk.length ? sk[sk.length - 1] : null; } return best; }
  function retryTags() {
    if (!gl3d || !gl3d.tag) return; const armsBusy = new Map();
    for (const [tote, e] of RT) { const st = String(e.state || ""), fin = st === "picked" || st === "failed"; const okd = st === "picked";
      if (fin && S.rx && e.rx && S.rx - e.rx > 15e9) { gl3d.tag("rt" + tote, null, null); continue; }   // the result shows 15 s, then the tag goes
      gl3d.tag("rt" + tote, "tote:" + tote, okd ? "Tote " + tote + ": picked" : st === "failed" ? "Tote " + tote + ": the arm could not pick it" : st === "at_arm" ? "Shelved tote " + tote + " · at arm " + e.arm : "Shelved tote " + tote + " · back to arm " + e.arm, okd ? "ok" : "");
      if (!fin && e.arm != null) armsBusy.set(e.arm, retryProgram(e.kind)); }
    for (const k of gl3d.tagKeys()) if (/^arm/.test(k) && !armsBusy.has(+k.slice(3))) gl3d.tag(k, null, null);
    for (const [arm, pg] of armsBusy) gl3d.tag("arm" + arm, "arm" + arm, pg && !skillOff(arm, pg) ? "retry with " + pg : pg ? "retry with the built-in program (" + pg + " switched off here)" : "retry", "arm", 0.5);
  }
  // a restock whose brain restarts without "reset done / working" (seen live Dec 13, epoch 1): the first new order after it ends the
  // restock on the page - banner off, one plain log line - and a banner never stays longer than max_s + 90 s
  function restockEnded(e) {
    if (!S.restock || S.restock.phase !== "returning") return null;
    if (e.k === "order" && e.ev === "new" && e.src === "brain") { S.restock.phase = "working"; { const r = SHB.restocks[SHB.restocks.length - 1]; if (r && !r.end) r.end = e.rx; } hideResetBanner(); S.restockPending = false; return "Work starts again with full shelves: robots leave parking"; }
    return null;
  }
  setInterval(() => { if (S.restock && S.restock.phase === "returning" && S.rx && S.restock.rx && S.rx - S.restock.rx > 120e9) { S.restock.phase = "stale"; hideResetBanner(); } }, 5000);
  function onEvent(e, isSnap) {
    if (e.k === "trace" && e.src === "cell" && e.cell != null && /^skill_(strike|rollback|rearm)$/.test(e.ev || "")) skillTrace(e);
    { const t2 = restockEnded(e); if (t2 && !isSnap) { const li = document.createElement("li"); const a = document.createElement("span"); a.className = "ft"; a.textContent = S.t0rx ? fmtT((e.rx - S.t0rx) / 1e9) : ""; const b = document.createElement("span"); b.textContent = t2; li.append(a, b); li.dataset.f = "rob"; li.hidden = !feedShow(li); $("feed").prepend(li); } }
    let txt = null, cls = "";
    switch (e.k) {
      case "order":
        if (e.ev === "new" && (e.line === 0 || Array.isArray(e.lines))) txt = "New order " + e.order + (Array.isArray(e.lines) ? ": " + e.lines.map(skuName).join(", ") : "");
        else if (e.ev === "line_assigned") txt = "Order " + e.order + " line " + (e.line + 1) + " (" + skuName(e.sku) + "): robot " + e.robot + " to cell " + e.cell;
        else if (e.ev === "line_exception" || e.ev === "line_manual") { if (e.ev === "line_manual" && S.sawException) break; if (e.ev === "line_exception") S.sawException = true;
          txt = "Order " + e.order + " line " + (e.line + 1) + " (" + skuName(e.sku) + "): no robot could pick it - tote parked on the exception shelf"; cls = "k-down"; }
        else if (e.ev === "done") txt = "Order " + e.order + " complete";
        break;
      case "pick": if (e.cell != null && e.task != null) (S.pickTask || (S.pickTask = new Map())).set(e.cell, e.task); if (e.tool) S.tool.set(e.cell, e.tool); if (e.cell != null) (S.pickAt || (S.pickAt = new Map())).set(e.cell, e.rx || S.rx);
        txt = "Cell " + e.cell + (e.ok ? " picked item " + e.item : " could not pick") + " - layer " + e.layer + (e.tool ? " (" + e.tool + ")" : "") + (e.skill && e.skill !== "builtin" ? " with " + e.skill : ""); break;
      case "help_answer": S.helpBy.set(e.req, e.by); break;
      case "tool": if (e.cell != null && e.tool) S.tool.set(e.cell, e.tool); if (e.cell != null && Array.isArray(e.rack) && (!S.sixCells || !S.sixCells.size || S.sixCells.has(e.cell))) (S.toolRack || (S.toolRack = new Map())).set(e.cell, e.rack); break;
      case "case": case "say": if (e.src === "agent") caseAdd(e); break;
      case "vision": if (e.src === "cell" && e.cell != null) { S.vision.set(e.cell, e);
          if (e.frame) { const L = VIS_HIST.get(e.cell) || []; L.push(e); if (L.length > 60) L.shift(); VIS_HIST.set(e.cell, L); VIS_BY_FRAME.set(e.frame, e); if (VIS_BY_FRAME.size > 600) VIS_BY_FRAME.delete(VIS_BY_FRAME.keys().next().value); } } break;   // every try sends one: the live hub forwards it as an event, not in the floor batch
      case "retry": if (e.src === "brain" && e.tote != null) { retrySeen(e); const st = String(e.state || "");
          txt = "Tote " + e.tote + (e.sku != null ? " (" + skuName(e.sku) + ")" : "") + ": " + (st === "picked" ? "picked at arm " + e.arm : st === "failed" ? "the arm could not pick it" : st === "at_arm" ? "back at arm " + e.arm : "the tote went back to the same arm" + (e.arm != null ? " (arm " + e.arm + ")" : "") + (e.robot != null ? ", robot " + e.robot : "")); } break;
      case "reset": if (e.src === "brain") {             // Start over / restock: banner while robots drive home, a fade covers the restart
          const rs = e.by === "restock", label = rs ? "Restocking the shelves" : "Starting over";
          if (rs) { S.restock = { phase: e.phase, rx: e.rx || S.rx }; S.restockPending = true;
            if (e.phase === "returning" && !SHB.restocks.some((r) => r.rx === e.rx)) SHB.restocks.push({ rx: e.rx || S.rx, epoch: e.epoch, end: null }); }
          else if (e.phase === "done") shiftReset();                           // Start over: a new shift
          if (e.phase === "done" && !isSnap) for (const id of [...S.totes.keys()]) if (id >= 5000) { S.totes.delete(id); S.bins.delete(id); }   // new epoch: order tote ids restart at 5000   // the brain restarts after a restock: same shift
          const fresh = !isSnap || !S.rx || !e.rx || S.rx - e.rx < 180e9;            // a viewer who joins mid-restock sees the banner too
          if (e.phase === "returning") { if (fresh) showResetBanner(rs ? "Stock is low: the robots drive back to parking while the shelves are restocked" : label + ": robots returning to parking");
            txt = rs ? "Stock is low: robots drive back to parking so the shelves can be restocked" : label + ": robots return to parking (at most " + (e.max_s || 30) + " s)"; }
          else if (e.phase === "done") { hideResetBanner(); S.parked = !!e.waiting || (S.map && Array.isArray(S.map.commands) && S.map.commands.includes("start")); syncReset();
            S.autoAt = S.parked && e.auto_s ? Date.now() + e.auto_s * 1000 : 0;          // brain starts by itself after auto_s if nobody presses
            if (S.parked && fresh) parkedBanner();
            txt = rs ? "Shelves restocked: every robot is in parking" + (S.parked ? "; work starts again by itself" + (e.auto_s ? " in " + e.auto_s + " s" : "") : "") : label + ": all robots in parking" + (S.parked ? ", waiting for Start work" : ""); }
          else if (e.phase === "working" || e.phase === "started") { S.parked = false; S.autoAt = 0; hideResetBanner(); syncReset(); txt = rs ? "Work starts again with full shelves: robots leave parking" : "Work starts" + (e.auto ? " by itself (nobody pressed Start work)" : "") + ": robots leave parking"; } } break;
      case "shift_base": if (e.src === "page" && e.base) { for (const k in SHB.base) if (e.base[k] != null) SHB.base[k] = e.base[k]; SHB.last = e.last || null; if (Array.isArray(e.restocks)) SHB.restocks = e.restocks.slice(); } break;   // a slice restates the shift totals so far
      case "restock": if (e.src === "brain" || e.src === "world") txt = "Shelves restocked" + (e.totes != null ? ": " + e.totes + " totes filled" : ""); break;
      case "scenario_refused": if (e.src === "world") { txt = "The world did not change floor: it still runs " + String(e.scenario || "?").replace(/_/g, " ") + " (" + (e.why || "refused") + ")"; cls = "k-down";
          const r2 = $("fd-reason"); if (r2) r2.textContent = "The world refused the new floor: it still runs " + String(e.scenario || "?").replace(/_/g, " ") + ". Robots and goods no longer match until the floor is restarted by an operator."; } break;
      case "preloaded": if (e.src === "world") { floorLoading(false); txt = "The world has announced every stock tote (" + (e.totes != null ? e.totes : "all") + ")"; } break;
      case "start": if (e.src === "brain") { if (e.orig_rx) S.brainStartRx = e.orig_rx;                 /* a slice restates the shift start (orig_rx) */
        else if (!S.restockPending) { S.brainStartRx = e.rx || S.rx; shiftReset(); }   /* a new shift: the latest brain start that does not follow a restock */
        S.restockPending = false; if (!isSnap) floorLoading(true);
        if (!isSnap) for (const id of [...S.totes.keys()]) if (id >= 5000) { S.totes.delete(id); S.bins.delete(id); } } break;   // a new brain epoch numbers order totes from 5000 again
      case "visit": if (e.src === "brain") txt = "Arm " + e.arm + ": robot " + e.robot + "'s tote " + e.tote + " left after " + e.picks + " pick" + (e.picks === 1 ? "" : "s") + (e.s != null ? " in " + fmtN(e.s) + " s" : ""); break;
      case "collision": case "contact": {                // brain collision {a, b, d, xa, ya, xb, yb}: two robot centres within 0.70 m (stress runs)
        const ids = [e.a != null ? e.a : e.robot, e.b != null ? e.b : e.other].filter((v) => v != null);
        const ra = S.robots.get(ids[0]), rb = S.robots.get(ids[1]); const loaded = !!((ra && ra.tote) || (rb && rb.tote));
        const x = e.xa != null && e.xb != null ? (e.xa + e.xb) / 2 : e.x, y = e.ya != null && e.yb != null ? (e.ya + e.yb) / 2 : e.y;
        // honest labels (Fable): every event breaks the safety distance; "touching" only if the drawn bodies (0.634 m) or a carried tote (0.656 m) meet
        const touch = e.d != null && e.d < (loaded ? 0.656 : 0.634);
        (S.contacts || (S.contacts = [])).push({ rx: e.rx || S.rx, ids, x, y, d: e.d, touch }); S.contactN = (S.contactN || 0) + 1; if (touch) S.touchN = (S.touchN || 0) + 1;
        if (!isSnap && gl3d && gl3d.contactLabel && x != null) gl3d.contactLabel(x, y, (e.d != null ? fmtN(e.d, 2) + " m apart, limit 0.75" : "too close") + (touch ? " - touching" : ""));
        txt = "Robots " + ids.join(" and ") + (e.d != null ? " " + fmtN(e.d, 2) + " m apart (limit 0.75)" : " too close") + (touch ? ", touching" : ""); break; }
      case "stress": if (e.src === "ramp") S.loadLine = e; break;
      case "skill": if (e.src === "cell" && typeof e.skill === "string" && /_v\d+$/.test(e.skill)) { if (!S.skillKind) S.skillKind = new Map(); S.skillKind.set(e.skill.replace(/_v\d+$/, ""), e.skill); }   // which program a kind runs (retry badge)
        if (e.src === "cell" && e.cell != null && e.skill) skillOffEvent(e);
        if (e.src === "cell" && e.cell != null && (e.ev === "strike" || e.ev === "rollback")) {   // the QNX fence: shown on the floor at that arm
          (S.armAlert || (S.armAlert = new Map())).set(e.cell, { kind: e.ev, until: (e.rx || S.rx) + (e.ev === "rollback" ? 4e9 : 2.5e9) });
          txt = "Cell " + e.cell + ": " + (e.ev === "strike" ? "strike " + e.strikes + " for " + e.skill + " (" + (e.why || "") + ")" : "rolled back from " + e.skill + " - " + (e.why || "")); } break;     // cell tool {tool}: the arm now carries the cup or the fingers
      case "error": if (e.src === "brain" && /lock|recorded shift/i.test((e.what || "") + " " + (e.why || ""))) S.shiftLock = { until: 0, untilTxt: (/until (\d\d:\d\d)/.exec((e.why || "") + (e.what || "")) || [])[1] };
        if (e.src === "brain") {             // brain error {what, kind, bytes}: shown red in the event log and as a notice
          txt = "Brain error: " + (e.what || "message dropped") + (e.kind ? " (" + e.kind + (e.bytes ? ", " + e.bytes + " bytes" : "") + ")" : ""); cls = "k-err";
          if (!isSnap) toast(txt, "err"); } break;
      case "miss": txt = "Cell " + e.cell + " missed a grasp: " + (e.reason || "no seal"); break;
      case "attach": {                                   // the item now rides the cup/fingers until release
        const it = itemCache.get(e.item) || (S.bins.get(e.tote) || []).find((x) => x[0] === e.item);
        S.held.set(e.cell, { item: e.item, kind: e.kind || (it ? it[1] : 0), sx: it ? it[6] : 0.08, sy: it ? it[7] : 0.08, sz: it ? it[8] : 0.05, tilt: it && it[9] != null ? +it[9] : 0, tote: e.tote,
          grip: (() => { const v = S.vision.get(e.cell); if (!it || !v || v.z == null || v.tool && !/finger/.test(v.tool) && !(S.joints.get(e.cell) || {}).eff) return null;   // qnx3: vision z = fingertip height; tote floor 0.32
            const top = (+it[4] || 0) + (+it[8] || 0.05), tip = v.z - (v.zfloor != null ? v.zfloor : 0.32); return top - tip > 0.002 ? top - tip : null; })() });
        lastAttach = { cell: e.cell, t: vnow() };
        break; }
      case "release": {                                  // placed in the order tote: it stays there (the world stops tracking it; the hub keeps it too)
        const h = S.held.get(e.cell); S.held.delete(e.cell);
        if (e.slot >= 0 && e.tote != null) {
          const lst = S.bins.get(e.tote) || []; const sl = e.slot;
          if (!lst.some((x) => x[0] === e.item)) S.bins.set(e.tote, lst.concat([[e.item, e.kind || (h ? h.kind : ""), ((sl % 3) - 1) * 0.12, ((Math.floor(sl / 3) % 2) - 0.5) * 0.12,
            Math.floor(sl / 6) * (h ? h.sz : 0.05), 0, h ? h.sx : 0.08, h ? h.sy : 0.08, h ? h.sz : 0.05, 0, "placed"]]));
        }
        break; }
      case "x_attach_marker": break;
      case "load": if (e.src === "brain" && gl3d && gl3d.onLoad && !isSnap) gl3d.onLoad(e);
        if (e.src === "brain") txt = "Robot " + e.robot + (e.dir === "on" ? " lifts tote " : " puts away tote ") + e.tote + " at the rack (" + fmtN(e.ms) + " ms)"; break;
      case "nudge": if (e.src === "cell") txt = "Cell " + e.cell + " nudges the tote to free a stuck item"; break;
      case "robot_down": txt = "Robot " + e.robot + " died (pid " + e.pid + ") - the brain restarts it"; cls = "k-down"; break;
      case "robot_up": txt = "Robot " + e.robot + " back up (pid " + e.pid + ")"; cls = "k-up"; break;
      case "help":
        if (e.resolved) { const by = S.helpBy.get(e.req); txt = "Help request " + e.req + " closed: " + e.resolved + (by ? " (by " + (/^(human|visitor)/.test(by) ? "a visitor" : by) + ")" : ""); cls = "k-help"; }
        else { txt = "Cell " + e.cell + " asks a human for help (request " + e.req + ")"; cls = "k-help"; }
        break;
      case "cmd": {
        const s = e.sent || {}; const who = /^(human|visitor)/.test(e.by || "") ? "A visitor" : (e.by === "scripted" ? "The scripted operator" : (e.by === "hub-timer" ? "The hub timer" : "The operator"));
        if (s.cmd === "help_answer") S.answers.set(s.req, [s.x, s.y]);
        txt = who + ": " + ({ order: "sent an order (" + (s.lines || []).map(skuName).join(", ") + ")", kill: "killed robot " + s.robot,
          person: s.on ? "put a person on the floor" : "took the person off the floor", help_answer: "answered help request " + s.req,
          pause: s.on ? "paused" : "resumed", scenario: "restarted the floor: " + s.name + ", " + s.robots + " robots, seed " + s.seed, rate: "set " + s.orders_per_min + " orders/min" }[s.cmd] || s.cmd);
        cls = "k-op"; break;
      }
    }
    if (!isSnap) { dirEvent(e); orderEvent(e); if (e.k === "attach") lightStep(1); }
    if (!txt) return;
    const t = utcMs(e.rx);
    const li = document.createElement("li");
    const a = document.createElement("span"); a.className = "ft"; a.textContent = t;
    const b = document.createElement("span"); b.className = cls; b.textContent = cleanTxt(txt); b.title = b.textContent;
    li.append(a, b); li.dataset.f = feedCat(cls, b.textContent); if (e.rx) li.dataset.rx = String(e.rx);
    // what the event is about, for the arm / tote / robot filters (from the event's own fields, else its words)
    const cellN = e.cell != null ? e.cell : e.arm != null ? e.arm : (/\bcell (\d+)/i.exec(txt) || [])[1];
    if (cellN != null) li.dataset.cell = String(cellN);
    const toteN = e.tote != null ? e.tote : (/\btote (\d+)/i.exec(txt) || [])[1]; if (toteN != null) li.dataset.tote = String(toteN);
    const robN = e.robot != null ? e.robot : (/\brobot (\d+)/i.exec(txt) || [])[1]; if (robN != null) li.dataset.robot = String(robN);
    const f = $("feed"); f.prepend(li);
    while (f.childElementCount > 500) f.lastChild.remove();
    feedApply(); feedFilterOptions(li);
  }
  function feedCat(cls, t) {            // the log's filter groups
    const x = t.toLowerCase();
    if (/k-(down|err|help)/.test(cls) || /problem shelf|exception|fail|stuck|down|help|error|forced|missed|dropped/.test(x)) return "prob";
    if (cls === "k-op" || /operator|person|you |visitor/.test(x)) return "op";
    if (/order|shipped|line /.test(x)) return "ord";
    if (/\b(arm|cell|pick|grasp|skill|program|tool)/.test(x)) return "arm";
    if (/robot|tote|restock|detour|route/.test(x)) return "rob";
    return "";
  }
  let feedF = "";
  function feedShow(li) { const q = $("feed-filter").value.toLowerCase(), ac = $("feed-arm") ? $("feed-arm").value : "", tt = $("feed-tote") ? $("feed-tote").value.trim() : "", rb = $("feed-robot") ? $("feed-robot").value.trim() : "";
    return (!feedF || li.dataset.f === feedF) && (!q || li.textContent.toLowerCase().includes(q)) && (!ac || li.dataset.cell === ac) && (!tt || li.dataset.tote === tt) && (!rb || li.dataset.robot === rb); }
  const FEED_SHOW = new URLSearchParams(location.search).get("capture") === "1" ? 10 : 20;                  // owner Dec 14: the 10 newest matching events, so the charts below never move
  function feedApply() { let n = 0, m = 0; for (const li of $("feed").children) { const ok = feedShow(li); if (ok) m++; li.hidden = !(ok && n < FEED_SHOW); if (ok && n < FEED_SHOW) n++; }
    setTxt("feed-n", "newest " + n + " of " + m + " matching · " + $("feed").childElementCount + " kept"); }
  function feedFilterOptions(li) { const sel = $("feed-arm"); if (!sel || !li.dataset.cell || sel.querySelector('option[value="' + li.dataset.cell + '"]')) return;
    const o = new Option("Arm " + li.dataset.cell + " (cell " + li.dataset.cell + ")", li.dataset.cell); const opts = [...sel.options].slice(1).concat([o]).sort((x, y) => +x.value - +y.value); sel.length = 1; for (const x of opts) sel.add(x); }
  function utcMs(rx) {                   // wall clock in UTC to the millisecond: the run's start time plus the hub's receive clock
    if (!rx || !S.t0rx) return ""; const base = S.runStartMs || null; if (!base) return fmtT((rx - S.t0rx) / 1e9);
    const d = new Date(base + (rx - S.t0rx) / 1e6); return d.toISOString().slice(11, CAPTURE ? 23 : 19); }
  function fmtT(s) { if (!isFinite(s) || s < 0) s = 0; const m = Math.floor(s / 60), x = Math.floor(s % 60); return m + ":" + String(x).padStart(2, "0"); }

  // ------------------------------------------------------------------ KPIs
  function setTxt(id, v) { const el = $(id); if (el.textContent !== String(v)) el.textContent = v; }
  function fmtN(v, d) { return v == null || !isFinite(v) ? "-" : Number(v).toLocaleString("en-US", { maximumFractionDigits: d || 0 }); }
  // shift totals across brain epochs (a restock restarts the brain and its counters): when a count falls, the epoch's last values
  // join the shift base; rates stay per current epoch. A new shift (a brain start that does not follow a restock, or Start over) clears it.
  function epochTrack(m) {
    const L = SHB.last;
    if (L && m.lines_done != null && L.lines_done != null && m.lines_done + 3 < L.lines_done) for (const k in SHB.base) if (L[k] != null) SHB.base[k] += L[k];
    SHB.last = m;
  }
  function shiftReset() { for (const k in SHB.base) SHB.base[k] = 0; SHB.last = null; SHB.restocks = []; }
  function shiftM() { const m = S.metric || {}, o = Object.assign({}, m); for (const k in SHB.base) if (m[k] != null) o[k] = m[k] + SHB.base[k]; return o; }
  function renderKpis() {
    const m = shiftM();
    setTxt("k-lph", fmtN(m.lines_per_hour));
    setTxt("k-speed", m.sim_speed != null ? "(sim speed x" + fmtN(m.sim_speed, 2) + ")" : "");
    setTxt("k-assume", m.robot_speed != null ? "assumes robots drive " + fmtN(m.robot_speed, 1) + " m/s, arms move " + fmtN(m.arm_speed, 1) + " m/s, " + fmtN(m.robots) + " robots; physical world simulated" : "");
    setTxt("k-done", fmtN(m.lines_done)); setTxt("k-manual", fmtN(m.exceptions != null ? m.exceptions : m.lines_manual)); setTxt("k-orders", fmtN(m.orders_done));
    const n = S.map && S.map.robots;
    setTxt("k-alive", m.robots_alive == null ? "-" : fmtN(m.robots_alive) + (n ? " / " + n : ""));
    setTxt("k-restarts", fmtN(m.restarts)); setTxt("k-coll", fmtN(m.collisions));
    const L = Array.isArray(m.layer) ? m.layer : [];
    const tot = L.reduce((a, b) => a + (b || 0), 0) || 1;
    for (let i = 0; i < 4; i++) { setTxt("l" + (i + 1), fmtN(L[i])); $("b" + (i + 1)).style.width = (100 * (L[i] || 0) / tot).toFixed(1) + "%"; }
  }

  // ------------------------------------------------------------------ floor drawing
  const fc = $("floor"); const fx = fc.getContext("2d");
  let staticLayer = null, scale = 10, dpr = 1;
  const TILE = { ".": "#f7f9f8", "#": "#c9b79e", "C": "#bfe3dd", "O": "#a8d8d0", "M": "#ecd3f0", "X": "#c4ecd0", "K": "#dbe6f7", "W": "#c3ccc9", "H": "#f3e3a6" };

  function sizeFloor() {
    if (!S.map) return;
    const w = fc.clientWidth || 600; dpr = Math.min(2.5, window.devicePixelRatio || 1);
    const r = w < 640;                               // phones: floor turned 90 degrees so it fills the width
    if (r !== rot) { rot = r; staticLayer = null; }
    scale = w / (rot ? S.map.h : S.map.w); const h = Math.round(scale * (rot ? S.map.w : S.map.h));
    if (fc.width !== Math.round(w * dpr) || fc.height !== Math.round(h * dpr)) {
      fc.width = Math.round(w * dpr); fc.height = Math.round(h * dpr); fc.style.height = h + "px"; staticLayer = null;
    }
  }
  let rot = false;
  // world metres -> canvas px. rows[0] is y = 0 (bottom), v1.2. Turned view: world +x goes down, +y goes right.
  const L = (m) => m / CM * scale;
  const P = (x, y) => rot ? [L(y), L(x)] : [L(x), (S.map.h - y / CM) * scale];
  const ANG = (h) => rot ? Math.PI / 2 - h : -h;

  function buildStatic() {
    const m = S.map; const c = document.createElement("canvas"); c.width = fc.width; c.height = fc.height;
    const g = c.getContext("2d"); g.scale(dpr, dpr);
    g.fillStyle = "#eef1f0"; g.fillRect(0, 0, c.width, c.height);
    const rows = m.rows || [];
    for (let j = 0; j < m.h; j++) {
      const row = rows[j] || "";
      for (let i = 0; i < m.w; i++) {
        const ch = row[i] || "."; const [cx0, cy0] = P((i + 0.5) * CM, (j + 0.5) * CM); const x = cx0 - scale / 2, y = cy0 - scale / 2;
        g.fillStyle = TILE[ch] || TILE["."];
        if (ch === "#") { roundRect(g, x + 0.6, y + 0.6, scale - 1.2, scale - 1.2, scale * 0.12); g.fill(); }
        else if (ch === "W") { g.fillRect(x, y, scale, scale); }
        else {
          g.fillRect(x, y, scale, scale);
          if (ch === "H") { g.strokeStyle = "rgba(255,216,77,.22)"; g.lineWidth = 1; g.beginPath(); g.moveTo(x, y + scale); g.lineTo(x + scale, y); g.stroke(); }
          if (ch === "K") { g.fillStyle = "rgba(61,220,151,.35)"; g.fillRect(x + scale * .4, y + scale * .2, scale * .2, scale * .6); }
        }
      }
    }
    // faint grid
    g.strokeStyle = "rgba(21,33,32,.05)"; g.lineWidth = 1; g.beginPath();
    const gw = rot ? m.h : m.w, gh = rot ? m.w : m.h;
    for (let i = 0; i <= gw; i += 2) { g.moveTo(i * scale, 0); g.lineTo(i * scale, gh * scale); }
    for (let j = 0; j <= gh; j += 2) { g.moveTo(0, j * scale); g.lineTo(gw * scale, j * scale); }
    g.stroke();
    // labels
    g.font = "600 " + Math.max(9, scale * 0.9) + "px system-ui,sans-serif"; g.textAlign = "center"; g.textBaseline = "middle";
    const lab = (p, t, col) => { if (!p) return; g.fillStyle = col; const q = P(p[0], p[1]); g.fillText(t, q[0], q[1] - scale * 1.3); };
    if (SIMPLE()) {                                    // zones painted large on the floor
      for (const z of zonesOf(m)) { const a = P(z.r[0], z.r[1]), b = P(z.r[2], z.r[3]); const x = Math.min(a[0], b[0]), y = Math.min(a[1], b[1]), w = Math.abs(b[0] - a[0]), h = Math.abs(b[1] - a[1]);
        const col = ZCOL[z.name] || "rgba(200,200,200,"; g.fillStyle = col + "0.08)"; g.fillRect(x, y, w, h); g.strokeStyle = "rgba(83,98,95,.35)"; g.lineWidth = 2; g.strokeRect(x, y, w, h);
        g.font = "800 " + Math.max(14, Math.min(w / (z.name.length * 0.7), scale * 3)) + "px system-ui,sans-serif"; g.fillStyle = "rgba(83,98,95,.6)"; g.fillText(z.name, x + w / 2, y + h / 2); }
      g.font = "700 " + Math.max(10, scale * 0.9) + "px system-ui,sans-serif"; lab(m.manual, "PROBLEM SHELF", "#d88cff");
    } else {
      for (const cl of m.cells || []) lab(cl.base, "CELL " + cl.id, "#4fd1c5");
      lab(m.manual, "EXCEPTIONS", "#d88cff"); for (const o of (Array.isArray(m.outbounds) && m.outbounds.length ? m.outbounds : [m.outbound])) lab(o, "OUTBOUND", "#3ddc97");
    }
    return c;
  }
  function roundRect(g, x, y, w, h, r) { g.beginPath(); g.moveTo(x + r, y); g.arcTo(x + w, y, x + w, y + h, r); g.arcTo(x + w, y + h, x, y + h, r); g.arcTo(x, y + h, x, y, r); g.arcTo(x, y, x + w, y, r); g.closePath(); }
  function kindNum(s) { if (typeof s === "number") return s; let h = 0; for (const ch of String(s)) h = (h * 31 + ch.charCodeAt(0)) >>> 0; return h % 997; }   // world kinds may be names
  // product colours (DESIGN.md: colour is for meaning). 24+ products cannot each own an identity colour, so items are neutral
  // packaging tints (four light steps by product, for texture only) and the product the followed order is waiting for is the accent.
  const PACK = ["#cbb593", "#b9a27f", "#d8c8ab", "#a99372"];
  function followedSku() { const o = typeof FO !== "undefined" && FO.order != null ? ORD.get(FO.order) : null; const l = o && o.lines.find((x) => x.state === "fetch" || x.state === "wait"); return l ? l.sku : null; }
  function skuColor(s) { if (s == null || s < 0) return "#2fa79c"; const f = followedSku(); if (f != null && (s === f || kindNum(s) === kindNum(f))) return "#00766c"; return PACK[kindNum(s) % 4]; }


  // ------------------------------------------------------------------ isometric 2.5D view (toggle; same telemetry)
  // view: yaw (90-degree steps by drag or buttons) + fixed tilt; zoom and pan with pinch / ctrl-wheel / buttons
  const ISO = { k: 10, ox: 0, oy: 0, layer: null, key: "", Hm: 0, Wm: 0, rot: 0, zoom: 1, panX: 0, panY: 0, ca: 1, sa: 0 };
  const TILT = 0.56, YAW0 = 20 * Math.PI / 180, RACK_Z = 0.6, ZTOP = 2.6, BIG = 1.5;   // BIG: robots/arms drawn 1.5x for legibility
  function rotUV(x, y) { const u = x - ISO.Wm / 2, v = (ISO.Hm / 2) - y; return [u * ISO.ca - v * ISO.sa, u * ISO.sa + v * ISO.ca]; }
  // world metres (x right, y up, z up) -> canvas px
  function IP(x, y, z) { const r = rotUV(x, y); return [ISO.ox + r[0] * ISO.k, ISO.oy + r[1] * ISO.k * TILT - (z || 0) * ISO.k]; }
  const depth = (x, y) => rotUV(x, y)[1];
  function sizeIso() {
    const m = S.map; ISO.Wm = m.w * CM; ISO.Hm = m.h * CM;
    const a = YAW0 + ISO.rot * Math.PI / 2; ISO.ca = Math.cos(a); ISO.sa = Math.sin(a);
    const w = fc.clientWidth || 600; dpr = Math.min(2.5, window.devicePixelRatio || 1);
    let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const [cx, cy] of [[0, 0], [ISO.Wm, 0], [ISO.Wm, ISO.Hm], [0, ISO.Hm]]) { const r = rotUV(cx, cy); x0 = Math.min(x0, r[0]); x1 = Math.max(x1, r[0]); y0 = Math.min(y0, r[1] * TILT); y1 = Math.max(y1, r[1] * TILT); }
    const k0 = w / (x1 - x0 + 0.8);
    const h = Math.round((y1 - y0 + ZTOP * 0.75 + 0.6) * k0);
    ISO.k = k0 * ISO.zoom;
    ISO.ox = w / 2 + ISO.panX; ISO.oy = (ZTOP * 0.75 + 0.3) * k0 - y0 * k0 + (h - (y1 - y0 + ZTOP * 0.75 + 0.6) * k0) / 2 + ISO.panY;
    ISO.oy += (ISO.zoom - 1) * (-(y0 + y1) / 2) * k0;        // zoom about the floor centre
    if (fc.width !== Math.round(w * dpr) || fc.height !== Math.round(h * dpr)) {
      fc.width = Math.round(w * dpr); fc.height = Math.round(h * dpr); fc.style.height = h + "px"; ISO.layer = null;
    }
    scale = ISO.k * CM;
  }
  function poly(g, pts, fill, stroke) { g.beginPath(); g.moveTo(pts[0][0], pts[0][1]); for (let i = 1; i < pts.length; i++) g.lineTo(pts[i][0], pts[i][1]); g.closePath(); if (fill) { g.fillStyle = fill; g.fill(); } if (stroke) { g.strokeStyle = stroke; g.stroke(); } }
  function shade(hex, f) { const n = parseInt(hex.slice(1), 16); const c = [(n >> 16) & 255, (n >> 8) & 255, n & 255].map((v) => Math.max(0, Math.min(255, Math.round(v * f)))); return "rgb(" + c.join(",") + ")"; }
  // a box from (x0,y0)-(x1,y1), z0..z1, axis-aligned: draws the three faces a viewer sees (top, front-left, front-right)
  function isoBox(g, x0, y0, x1, y1, z0, z1, col) {
    // side faces whose outward normal points toward the viewer (positive depth), then the top
    const F = [[[x0, y0], [x1, y0], 0, -1], [[x1, y0], [x1, y1], 1, 0], [[x1, y1], [x0, y1], 0, 1], [[x0, y1], [x0, y0], -1, 0]];
    for (const [A, B, nx, ny] of F) {
      const nd = nx * ISO.sa - ny * ISO.ca;            // depth component of the face normal after the view yaw
      if (nd <= 0) continue;
      poly(g, [IP(A[0], A[1], z1), IP(B[0], B[1], z1), IP(B[0], B[1], z0), IP(A[0], A[1], z0)], shade(col, nx !== 0 ? 0.8 : 0.62));
    }
    poly(g, [IP(x0, y0, z1), IP(x1, y0, z1), IP(x1, y1, z1), IP(x0, y1, z1)], col);
  }
  function isoStatic() {
    const m = S.map; const c = document.createElement("canvas"); c.width = fc.width; c.height = fc.height;
    const g = c.getContext("2d"); g.scale(dpr, dpr);
    g.fillStyle = "#eef1f0"; g.fillRect(0, 0, c.width, c.height);
    isoBox(g, 0, 0, ISO.Wm, ISO.Hm, -0.3, 0, "#c3ccc9");       // the slab under the floor
    const TILE3 = { ".": "#eef1f0", "#": "#eef1f0", "C": "#bfe3dd", "O": "#a8d8d0", "M": "#ecd3f0", "X": "#c4ecd0", "K": "#dbe6f7", "W": "#c3ccc9", "H": "#f3e3a6" };
    const rows = m.rows || [];
    for (let j = 0; j < m.h; j++) for (let i = 0; i < m.w; i++) {
      const ch = (rows[j] || "")[i] || "."; const x0 = i * CM, y0 = j * CM;
      poly(g, [IP(x0, y0), IP(x0 + CM, y0), IP(x0 + CM, y0 + CM), IP(x0, y0 + CM)], TILE3[ch] || TILE3["."], "rgba(21,33,32,.06)");
    }
    return c;
  }
  function drawIso(wall) {
    const m = S.map; sizeIso();
    const key = S.mapKey + ":" + fc.width + ":" + ISO.rot + ":" + ISO.zoom + ":" + ISO.panX + ":" + ISO.panY; if (!ISO.layer || ISO.key !== key) { ISO.layer = isoStatic(); ISO.key = key; }
    fx.setTransform(1, 0, 0, 1, 0, 0); fx.drawImage(ISO.layer, 0, 0); fx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const D = [];                                    // [depth, draw fn]
    const rows = m.rows || [];
    const rackTote = new Map();
    for (const t of S.totes.values()) if (t[3] === 0) rackTote.set(Math.floor(t[1] / CM) + "," + Math.floor(t[2] / CM), t);
    for (let j = 0; j < m.h; j++) { const row = rows[j] || ""; for (let i = 0; i < m.w; i++) {
      const ch = row[i];
      if (ch === "#") {
        const x0 = i * CM, y0 = j * CM; const t = rackTote.get(i + "," + j);
        D.push([depth(x0 + CM / 2, y0 + CM / 2), () => {
          isoBox(fx, x0 + 0.03, y0 + 0.03, x0 + CM - 0.03, y0 + CM - 0.03, 0, RACK_Z, "#b8a184");
          if (t) isoBox(fx, x0 + 0.1, y0 + 0.1, x0 + CM - 0.1, y0 + CM - 0.1, RACK_Z, RACK_Z + 0.16, toteCol(t));
        }]);
      } else if (ch === "W" && (i === 0 || j === 0 || i === m.w - 1 || j === m.h - 1)) {
        const x0 = i * CM, y0 = j * CM;
        D.push([depth(x0 + CM / 2, y0 + CM / 2), () => isoBox(fx, x0, y0, x0 + CM, y0 + CM, 0, 0.35, "#aab4b1")]);
      } else if (ch === "W") {
        const x0 = i * CM, y0 = j * CM;   // arm pedestal footprints and inner walls
        D.push([depth(x0 + CM / 2, y0 + CM / 2), () => isoBox(fx, x0 + 0.08, y0 + 0.08, x0 + CM - 0.08, y0 + CM - 0.08, 0, 0.12, "#c3ccc9")]);
      }
    } }
    for (const t of S.totes.values()) {
      if (t[3] === 0 || t[3] === 1) continue;
      const z0 = [...S.robots.values()].some((r) => r.tote === t[0] || Math.hypot(r.x - t[1], r.y - t[2]) < 0.35) ? 0.3 : 0;      // on the robot parked at the dock
      D.push([depth(t[1], t[2]), () => {
        isoBox(fx, t[1] - 0.3, t[2] - 0.2, t[1] + 0.3, t[2] + 0.2, z0, z0 + 0.22, toteCol(t));     // world tote size 0.60 x 0.40
        if (t[3] === 2 || t[3] === 3) for (const it of S.bins.get(t[0]) || []) {      // the tote's contents, from world bin
          if ([...S.held.values()].some((h) => h.item === it[0])) continue;
          const q = IP(t[1] + it[2], t[2] + it[3], z0 + 0.24); fx.fillStyle = skuColor(it[1]);
          fx.fillRect(q[0] - ISO.k * 0.04, q[1] - ISO.k * 0.03, ISO.k * 0.08, ISO.k * 0.06);
        }
      }]);
    }
    for (const r of S.robots.values()) {
      const p = r.dx(wall);
      D.push([depth(p.x, p.y) + 0.3, () => isoRobot(p, r, wall)]);
    }
    for (const cl of m.cells || []) if (cl.base) D.push([depth(cl.base[0], cl.base[1]) + 0.4, () => isoArm(cl)]);
    if (S.person) D.push([depth(S.person[0], S.person[1]) + 0.3, () => isoPerson(S.person)]);
    D.sort((a, b) => a[0] - b[0]);
    const fr = S.focus && S.focus.k === "r" ? S.routes.get(S.focus.id) : null;   // the focused robot's planned path (brain route)
    if (fr && fr.path && fr.path.length > 1) { fx.strokeStyle = "rgba(79,209,197,.9)"; fx.lineWidth = Math.max(2, ISO.k * 0.08); fx.setLineDash([6, 4]);
      fx.beginPath(); fr.path.forEach((p, i) => { const q = IP(p[0], p[1], 0.02); i ? fx.lineTo(q[0], q[1]) : fx.moveTo(q[0], q[1]); }); fx.stroke(); fx.setLineDash([]); }
    // safety ring under everything that stands
    if (S.person) { const R = (S.map.specs && S.map.specs.stop_radius) || 1.5; const pts = []; for (let a = 0; a < 6.3; a += 0.2) pts.push(IP(S.person[0] + R * Math.cos(a), S.person[1] + R * Math.sin(a), 0.01));
      fx.setLineDash([5, 4]); poly(fx, pts, "rgba(255,216,77,.08)", "rgba(255,216,77,.8)"); fx.setLineDash([]); }
    for (const d of D) d[1]();
    fx.font = "700 " + Math.max(12, Math.min(18, ISO.k * 0.45)) + "px system-ui,sans-serif"; fx.textAlign = "center"; fx.lineJoin = "round";
    const tag = (q, t, col) => { fx.lineWidth = 4; fx.strokeStyle = "rgba(255,255,255,.92)"; fx.strokeText(t, q[0], q[1]); fx.fillStyle = col; fx.fillText(t, q[0], q[1]); };
    const lab = (p, t, col) => { if (!p) return; tag(IP(p[0], p[1], 1.0), t, col); };
    if (SIMPLE()) {
      for (const z of zonesOf(m)) { const col = ZCOL[z.name] || "rgba(200,200,200,"; const cx = (z.r[0] + z.r[2]) / 2, cy = (z.r[1] + z.r[3]) / 2;
        fx.font = "600 " + Math.max(16, Math.min(34, ISO.k * 1.1)) + "px 'IBM Plex Sans', system-ui,sans-serif"; const q = IP(cx, cy, 0.02); fx.fillStyle = "rgba(83,98,95,.6)"; fx.fillText(z.name, q[0], q[1]); }
      fx.font = "700 " + Math.max(12, Math.min(16, ISO.k * 0.4)) + "px system-ui,sans-serif"; lab(m.manual, "PROBLEM SHELF", "#d88cff");
    } else {
      for (const cl of m.cells || []) if (cl.base) tag(IP(cl.base[0], cl.base[1], 2.5), "CELL " + cl.id, "#4fd1c5");
      lab(m.manual, "EXCEPTIONS", "#d88cff"); for (const o of (Array.isArray(m.outbounds) && m.outbounds.length ? m.outbounds : [m.outbound])) lab(o, "OUTBOUND", "#3ddc97");
    }
  }
  function toteCol(t) { if (t[0] >= 5000) return "#2fa79c"; const f = followedSku(); return f != null && t[4] === f ? "#00766c" : "#5f95d6"; }   // stock totes one blue; the followed product's tote in the accent
  function hslHex(h, s, l) { const f = (n) => { const k = (n + h / 30) % 12; const a = s * Math.min(l, 1 - l); return Math.round(255 * (l - a * Math.max(-1, Math.min(k - 3, 9 - k, 1)))); }; return "#" + [f(0), f(8), f(4)].map((v) => v.toString(16).padStart(2, "0")).join(""); }
  function isoRobot(p, r, wall) {
    const hs = 0.21 * BIG, hz = 0.24 * BIG, c = Math.cos(p.h), s = Math.sin(p.h);
    const cor = [[hs, hs], [-hs, hs], [-hs, -hs], [hs, -hs]].map(([a, b]) => [p.x + a * c - b * s, p.y + a * s + b * c]);
    const col = STATE_COL[r.st] || "#888888";
    // side faces, back to front
    const faces = [0, 1, 2, 3].map((i) => [cor[i], cor[(i + 1) % 4]]).sort((A, B) => depth((A[0][0] + A[1][0]) / 2, (A[0][1] + A[1][1]) / 2) - depth((B[0][0] + B[1][0]) / 2, (B[0][1] + B[1][1]) / 2));
    if (r.st === 5 || r.st === 6) { const pulse = 0.5 + 0.5 * Math.sin(wall / 160); const pts = []; for (let a = 0; a < 6.3; a += 0.3) pts.push(IP(p.x + 0.42 * BIG * Math.cos(a), p.y + 0.42 * BIG * Math.sin(a), 0.01));
      poly(fx, pts, r.st === 5 ? "rgba(255,93,108," + (0.15 + 0.3 * pulse) + ")" : "rgba(255,138,61,.3)"); }
    for (const [A, B] of faces) poly(fx, [IP(A[0], A[1], 0.04), IP(B[0], B[1], 0.04), IP(B[0], B[1], hz), IP(A[0], A[1], hz)], shade(col, 0.65));
    poly(fx, cor.map(([x, y]) => IP(x, y, hz)), col);
    const fr = IP(p.x + 0.16 * BIG * c, p.y + 0.16 * BIG * s, hz + 0.001); fx.fillStyle = "rgba(0,0,0,.45)"; fx.beginPath(); fx.arc(fr[0], fr[1], Math.max(1.5, ISO.k * 0.05), 0, 7); fx.fill();
    const tdk = r.tote ? S.totes.get(r.tote) : null;
    if (r.tote && !(tdk && (tdk[3] === 2 || tdk[3] === 3))) { const tc = tdk; const col2 = r.tote >= 5000 ? "#4fd1c5" : (tc ? toteCol(tc) : "#cccccc");
      isoBox(fx, p.x - 0.16 * BIG, p.y - 0.12 * BIG, p.x + 0.16 * BIG, p.y + 0.12 * BIG, hz, hz + 0.2 * BIG, col2); }
    if (S.sel === r.id) { const q = IP(p.x, p.y, hz + 0.5); fx.fillStyle = "#fff"; fx.beginPath(); fx.moveTo(q[0], q[1]); fx.lineTo(q[0] - 5, q[1] - 9); fx.lineTo(q[0] + 5, q[1] - 9); fx.fill(); }
    if (r.st === 5) { const q = IP(p.x, p.y, hz + 0.35); fx.fillStyle = "#ff5d6c"; fx.font = "700 " + Math.max(9, ISO.k * 0.35) + "px system-ui"; fx.textAlign = "center"; fx.fillText("restarting", q[0], q[1]); }
  }
  function isoArm(cl) {
    const bx = cl.base[0], by = cl.base[1]; const j = S.joints.get(cl.id); const q = j && Array.isArray(j.q) ? j.q : [0, 1.2, -2.0, 0];
    const [yaw, sh, el] = q; const cy = Math.cos(yaw), sy = Math.sin(yaw);
    const r1 = ARM.L1 * Math.cos(sh), z1 = ARM.H0 + ARM.L1 * Math.sin(sh);
    const r2 = r1 + ARM.L2 * Math.cos(sh + el), z2 = z1 + ARM.L2 * Math.sin(sh + el);
    isoBox(fx, bx - 0.16 * BIG, by - 0.16 * BIG, bx + 0.16 * BIG, by + 0.16 * BIG, 0, ARM.H0 - 0.05, "#c3ccc9");
    const S0 = IP(bx, by, ARM.H0), E = IP(bx + r1 * cy, by + r1 * sy, z1), T = IP(bx + r2 * cy, by + r2 * sy, z2), CUP = IP(bx + r2 * cy, by + r2 * sy, z2 - ARM.L3);
    const sh0 = IP(bx + r2 * cy, by + r2 * sy, 0);
    fx.fillStyle = "rgba(0,0,0,.35)"; fx.beginPath(); fx.ellipse(sh0[0], sh0[1], ISO.k * 0.24, ISO.k * 0.12, 0, 0, 7); fx.fill();   // tool shadow on the floor
    fx.lineCap = "round"; fx.lineJoin = "round";
    fx.strokeStyle = "#2a8f87"; fx.lineWidth = Math.max(6, ISO.k * 0.3); fx.beginPath(); fx.moveTo(S0[0], S0[1]); fx.lineTo(E[0], E[1]); fx.lineTo(T[0], T[1]); fx.stroke();
    fx.strokeStyle = "#4fd1c5"; fx.lineWidth = Math.max(3, ISO.k * 0.17); fx.beginPath(); fx.moveTo(S0[0], S0[1]); fx.lineTo(E[0], E[1]); fx.lineTo(T[0], T[1]); fx.stroke();
    fx.strokeStyle = "#9fb3c8"; fx.lineWidth = Math.max(2.5, ISO.k * 0.08); fx.beginPath(); fx.moveTo(T[0], T[1]); fx.lineTo(CUP[0], CUP[1]); fx.stroke();
    fx.fillStyle = j && j.grip ? "#f2a600" : "#ffffff"; fx.beginPath(); fx.arc(CUP[0], CUP[1], Math.max(4, ISO.k * 0.14), 0, 7); fx.fill();
    const held = S.held.get(cl.id);
    if (held) { fx.fillStyle = skuColor(held.kind); const sz = Math.max(5, ISO.k * 0.16); fx.fillRect(CUP[0] - sz / 2, CUP[1], sz, sz * 0.8); }
    for (const P2 of [S0, E]) { fx.fillStyle = "#53625f"; fx.beginPath(); fx.arc(P2[0], P2[1], Math.max(2.5, ISO.k * 0.09), 0, 7); fx.fill(); }
  }
  function isoPerson(p) {
    const f = IP(p[0], p[1], 0), b = IP(p[0], p[1], 1.45), h = IP(p[0], p[1], 1.7);
    fx.strokeStyle = "#ffd84d"; fx.lineCap = "round"; fx.lineWidth = Math.max(4, ISO.k * 0.22); fx.beginPath(); fx.moveTo(f[0], f[1]); fx.lineTo(b[0], b[1]); fx.stroke();
    fx.fillStyle = "#ffd84d"; fx.beginPath(); fx.arc(h[0], h[1], Math.max(3, ISO.k * 0.14), 0, 7); fx.fill();
  }
  function drawFloor(wall) {
    if (!S.map) return;
    if (S.view === "3d") return;
    if (S.view === "iso") return drawIso(wall);
    sizeFloor();
    if (!staticLayer) staticLayer = buildStatic();
    fx.setTransform(1, 0, 0, 1, 0, 0); fx.drawImage(staticLayer, 0, 0); fx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const s = scale;
    // stock totes on racks and at docks
    for (const t of S.totes.values()) {
      if (t[3] === 1) continue;                      // on a robot: drawn with the robot
      fx.fillStyle = t[3] === 0 ? skuColor(t[4]) : (t[0] >= 5000 ? "#4fd1c5" : skuColor(t[4]));
      fx.globalAlpha = t[3] === 0 ? 0.55 : 0.95;
      const z = t[3] === 0 ? s * 0.55 : s * 0.8;
      const q = P(t[1], t[2]); fx.fillRect(q[0] - z / 2, q[1] - z / 2, z, z);
    }
    fx.globalAlpha = 1;
    // arms (top view)
    for (const cl of S.map.cells || []) {
      const j = S.joints.get(cl.id); const q = j && j.q; if (!cl.base) continue;
      const [bx, by] = P(cl.base[0], cl.base[1]);
      fx.fillStyle = "#c3ccc9"; fx.beginPath(); fx.arc(bx, by, s * 0.55, 0, 7); fx.fill();
      if (Array.isArray(q) && q.length >= 3) {
        const r1 = ARM.L1 * Math.cos(q[1]), r2 = r1 + ARM.L2 * Math.cos(q[1] + q[2]);
        const [ex, ey] = P(cl.base[0] + r1 * Math.cos(q[0]), cl.base[1] + r1 * Math.sin(q[0]));
        const [tx, ty] = P(cl.base[0] + r2 * Math.cos(q[0]), cl.base[1] + r2 * Math.sin(q[0]));
        fx.lineCap = "round"; fx.strokeStyle = "#4fd1c5"; fx.lineWidth = Math.max(2, s * 0.32);
        fx.beginPath(); fx.moveTo(bx, by); fx.lineTo(ex, ey); fx.lineTo(tx, ty); fx.stroke();
        fx.fillStyle = j.grip ? "#f2a600" : "#ffffff"; fx.beginPath(); fx.arc(tx, ty, Math.max(2, s * 0.25), 0, 7); fx.fill();
      }
    }
    const fr2 = S.focus && S.focus.k === "r" ? S.routes.get(S.focus.id) : null;
    if (fr2 && fr2.path && fr2.path.length > 1) { fx.strokeStyle = "rgba(79,209,197,.9)"; fx.lineWidth = 2; fx.setLineDash([6, 4]);
      fx.beginPath(); fr2.path.forEach((p, i) => { const q = P(p[0], p[1]); i ? fx.lineTo(q[0], q[1]) : fx.moveTo(q[0], q[1]); }); fx.stroke(); fx.setLineDash([]); }
    // person + safety ring
    if (S.person) {
      const [px, py] = P(S.person[0], S.person[1]);
      fx.strokeStyle = "rgba(255,216,77,.8)"; fx.setLineDash([5, 4]); fx.lineWidth = 1.5;
      fx.fillStyle = "rgba(255,216,77,.07)"; fx.beginPath(); fx.arc(px, py, L((S.map.specs && S.map.specs.stop_radius) || 1.5), 0, 7); fx.fill(); fx.stroke(); fx.setLineDash([]);
      fx.fillStyle = "#ffd84d"; fx.beginPath(); fx.arc(px, py, Math.max(4, s * 0.45), 0, 7); fx.fill();
      fx.fillStyle = "#152120"; fx.beginPath(); fx.arc(px, py - Math.max(1.5, s * 0.12), Math.max(1.5, s * 0.15), 0, 7); fx.fill();
    }
    // robots
    const pulse = 0.5 + 0.5 * Math.sin(wall / 160);
    for (const r of S.robots.values()) {
      const p = r.dx(wall); const [x, y] = P(p.x, p.y), z = Math.max(5, s * 0.84);
      fx.save(); fx.translate(x, y); fx.rotate(ANG(p.h));
      if (r.st === 5) { fx.strokeStyle = "rgba(255,93,108," + (0.3 + 0.5 * pulse) + ")"; fx.lineWidth = 2; fx.beginPath(); fx.arc(0, 0, z * (0.9 + 0.3 * pulse), 0, 7); fx.stroke(); }
      if (r.st === 6) { fx.shadowColor = "#ff8a3d"; fx.shadowBlur = 10; }
      fx.fillStyle = STATE_COL[r.st] || "#888"; roundRect(fx, -z / 2, -z / 2, z, z, z * 0.25); fx.fill(); fx.shadowBlur = 0;
      fx.fillStyle = "rgba(0,0,0,.35)"; fx.fillRect(z * 0.22, -z * 0.18, z * 0.2, z * 0.36);     // front
      const tdk2 = r.tote ? S.totes.get(r.tote) : null;
      if (r.tote && tdk2 && (tdk2[3] === 2 || tdk2[3] === 3)) { /* at a dock: drawn square with its contents by the dock code */ }
      else if (r.tote) { const tc = tdk2; fx.fillStyle = r.tote >= 5000 ? "#4fd1c5" : skuColor(tc ? tc[4] : -1); fx.fillRect(-z * 0.3, -z * 0.3, z * 0.5, z * 0.6); }
      fx.restore();
      if (r.st === 5) { fx.strokeStyle = "#fff"; fx.lineWidth = 1.5; fx.beginPath(); fx.moveTo(x - z / 4, y - z / 4); fx.lineTo(x + z / 4, y + z / 4); fx.moveTo(x + z / 4, y - z / 4); fx.lineTo(x - z / 4, y + z / 4); fx.stroke(); }
      if (S.sel === r.id) { fx.strokeStyle = "#fff"; fx.lineWidth = 2; fx.beginPath(); fx.arc(x, y, z * 0.95, 0, 7); fx.stroke(); }
      if (s >= 13) { fx.fillStyle = "rgba(255,255,255,.85)"; fx.font = "600 " + Math.round(s * 0.55) + "px system-ui"; fx.textAlign = "center"; fx.textBaseline = "middle"; fx.fillText(r.id, x, y + z * 0.95); }
    }
  }

  fc.addEventListener("click", (ev) => {
    if (!S.map) return;
    const rc = fc.getBoundingClientRect(); const mx = ev.clientX - rc.left, my = ev.clientY - rc.top;
    let best = null, bd = 1e9; const wall = vnow();
    for (const r of S.robots.values()) { const p = r.dx(wall); const q = S.view === "iso" ? IP(p.x, p.y, 0.2) : P(p.x, p.y); const d = Math.hypot(q[0] - mx, q[1] - my); if (d < bd) { bd = d; best = r; } }
    S.sel = best && bd < Math.max(18, scale * 1.6) ? best.id : null;
    if (S.sel == null) {                                // no robot there: an arm (cell) base?
      let cb = null, cd = 1e9;
      for (const cl of S.map.cells || []) { if (!cl.base) continue; const q = S.view === "iso" ? IP(cl.base[0], cl.base[1], 0.4) : P(cl.base[0], cl.base[1]); const d = Math.hypot(q[0] - mx, q[1] - my); if (d < cd) { cd = d; cb = cl; } }
      if (cb && cd < Math.max(22, scale * 2)) { updateSel(); setFocus("c", cb.id); return; }
    }
    updateSel(); setFocus(S.sel != null ? "r" : null, S.sel);
  });
  function updateSel() {
    const r = S.sel != null ? S.robots.get(S.sel) : null;
    $("sel").textContent = r ? "Robot " + r.id + ": " + (STATE_NAMES[r.st] || r.st) + (r.tote ? ", carrying tote " + r.tote : "") : "Tap a robot to select it.";
    $("kill").textContent = r ? "Kill robot " + r.id : "Kill a random robot";
  }

  // ------------------------------------------------------------------ cells
  let cellEls = [];
  function renderCellsDom() {
    const cells = (S.map && S.map.cells) || [];
    if (cellEls.length === cells.length) return;
    const box = $("cells"); box.textContent = ""; cellEls = [];
    for (const cl of cells) {
      const d = document.createElement("div"); d.className = "cell";
      d.innerHTML = '<div class="ch"><span>Cell ' + Number(cl.id) + '</span><span class="st">idle</span></div><canvas></canvas><div class="meta"></div>';
      d.title = "Show cell " + Number(cl.id) + " on the floor"; d.addEventListener("click", () => { presetGo("cell" + cl.id); setFocus("c", cl.id); });
      box.append(d); cellEls.push({ id: cl.id, el: d, cv: d.querySelector("canvas"), st: d.querySelector(".st"), meta: d.querySelector(".meta") });
    }
  }
  function toteAt(p, where) {
    let best = null, bd = 0.6;
    for (const t of S.totes.values()) if (t[3] === where) { const d = Math.hypot(t[1] - p[0], t[2] - p[1]); if (d < bd) { bd = d; best = t; } }
    return best;
  }
  function drawCells(wall) {
    for (const ce of cellEls) {
      const cl = (S.map.cells || []).find((c) => c.id === ce.id); if (!cl) continue;
      const cv = ce.cv, w = cv.clientWidth || 300, h = Math.round(w * 0.55);
      if (cv.width !== Math.round(w * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); cv.style.height = h + "px"; }
      const g = cv.getContext("2d"); g.setTransform(dpr, 0, 0, dpr, 0, 0); g.clearRect(0, 0, w, h); g.textAlign = "left";
      const j = S.joints.get(ce.id); const vis = S.vision.get(ce.id); const lp = S.loop.get(ce.id);
      const help = S.helps.find((x) => x.cell === ce.id);
      const moving = j && S.rx - (j.rx || 0) < 1.5e9;
      ce.st.className = "st" + (help ? " help" : moving ? " busy" : "");
      ce.st.textContent = help ? "asking for help" : moving ? "picking" : "idle";
      // left: side view of the arm in the plane of its reach (owner Dec 14: it looked wrong). Six-joint cells (v2.2) are drawn with
      // their real chain - shoulder 0.602 m up, upper arm 0.75 m leaning q1 from vertical, forearm 0.563 m at q1+q2, the tool 0.25 m
      // straight down - next to the stock tote and the rack at their real distances; the drawing matches the 3D arm
      const sw = w * 0.5; const q = j && Array.isArray(j.q) ? j.q : null; const six = q && (q.length >= 6 || /^baby/.test(j.arm || ""));
      const H0 = six ? 0.602 : ARM.H0, L1 = six ? 0.75 : ARM.L1, L2 = six ? 0.563 : ARM.L2, LT = six ? 0.25 : ARM.L3;
      const reachMax = 1.45, topZ = H0 + L1 + 0.1, k = Math.min((sw - 16) / reachMax, (h - 24) / topZ), ox = 18, oy = h - 8;
      const X = (r) => ox + r * k, Y = (z) => oy - z * k;
      g.strokeStyle = "#c9d1ce"; g.lineWidth = 1; g.beginPath(); g.moveTo(4, oy + 0.5); g.lineTo(sw - 4, oy + 0.5); g.stroke();
      { const cl = (S.map && S.map.cells || []).find((c) => c.id === ce.id); const dr = cl && cl.bin && cl.base ? Math.hypot(cl.bin[0] - cl.base[0], cl.bin[1] - cl.base[1]) : 0.78;   // the stock tote on its robot, at its distance
        g.fillStyle = "#e6ebe9"; g.fillRect(X(dr - 0.3), Y(0.30), 0.6 * k, 0.30 * k); g.strokeStyle = "#3d7cc9"; g.lineWidth = 2; g.strokeRect(X(dr - 0.3), Y(0.52), 0.6 * k, 0.2 * k); }
      g.fillStyle = "#cfd6d4"; g.fillRect(X(-0.14), Y(0.20), 0.28 * k, 0.20 * k);                 // pedestal
      g.fillStyle = "#e3e8e6"; g.fillRect(X(-0.09), Y(H0), 0.18 * k, (H0 - 0.20) * k);           // drum
      if (q) {
        let sx, sy, ex, ey, tx, ty, tipX, tipY;
        if (six) { const a1 = q[1], a2 = q[1] + q[2]; sx = X(-0.087); sy = Y(H0);
          ex = sx + L1 * Math.sin(a1) * k; ey = sy - L1 * Math.cos(a1) * k; tx = ex + L2 * Math.sin(a2) * k; ty = ey - L2 * Math.cos(a2) * k; tipX = tx; tipY = ty + LT * k; }
        else { sx = X(0); sy = Y(H0); ex = sx + L1 * Math.cos(q[1]) * k; ey = sy - L1 * Math.sin(q[1]) * k; tx = ex + L2 * Math.cos(q[1] + q[2]) * k; ty = ey - L2 * Math.sin(q[1] + q[2]) * k; tipX = tx; tipY = ty + LT * k; }
        g.lineCap = "round"; g.strokeStyle = "#dfe5e3"; g.lineWidth = 10; g.beginPath(); g.moveTo(sx, sy); g.lineTo(ex, ey); g.lineTo(tx, ty); g.stroke();
        g.strokeStyle = "#15b5a8"; g.lineWidth = 3; g.beginPath(); g.moveTo(sx, sy); g.lineTo(ex, ey); g.lineTo(tx, ty); g.stroke();
        g.strokeStyle = "#53625f"; g.lineWidth = 3; g.beginPath(); g.moveTo(tx, ty); g.lineTo(tipX, tipY); g.stroke();
        for (const [px, py, r] of [[sx, sy, 5], [ex, ey, 4], [tx, ty, 3.5]]) { g.fillStyle = "#15b5a8"; g.beginPath(); g.arc(px, py, r, 0, 7); g.fill(); }
        g.fillStyle = j.grip ? "#f2a600" : "#ffffff"; g.strokeStyle = "#53625f"; g.lineWidth = 1; g.beginPath(); g.arc(tipX, tipY, 3.5, 0, 7); g.fill(); g.stroke();
        const hd = S.held.get(ce.id);
        if (hd) { g.fillStyle = skuColor(hd.kind); const hw = Math.max(6, (hd.sx || 0.08) * k), hh = Math.max(4, (hd.sz || 0.05) * k); g.fillRect(tipX - hw / 2, tipY + 2, hw, hh); }
        g.fillStyle = "#53625f"; g.font = "11.5px 'IBM Plex Sans', system-ui"; g.textAlign = "left";
        const dg = (v) => Math.round(v * 57.2958);
        ce.angles = six ? "turn " + dg(q[0]) + "°, shoulder " + dg(q[1]) + "°, elbow " + dg(q[2]) + "°" : "yaw " + dg(q[0]) + "°, sh " + dg(q[1]) + "°, el " + dg(q[2]) + "°";
      } else { g.fillStyle = "#53625f"; g.font = "12px 'IBM Plex Sans', system-ui"; g.fillText("no joint data yet", 8, 16); }
      // right: the stock tote at the bin dock, from above
      const tw = w - sw - 10, th = h - 22, tx0 = sw + 5, ty0 = 16;
      g.fillStyle = "#53625f"; g.font = "12px 'IBM Plex Sans', system-ui"; g.textAlign = "left"; g.fillText(tw > 190 ? "tote at the camera" : "camera", tx0, 11); g.textAlign = "right";
      const tote = cl.bin ? toteAt(cl.bin, 2) : null;
      drawToteIso(g, tx0, ty0, tw, th, tote, { small: true, az: 0, empty: "waiting for a robot" });   // the same isometric height view as the arm panel
      if (tote) { g.fillStyle = "#53625f"; g.font = "12px 'IBM Plex Sans', system-ui"; g.textAlign = "right"; g.fillText("tote " + tote[0], tx0 + tw, 11); }
      const parts = [];
      if (S.tool.get(ce.id)) parts.push("tool: " + S.tool.get(ce.id));
      if (vis) parts.push("grasp: " + vis.method + ", score " + fmtN(vis.score, 2) + ", " + fmtN(vis.ms, 1) + " ms, layer " + vis.layer);
      if (ce.angles) parts.unshift(ce.angles);
      for (const o of SKOFF.values()) if (o.cell === ce.id) parts.push(o.skill + " " + skillOffText(o).replace(" on this arm", ""));

      const mt = parts.join(" · ") || "-";
      if (ce.meta.textContent !== mt) ce.meta.textContent = mt;
    }
  }

  // ------------------------------------------------------------------ help panel
  const hc = $("help"); let helpShown = null, helpImg = null, helpMine = null, helpImgErr = false;
  function renderHelp() {
    const h = S.helps.length ? S.helps[0] : null;
    const assist = !!(S.map && S.map.specs && S.map.specs.human_assist);
    $("help-card").hidden = !h || !assist;
    if (!h) { helpShown = null; return; }
    if (helpShown && helpShown.req === h.req) return;
    helpShown = h; helpImg = null; helpMine = null; helpImgErr = false;
    $("help-title").textContent = "Cell " + h.cell + " asks for help (request " + h.req + ")";
    const run = S.mode === "live" ? "current" : S.run;
    fetch("api/frame?run=" + encodeURIComponent(run) + "&f=" + encodeURIComponent(h.frame)).then((r) => r.ok ? r.arrayBuffer() : Promise.reject(r.status))
      .then((buf) => { if (helpShown !== h) return; helpImg = makeHelpImage(h, new Float32Array(buf)); })
      .catch(() => { helpImgErr = true; $("help-text").textContent = "The camera frame of this request is not available."; });
  }
  const RAMP = [[204, 227, 253], [157, 200, 247], [106, 171, 241], [51, 140, 237], [35, 112, 205], [15, 74, 150]];   // DESIGN.md --q1..q6: darker = higher
  function turbo(t) {             // height ramp: tote floor dark navy -> teal -> green -> yellow -> white (top)
    t = Math.max(0, Math.min(1, t)) * (RAMP.length - 1); const i = Math.min(RAMP.length - 2, Math.floor(t)), f = t - i;
    return [0, 1, 2].map((k) => Math.round(RAMP[i][k] + (RAMP[i + 1][k] - RAMP[i][k]) * f));
  }
  function makeHelpImage(h, f) {
    const w = h.w | 0, hh = h.h | 0; if (f.length < w * hh) return null;
    const c = document.createElement("canvas"); c.width = w; c.height = hh; const g = c.getContext("2d");
    const im = g.createImageData(w, hh); const z0 = h.zfloor != null ? h.zfloor : 0, z1 = h.zmax != null ? h.zmax : z0 + 0.2;
    for (let j = 0; j < hh; j++) for (let i = 0; i < w; i++) {
      const v = f[j * w + i]; const o = ((hh - 1 - j) * w + i) * 4;       // row 0 is y0: drawn at the bottom (v1.2)
      if (!isFinite(v)) { im.data[o] = im.data[o + 1] = im.data[o + 2] = 0; }
      else { const [r, gg, b] = turbo((v - z0) / (z1 - z0 || 1)); im.data[o] = r; im.data[o + 1] = gg; im.data[o + 2] = b; }
      im.data[o + 3] = 255;
    }
    g.putImageData(im, 0, 0); return c;
  }
  function drawHelp(wall) {
    const h = helpShown; if (!h) return;
    const w = hc.clientWidth || 400, hh = Math.round(w * h.h / h.w);
    if (hc.width !== Math.round(w * dpr)) { hc.width = Math.round(w * dpr); hc.height = Math.round(hh * dpr); hc.style.height = hh + "px"; }
    const g = hc.getContext("2d"); g.setTransform(dpr, 0, 0, dpr, 0, 0); g.imageSmoothingEnabled = false;
    g.fillStyle = "#000"; g.fillRect(0, 0, w, hh);
    if (helpImg) g.drawImage(helpImg, 0, 0, w, hh);
    else { g.fillStyle = "#53625f"; g.font = "12px 'IBM Plex Sans', system-ui"; g.fillText("loading the camera frame...", 12, 20); }
    const toPx = (x, y) => [(x - h.x0) / (h.w * h.res) * w, hh - (y - h.y0) / (h.h * h.res) * hh];
    const vis = S.vision.get(h.cell);
    if (vis && vis.task === h.task) { const [px, py] = toPx(vis.x, vis.y); g.strokeStyle = "#fff"; g.lineWidth = 2; g.setLineDash([4, 4]); g.beginPath(); g.arc(px, py, 12, 0, 7); g.stroke(); g.setLineDash([]); }
    const ans = helpMine || S.answers.get(h.req);
    if (ans) { const [px, py] = toPx(ans[0], ans[1]); g.strokeStyle = "#ffd84d"; g.lineWidth = 3; g.beginPath(); g.arc(px, py, 10, 0, 7); g.stroke(); g.beginPath(); g.moveTo(px - 16, py); g.lineTo(px + 16, py); g.moveTo(px, py - 16); g.lineTo(px, py + 16); g.stroke(); }
    const ht = S.mode === "replay" ? "Replay: the cell's camera height map when it asked. A live visitor taps where to pick."
      : "The cell could not find a grasp it trusts. Tap where it should pick. This is the camera's height map of the tote: darker = higher.";
    if (!helpImgErr) setTxt("help-text", ht);
    const left = ((S.map && S.map.help_timeout) || 20) - (S.now - (h.rx || S.now)) / 1e9;
    setTxt("help-timer", left > 0 ? Math.ceil(left) + " s" : "");
  }
  hc.addEventListener("click", (ev) => {
    const h = helpShown; if (!h || S.mode !== "live" || helpMine) return;
    const rc = hc.getBoundingClientRect(); const u = (ev.clientX - rc.left) / rc.width, v = (ev.clientY - rc.top) / rc.height;
    const x = h.x0 + u * h.w * h.res, y = h.y0 + (1 - v) * h.h * h.res;
    helpMine = [x, y];
    cmd({ cmd: "help_answer", req: h.req, x: +x.toFixed(4), y: +y.toFixed(4) }, "Sent your grasp point to cell " + h.cell + ".");
  });

  // ------------------------------------------------------------------ controls
  function renderSkus() {
    const box = $("skus"); box.textContent = "";
    for (const k of S.skus) {
      const b = document.createElement("button"); b.className = "chip"; b.type = "button";
      const i = document.createElement("i"); i.style.background = skuColor(k.sku); b.append(i, document.createTextNode(k.name || "SKU " + k.sku));
      b.addEventListener("click", () => { if (S.basket.length < 6) S.basket.push(k.sku); renderBasket(); });
      box.append(b);
    }
  }
  function renderBasket() { $("basket").textContent = S.basket.length ? S.basket.map(skuName).join(", ") + "  (tap Send)" : "pick 1 to 6 items"; }
  function toast(t, cls) { for (const id of ["toast", "w-toast"]) { const el = $(id); if (!el) continue; el.textContent = t; el.className = "toast " + (cls || ""); }
    toast.until = vnow() + 6000; }                    // cleared by the frame loop on the page clock (virtual in capture mode)
  // a control's answer is shown where it was pressed (the unit's panel and on the floor), then what the brain itself said it does
  const ACK = { unit: null, since: 0, seen: "" };
  function ctlMsg(t, cls) {
    const m = $("fc-msg"); if (m && S.focus) { m.hidden = false; m.className = "fc-msg " + (cls || ""); m.textContent = t; }
    let ft = document.querySelector(".floor-toast"); const w = $("gl-wrap") && $("gl-wrap").parentElement;
    if (w) { if (!ft) { ft = document.createElement("div"); ft.className = "floor-toast"; w.append(ft); } ft.textContent = t; ft.className = "floor-toast " + (cls || ""); ft.hidden = false; clearTimeout(ft._t); ft._t = setTimeout(() => { ft.hidden = true; }, 6000); }
  }
  setInterval(() => {                     // the brain's own reply for that unit (its trace: park / hold / down / restart ...), within 20 s of the press
    if (!ACK.unit || !S.focus || S.focus.k + S.focus.id !== ACK.unit) return; const lg = S.ulog.get(ACK.unit) || [];
    const r = [...lg].reverse().find((x) => x[0] > ACK.since && /park|hold|down|restart|release|stand|pause|resume|tool/i.test((x[1] || "") + " " + (x[2] || "")));
    if (r && r[2] !== ACK.seen) { ACK.seen = r[2]; const m = $("fc-msg"); if (m) { m.hidden = false; m.className = "fc-msg"; m.textContent = ""; const b = document.createElement("b"); b.textContent = "The brain: "; m.append(b, document.createTextNode(r[2])); } }
    if (S.rx && S.rx - ACK.since > 20e9) ACK.unit = null; }, 500);
  function cmd(body, okText) {
    if (S.mode !== "live") { toast("Controls work on the live system, not in replay.", "err"); ctlMsg("Controls work on the live floor, not in a recording.", "err"); return; }
    if (S.focus) { ACK.unit = S.focus.k + S.focus.id; ACK.since = S.rx || 0; ACK.seen = ""; }
    fetch("api/cmd", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
      .then((r) => r.json().then((j) => ({ ok: r.ok, status: r.status, j })))
      .then(({ ok, status, j }) => { const t = ok ? okText + " Sent; waiting for the brain's answer..." : status === 429 ? "Too soon: one of these every 15 s per visitor. Try again in a moment." : (j.err || "refused");
        toast(ok ? okText : t, ok ? "ok" : "err"); ctlMsg(t, ok ? "" : "err"); })
      .catch(() => { toast("The hub did not answer.", "err"); ctlMsg("The hub did not answer.", "err"); });
  }
  $("send-order").addEventListener("click", () => {
    if (!S.basket.length) { toast("Tap one or more items first.", "err"); return; }
    cmd({ cmd: "order", lines: S.basket.slice() }, "Order sent: " + S.basket.map(skuName).join(", ") + ". Watch the robots."); S.basket = []; renderBasket();
  });
  $("rand-order").addEventListener("click", () => {
    const n = (S.map && S.map.skus) || S.skus.length; if (!n) return;
    const lines = Array.from({ length: 1 + Math.floor(Math.random() * 3) }, () => Math.floor(Math.random() * n));
    cmd({ cmd: "order", lines }, "Order sent: " + lines.map(skuName).join(", ") + ".");
  });
  $("kill").addEventListener("click", () => {
    let id = S.sel;
    if (id == null) { const alive = [...S.robots.values()].filter((r) => r.st !== 5); if (!alive.length) return; id = alive[Math.floor(Math.random() * alive.length)].id; }
    S.sel = id; updateSel(); setFocus("r", id);   // owner Dec 14: focus the robot that was stopped
    cmd({ cmd: "kill", robot: id }, "Killed robot " + id + "'s process. Watch it come back.");
  });
  $("person").addEventListener("click", () => {
    const on = !S.person; cmd({ cmd: "person", on }, on ? "A person walks onto the floor. Robots near them stop." : "The person leaves the floor.");
  });
  function syncControls() {
    const live = S.mode === "live";
    for (const id of ["send-order", "rand-order", "kill", "person"]) $(id).disabled = !live;
    $("ctl-note").textContent = live ? "" : "replay: controls off";
    for (const el of document.querySelectorAll("#setup input, #setup button")) if (el.id !== "apply") el.disabled = !live;
    syncApply();
    const pb = $("person"); const on = !!S.person;
    pb.textContent = on ? "Take the person off the floor" : "Put a person on the floor"; pb.classList.toggle("on", on);
  }



  // ------------------------------------------------------------------ focus view (contract v1.8): a robot or a cell, its decisions, its QNX messages, its code
  const FOCUS_FILES = {
    r: ["brain/src/vr_robot.c", "brain/src/vr_plan.c", "brain/src/vr_brain.c", "brain/src/vr_ipc.c", "common/verra.h"],
    c: ["cell/src/vr_cell.c", "cell/src/grasp.c", "cell/src/arm.c", "cell/src/skill_ipc.c", "cell/src/net.c", "common/verra.h", "common/verra_skill.h"],
  };
  const srcCache = new Map(); let fcFile = null, fcRegion = null, fcShownKey = "", keepAlive = 0;
  // a unit's whole-run log: its trace "why" lines (hub api/unitlog for the history, then the feed)
  // owner Dec 14 (Brain tab): every live message that names a process counts as a new line of its log (its tile flashes green);
  // the brain's own lines (its traces and its order decisions) make the brain's log. Live viewers get the hub's notable lines.
  const LOGN = window.__VERRA_LOGN = new Map(), logBump = (u) => LOGN.set(u, (LOGN.get(u) || 0) + 1);
  function brainLine(rx, ev, why) { let l = S.ulog.get("b"); if (l && l.slice(-80).some((x) => x[0] === rx && x[2] === why)) return; ulogAdd("b", [rx, ev, why]); }
  function logTap(e) {
    if (!e || !e.rx) return; const brain = e.src === "brain";
    if (e.k === "trace" && typeof e.why === "string") { if (e.robot != null) logBump("r" + e.robot); if (e.cell != null) logBump("c" + e.cell);
      if (brain) { logBump("b"); brainLine(e.rx, e.ev || "", e.why); } return; }
    if (e.k === "order" && brain) { logBump("b"); const L = e.line != null ? " line " + (e.line + 1) : "";
      const t = e.ev === "new" ? "order " + e.order + " in: " + (Array.isArray(e.lines) ? e.lines.length : 1) + " line(s)"
        : e.ev === "line_assigned" ? "order " + e.order + L + ": robot " + e.robot + " fetches it to arm " + ((+e.cell) + 1)
        : e.ev === "line_done" ? "order " + e.order + L + " picked" : e.ev === "done" ? "order " + e.order + " complete, to shipping"
        : e.ev === "shipped" ? "order " + e.order + " shipped" : "order " + e.order + L + ": " + String(e.ev || "").replace(/_/g, " ");
      if (e.robot != null) logBump("r" + e.robot); if (e.cell != null) logBump("c" + e.cell); brainLine(e.rx, "order", t); return; }
    if (e.k === "pick" && e.cell != null) logBump("c" + e.cell);
    if ((e.k === "robot_down" || e.k === "robot_up") && e.robot != null) logBump("r" + e.robot);
  }
  function ulogAdd(k, e) {
    if (e && typeof e[2] === "string") e[2] = cleanTxt(e[2]);
    let l = S.ulog.get(k); if (!l) { if (S.ulog.size > 400) return; l = []; S.ulog.set(k, l); }
    const last = l[l.length - 1];
    if (last && last[0] === e[0] && last[2] === e[2]) return;
    if (last && e[0] < last[0]) { if (l.some((x) => x[0] === e[0] && x[2] === e[2])) return; l.push(e); l.sort((a, b) => a[0] - b[0]); }
    else l.push(e);
    if (l.length > 4000) l.splice(0, 1000);
  }
  function loadUnitLog() {
    if (!S.focus || CAPTURE) return;
    const u = S.focus.k + S.focus.id;
    const run = S.mode === "replay" && S.replay ? S.replay.run : "current";
    const upto = S.mode === "replay" ? S.rx : 0;
    fetch("api/unitlog?run=" + encodeURIComponent(run) + "&u=" + u + (upto ? "&upto=" + upto : "")).then((r) => r.ok ? r.json() : null).then((j) => {
      if (!j || !S.focus || S.focus.k + S.focus.id !== u) return;
      const cur = S.ulog.get(u) || [];
      const seen = new Set(cur.map((x) => x[0] + x[2]));
      const merged = j.lines.filter((x) => !seen.has(x[0] + x[2])).concat(cur).sort((a, b) => a[0] - b[0]);
      if (u[0] === "c") for (const x of merged) if (/^skill_(strike|rollback|rearm)$/.test(x[1])) skillTrace({ cell: +u.slice(1), ev: x[1], why: x[2], rx: x[0] });   // switched-off programs from the whole run
      S.ulog.set(u, merged.slice(-4000)); fcLogN = -1; renderFocus(true);
    }).catch(() => {});
  }
  // the QNX process behind a robot or a cell, from brain procs (never invented: no row, no fact)
  function procOf(k, id) {
    const P = STATSD && STATSD.procs; if (!P) return null;
    if (k === "r") {
      const R = P.robots; if (!R || !Array.isArray(R.rows)) return null;
      const cols = R.cols || ["id", "pid", "prio", "policy", "state", "msgs_per_s", "last_late_us"];
      const row = R.rows.find((x) => x[0] === id); if (!row) return null;
      const o = {}; cols.forEach((c, i) => { o[c] = row[i]; }); return o;
    }
    const c = (P.cells || []).find((x) => x.cell === id || x.name === "vr_cell " + id); return c || null;
  }
  function osWord() { const t = (STATSD && STATSD.target) || (S.map && S.map.target) || ""; return /^qnx/.test(t) ? "QNX" : t === "linux" && INTERNAL ? "Linux" : ""; }
  function procTag(id) {
    const o = procOf("r", id); if (!o || !osWord()) return "";
    const hz = S.map && S.map.fixed && S.map.fixed.robot_loop_hz;
    return osWord() + " process · pid " + o.pid + (o.prio != null ? " · priority " + o.prio : "") + (hz ? " · " + hz + " cycles a second" : false ? " · " + o.msgs_per_s + " messages a second" : "");
  }
  function renderProc() {
    const f = S.focus, dl = $("fc-proc"); if (!f) return;
    const o = procOf(f.k, f.id), rows = [];
    const os = osWord(), plat = PLAT();
    setTxt("fc-proc-h", (os ? os + " process" : "Process") + " · " + plat);
    const L = f.k === "c" ? S.loop.get(f.id) : null;
    const pol = (o && o.policy) || (L && L.rt) || null, prio = o && o.prio != null ? o.prio : L && L.prio != null && L.rt === "SCHED_FIFO" ? L.prio : null;   // the cell's prio only means something under SCHED_FIFO
    const POL = { fifo: "FIFO (real-time)", rr: "round robin", SCHED_FIFO: "FIFO (real-time)", SCHED_RR: "round robin", SCHED_OTHER: "time-shared", normal: "time-shared" };
    rows.push(["name", (o && o.name) || (f.k === "r" ? "vr_robot " + f.id : "vr_cell " + f.id)]);
    if (o && o.pid != null) rows.push(["pid", o.pid]);
    if (prio != null || pol) rows.push(["priority we give it", (prio != null ? prio : "") + (pol ? (prio != null ? " · " : "") + (POL[pol] || pol) : "")]);   // only rows with data (no "not reported" on a visitor page)
    if (o && o.state) rows.push(["state", o.state]);
    if (f.k === "c") for (const o of SKOFF.values()) if (o.cell === f.id) rows.push(["pick program " + o.skill, skillOffText(o) + "; built-in in use"]);
    { const jq = f.k === "c" && S.joints.get(f.id); if (jq && ((Array.isArray(jq.q) && jq.q.length >= 6) || /^baby/.test(jq.arm || ""))) rows.push(["arm", "our arm: the joint layout of the QNX Baby Robot Arm, scaled 6.25x, driven by our own control software"]); }
    if (L) rows.push(["control loop", (L.loop_hz ? fmtN(L.loop_hz) + " cycles a second · " : "") + fmtN(L.ticks) + " cycles so far"]);
    if (f.k === "r" && S.map && S.map.fixed && S.map.fixed.robot_loop_hz) rows.push(["control loop", S.map.fixed.robot_loop_hz + " cycles a second"]);
    const sig = JSON.stringify(rows); if (dl.dataset.sig === sig) return; dl.dataset.sig = sig; dl.textContent = "";
    for (const [a, b] of rows) { const dt = document.createElement("dt"); dt.textContent = a; const dd = document.createElement("dd"); dd.textContent = b; dl.append(dt, dd); }
  }
  // controls for that one unit; a button appears only once the brain lists its command in brain map "commands"
  const HOLD = new Map(), CPAUSE = new Map();
  function renderCtl() {
    const f = S.focus, box = $("fc-btns"); if (!f) return;
    const sup = (S.map && Array.isArray(S.map.commands)) ? S.map.commands : [];
    const live = S.mode === "live";
    const sig = [f.k, f.id, live, sup.join(","), HOLD.get(f.id), CPAUSE.get(f.id), S.tool.get(f.id), S.focus.k === "c" ? (dockKind(f.id) || "") + ":" + skillsFor(dockKind(f.id) || "").join(",") : ""].join("|");
    if (box.dataset.sig === sig) return; box.dataset.sig = sig; box.textContent = "";
    setTxt("fc-ctl-note", live ? "act on this one " + (f.k === "r" ? "robot" : "arm") + " only" : "replay: controls off");
    const btn = (label, fn, cls) => { const b = document.createElement("button"); b.type = "button"; b.className = "btn small " + (cls || ""); b.textContent = label; b.disabled = !live; b.addEventListener("click", fn); return b; };
    const grp = (title, ...bs) => { const g = document.createElement("div"); g.className = "grp"; const t = document.createElement("span"); t.textContent = title; g.append(t, ...bs); return g; };
    if (f.k === "r") {
      const id = f.id;
      box.append(btn("Stop this robot", () => cmd({ cmd: "kill", robot: id }, "Robot " + id + "'s process is stopped; the brain restarts it in about 2 s."), "stop"));
      if (sup.includes("hold")) { const on = HOLD.get(id) === true;
        box.append(grp("Stand still", btn("Hold", () => { HOLD.set(id, true); cmd({ cmd: "hold", robot: id, on: true }, "Robot " + id + " holds still."); renderCtl(); }, on ? "on" : ""),
                                      btn("Release", () => { HOLD.set(id, false); cmd({ cmd: "hold", robot: id, on: false }, "Robot " + id + " is released."); renderCtl(); }, on ? "" : ""))); }
      if (sup.includes("park")) box.append(btn("Send to parking", () => cmd({ cmd: "park", robot: id }, "Robot " + id + " goes to parking once its current job is done.")));
    } else {
      const id = f.id;
      if (sup.includes("cell")) {
        const p = CPAUSE.get(id) === true;
        box.append(grp("Arm", btn("Pause", () => { CPAUSE.set(id, true); cmd({ cmd: "cell", cell: id, pause: true }, "Arm " + id + " pauses after this move."); renderCtl(); }, p ? "on" : ""),
                              btn("Resume", () => { CPAUSE.set(id, false); cmd({ cmd: "cell", cell: id, pause: false }, "Arm " + id + " resumes."); renderCtl(); })));
        const tool = S.tool.get(id) || "suction";
        box.append(grp("Tool for the next pick", btn("Suction", () => cmd({ cmd: "cell", cell: id, tool: "suction" }, "Arm " + id + " uses suction next."), tool === "suction" ? "on" : ""),
                                                 btn("Fingers", () => cmd({ cmd: "cell", cell: id, tool: "fingers" }, "Arm " + id + " uses the finger gripper next."), tool === "fingers" ? "on" : "")));
      }
      // pick program: per product (brain {"cmd":"skill","kind":K,"name":"K_vN"}, "" = built-in), for the product at this arm's dock
      const kind = dockKind(id);
      if (sup.includes("skill") && kind) {
        const sel = document.createElement("select"); sel.disabled = !live; sel.setAttribute("aria-label", "Pick program for " + kind);
        const cur = (S.agent && S.agent.versions && S.agent.versions[kind] && S.agent.versions[kind].skill) || "builtin";
        for (const sk of ["builtin"].concat(skillsFor(kind))) { const o = document.createElement("option"); o.value = sk; o.textContent = sk === "builtin" ? "built-in" : sk + " (agent-written)"; o.selected = sk === cur; sel.append(o); }
        sel.addEventListener("change", () => cmd({ cmd: "skill", kind, name: sel.value === "builtin" ? "" : sel.value }, "The " + kind.replace(/_/g, " ") + " is now picked with " + (sel.value === "builtin" ? "the built-in program" : sel.value) + ", at every arm."));
        box.append(grp("Pick program · " + kind.replace(/_/g, " "), sel));
        const off = skillOff(id, cur); if (off) { const n = document.createElement("div"); n.className = "note skoff"; n.textContent = off.skill + ": " + skillOffText(off) + ". This arm picks with the built-in program."; box.append(n); }
      }
    }
    box.parentElement.hidden = !box.children.length;          // no command offered for this unit: no controls block
  }
  function dockKind(cell) {        // the product kind in the stock tote at this arm's bin dock (world skus kind)
    const cl = S.map && (S.map.cells || []).find((c) => c.id === cell); if (!cl || !cl.bin) return null;
    let best = null, bd = 0.6;
    for (const t of S.totes.values()) if (t[3] === 2) { const d = Math.hypot(t[1] - cl.bin[0], t[2] - cl.bin[1]); if (d < bd) { bd = d; best = t; } }
    const k = best && S.skus.find((x) => x.sku === best[4]); return k ? k.kind : null;
  }
  function skillsFor(kind) {       // agent-written programs deployed for this kind (engineer agent deploys)
    const out = []; if (!S.agent) return out;
    for (const j of Object.values(S.agent.jobs || {})) { const n = j && j.deploy && j.deploy.skill; if (n && n.startsWith(kind + "_v") && !out.includes(n)) out.push(n); }
    const v = S.agent.versions && S.agent.versions[kind]; if (v && v.skill && v.skill !== "builtin" && !out.includes(v.skill)) out.push(v.skill);
    return out.sort();
  }
  let fcLogN = -1;
  function focusKey() { return S.focus ? S.focus.k + S.focus.id : null; }
  function setFocus(k, id) {
    if ((S.focus ? S.focus.k + S.focus.id : "") === (k ? k + id : "")) return;     // unchanged: no request
    S.focus = k ? { k, id } : null; { const m0 = $("fc-msg"); if (m0) m0.hidden = true; } ACK.unit = null; fcFile = null; fcRegion = null; fcShownKey = "";
    $("focus-card").hidden = !S.focus;
    { const ab = $("fc-an"); if (ab) ab.hidden = !(S.focus && (S.focus.k === "c" || S.focus.k === "r")); }
    if (S.mode === "live" && S.cid) postFocus();
    if (S.focus) {
      loadFocusFiles(); fcLogN = -1; loadUnitLog();
      if (S.view === "iso") { const p = focusPos(); if (p) isoFocus(p[0], p[1], 2.5); }
      if (S.view === "3d" && gl3d) { const p = focusPos();               // the camera goes to it and follows a robot
        if (k === "c" && p) { gl3d.followSel(false); presetGo("cell" + id); }     // the arm preset frames it from the open side
        else if (k === "r" && p) { gl3d.fly(p[0], p[1], 7, false, null); gl3d.followSel(true); } }
      renderFocus(true);
    }
  }
  function postFocus() {
    const body = { cid: S.cid }; if (S.focus) body[S.focus.k === "r" ? "robot" : "cell"] = S.focus.id;
    fetch("api/focus", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) }).catch(() => {});
  }
  setInterval(() => { if (S.focus && S.mode === "live" && S.cid && document.visibilityState === "visible") postFocus(); }, 15000);   // still looking
  function focusPos() {
    if (!S.focus || !S.map) return null;
    if (S.focus.k === "r") { const r = S.robots.get(S.focus.id); return r ? [r.x, r.y] : null; }
    const cl = (S.map.cells || []).find((c) => c.id === S.focus.id); return cl ? cl.base : null;
  }
  function filesFor() {
    const f = FOCUS_FILES[S.focus.k].slice();
    if (S.focus.k === "c" && S.agent) for (const v of Object.values(S.agent.versions || {})) if (v.skill && v.skill !== "builtin") f.push("skills/" + v.skill + ".c");
    return f;
  }
  function loadFocusFiles() {
    for (const f of filesFor()) if (!srcCache.has(f)) {
      srcCache.set(f, null);
      fetch("api/src?f=" + encodeURIComponent(f)).then((r) => r.ok ? r.text() : Promise.reject(r.status))
        .then((t) => { srcCache.set(f, t); renderCode(); }).catch(() => { srcCache.set(f, ""); renderCode(); });
    }
  }
  function regionLines(text, name) {
    const lines = text.split("\n"); let a = -1, b = -1;
    for (let i = 0; i < lines.length; i++) { if (a < 0 && lines[i].includes("/*@region " + name + "*/")) a = i; else if (a >= 0 && lines[i].includes("/*@end*/")) { b = i; break; } }
    return a >= 0 ? [a, b < 0 ? Math.min(lines.length - 1, a + 30) : b] : null;
  }
  function renderCode() {
    if (!S.focus) return;
    const files = filesFor();
    // the live region: the newest decision that names one
    const tr = S.traces.get(focusKey()) || [];
    const withRegion = [...tr].reverse().find((x) => x.region);
    const region = withRegion ? withRegion.region : null;
    let target = fcFile;
    if (region && region !== fcRegion) { for (const f of files) { const t = srcCache.get(f); if (t && regionLines(t, region)) { target = f; break; } } }
    if (!target) target = files[0];
    fcFile = target; fcRegion = region;
    const tabs = $("fc-tabs"); tabs.textContent = "";
    for (const f of files) { const b = document.createElement("button"); b.type = "button"; b.textContent = f.split("/").pop(); b.title = f; b.className = f === fcFile ? "sel" : "";
      b.addEventListener("click", () => { fcFile = f; fcRegion = "__manual"; renderCode(); }); tabs.append(b); }
    const text = srcCache.get(fcFile);
    const pre = $("fc-code"); pre.textContent = "";
    if (text == null) { pre.textContent = "loading " + fcFile + " ..."; return; }
    if (text === "") { pre.textContent = ""; return; }
    const rl = region ? regionLines(text, region) : null;
    const frag = document.createDocumentFragment(); let hlEl = null;
    text.split("\n").forEach((ln, i) => {
      const row = document.createElement("span"); if (rl && i >= rl[0] && i <= rl[1]) { row.className = "hl"; if (!hlEl) hlEl = row; }
      const n = document.createElement("span"); n.className = "ln"; n.textContent = i + 1; row.append(n, document.createTextNode(ln + "\n")); frag.append(row);
    });
    pre.append(frag);
    $("fc-code-note").textContent = rl ? "Highlighted: code for its current task" : "Real source, read-only";
    if (hlEl) pre.scrollTop = Math.max(0, hlEl.offsetTop - 40);
  }
  function renderFocus(force) {
    if (!S.focus) return;
    const key = focusKey(), f = S.focus;
    let title, state;
    if (f.k === "r") { const r = S.robots.get(f.id); title = "Robot " + f.id; state = r ? (STATE_NAMES[r.st] || r.st) + (r.tote ? ", carrying tote " + r.tote : "") : "not on the floor"; }
    if (f.k === "r") {                      // what it is doing for which order (brain order line_assigned): "order 412 line 2 (sheet panel) to arm 3"
      let job = null; for (const o of ORD.values()) { if (o.state === "shipped") continue; o.lines.forEach((L, n) => { if (L && L.robot === f.id && L.state !== "done" && L.state !== "problem") job = { o, n, L }; }); }
      if (job) state += (state ? " · " : "") + "order " + job.o.id + ", line " + (job.n + 1) + " of " + job.o.lines.length + " (" + plainName(job.L.sku) + ") for picking arm " + (job.L.cell + 1);
      else { const t = S.totes.get(S.robots.get(f.id) && S.robots.get(f.id).tote); if (t && t[0] >= 5000) state += (state ? " · " : "") + "order tote " + t[0] + " to shipping"; } }
    else { const h = S.held.get(f.id); title = "Cell " + f.id; state = (S.tool.get(f.id) ? "tool: " + S.tool.get(f.id) : "") + (h ? ", holding item " + h.item : ""); }
    setTxt("fc-title", title + " - focus"); setTxt("fc-state", state);
    renderProc(); renderCtl();
    $("fc-cam-box").hidden = f.k !== "c"; if (f.k === "c") setTxt("fc-cam-note", drawArmView($("fc-cam"), f.id, vnow()));
    const lg = S.ulog.get(key) || [];
    // a process death and its restart lead the drawer for 10 s of run time, above the routine lines (Fable Dec 13)
    { const pin = $("fc-pin"); const now = S.rx || 0; const recent = [];
      const win = []; for (let i = lg.length - 1; i >= 0; i--) { const x = lg[i]; if (now - x[0] > 10e9) break; if (/^(down|restart|dead|died)$/.test(x[1])) win.push(x); }
      win.reverse();                                   // oldest first: the death line itself (it names the OS report), then the latest restart
      const death = win.find((x) => x[1] !== "restart" && /died|reported/.test(x[2])) || win.find((x) => x[1] !== "restart");
      const back = [...win].reverse().find((x) => x[1] === "restart");
      if (back) recent.push(back); if (death) recent.push(death);
      const sig = recent.map((x) => x[0]).join(",");
      if (pin.dataset.sig !== sig) { pin.dataset.sig = sig; pin.textContent = "";
        for (const x of recent.reverse()) { const d = document.createElement("div"); const b = document.createElement("b"); b.textContent = (osWord() || "OS") + " · " + x[1]; d.append(b, document.createTextNode(" " + x[2])); pin.append(d); }
        pin.hidden = !recent.length; } }
    const ol = $("fc-trace");
    const mk = (x) => { const li = document.createElement("li");
      const a = document.createElement("span"); a.className = "tm"; a.textContent = S.t0rx && x[0] ? fmtT((x[0] - S.t0rx) / 1e9) : "";
      const b = document.createElement("span"); b.className = "ev"; b.textContent = x[1] || "";
      const c = document.createElement("span"); c.textContent = x[2] || ""; li.append(a, b, c); return li; };
    if (force || fcLogN < 0 || lg.length < fcLogN || ol.dataset.k !== key) {        // full redraw, newest first
      ol.textContent = ""; ol.dataset.k = key;
      if (!lg.length) { const li = document.createElement("li"); li.textContent = "No decisions logged for it yet."; ol.append(li); }
      const frag = document.createDocumentFragment(); for (let i = lg.length - 1; i >= 0; i--) frag.append(mk(lg[i])); ol.append(frag);
      fcLogN = lg.length; renderCode();
    } else if (lg.length > fcLogN) {                                               // new lines go on top
      if (fcLogN === 0) ol.textContent = "";
      const frag = document.createDocumentFragment(); for (let i = lg.length - 1; i >= fcLogN; i--) frag.append(mk(lg[i])); ol.prepend(frag);
      fcLogN = lg.length; renderCode();
    }
    setTxt("fc-log-note", lg.length ? lg.length + " decisions this run, newest first" : "every decision its code made this run, newest first");
    // QNX messages
    const w = S.watch.get(key);
    const box = $("fc-msgs");
    const note = S.mode === "replay" ? (w ? "recorded" : "not recorded") : S.watchDropped === key ? "Too many viewers; try again" : (w ? "live, 10 per second" : "connecting");
    setTxt("fc-watch-note", note);
    const sigW = w ? w.rx : 0;
    if (box.dataset.sig !== String(sigW)) {
      box.dataset.sig = sigW; box.textContent = "";
      if (w) {
        const fmt = (o) => Object.entries(o || {}).map(([k, v]) => k.padEnd(13) + " " + (typeof v === "number" && !Number.isInteger(v) ? v.toFixed(3) : v)).join("\n");
        const mk = (title, o) => { const d = document.createElement("div"); d.className = "box"; const b = document.createElement("b"); b.textContent = title; const pre = document.createElement("pre"); pre.style.margin = 0; pre.textContent = fmt(o); d.append(b, pre); return d; };
        box.append(mk(f.k === "r" ? "status: robot -> brain (vr_robot_status_t)" : "status: cell -> brain (vr_cell_status_t)", w.status),
                   mk(f.k === "r" ? "reply: brain -> robot (vr_robot_cmd_t)" : "reply: brain -> cell (vr_cell_cmd_t)", w.cmd));
        const extra = document.createElement("div"); extra.className = "wide";       // everything else the process reported with it, as sent
        const rest = Object.entries(w).filter(([k]) => !["t", "src", "k", "rx", "status", "cmd", "robot", "cell"].includes(k))
          .map(([k, v]) => k + ": " + (v && typeof v === "object" ? Object.entries(v).map(([a, b]) => a + " " + b).join(", ") : v));
        extra.textContent = (/emulator/.test(PLAT()) ? "Loop timing (emulator - not representative): " : "") + rest.join(" · "); box.append(extra);
        if (w.tool) S.tool.set(f.id, w.tool);
      }
    }
  }
  $("fc-close").addEventListener("click", () => { setFocus(null); S.sel = null; updateSel(); });

  // ------------------------------------------------------------------ Director: for a visitor who is just watching, the camera goes to
  // where real work is happening right now (from telemetry events) and says what it is in one line. Any touch hands control back.
  const DIR = { on: new URLSearchParams(location.search).get("director") === "1" && new URLSearchParams(location.search).get("capture") !== "1", lastUser: vnow(), cur: null, cands: [], chase: null };   // owner Dec 14 (later): off by default; ?director=1 turns it on
  setTimeout(() => { const b = $("director"); b.classList.toggle("sel", DIR.on); b.textContent = DIR.on ? "Director: on" : "Director: off"; }, 0);
  function dirAdd(pri, pos, caption) {
    if (!pos) return; DIR.cands.push({ pri, pos, caption, t: vnow() }); if (DIR.cands.length > 40) DIR.cands.shift();
  }
  function cellPos(id) { const cl = S.map && (S.map.cells || []).find((c) => c.id === id); return cl ? cl.base : null; }
  function robotPos(id) { const r = S.robots.get(id); return r ? [r.x, r.y] : null; }
  function dirEvent(e) {        // captions are the event's own words (trace "why") or its fields - never written by the page
    if (e.k === "trace" && e.cell != null) {
      const ev = String(e.ev || ""), pri = /exception/.test(ev) ? 7 : /tool/.test(ev) ? 6 : /nudge/.test(ev) ? 6 : /done|held|try/.test(ev) ? 4 : 2;
      dirAdd(pri, cellPos(e.cell), "Cell " + e.cell + ": " + (e.why || ev));
    } else if (e.k === "trace" && e.robot != null) {
      const ev = String(e.ev || ""), pri = /down|restart|exception|collision/.test(ev) ? 7 : /stop|person/.test(ev) ? 6 : 3;
      dirAdd(pri, robotPos(e.robot), "Robot " + e.robot + ": " + (e.why || ev));
    } else if (e.k === "gate" && e.src === "agent") dirAdd(8, S.map && [S.map.w * CM / 2, S.map.h * CM / 2], "Engineer agent, try " + e["try"] + (e.pass ? " (pass): " : " (fail): ") + (e.why || ""));
    else if (e.k === "deploy" && e.src === "agent") dirAdd(9, S.map && [S.map.w * CM / 2, S.map.h * CM / 2], "Engineer agent deployed " + (e.name || e.skill) + (e.lines ? " · " + e.lines + " lines" : "") + (e.sha256 ? " · sha " + String(e.sha256).slice(0, 12) : ""));
    else if (e.k === "rollback" && e.src === "agent") dirAdd(9, S.map && [S.map.w * CM / 2, S.map.h * CM / 2], "Fence tripped, rolled back to " + e.skill + "_v" + e.version + ": " + (e.why || ""));
  }
  for (const ev of ["pointerdown", "wheel", "keydown", "touchstart"]) window.addEventListener(ev, (e) => { if (!(e.target && e.target.closest && e.target.closest("#director"))) DIR.lastUser = vnow(); }, { passive: true });
  function dirTick(now) {
    const active = DIR.on && S.map && S.mode !== "offline" && !S.focus && now - DIR.lastUser > 10000 && (S.view === "3d" || S.view === "iso");
    const cap = $("dir-caption");
    if (!active) { if (!cap.hidden) cap.hidden = true; DIR.cur = null; return; }
    if (DIR.cur && now < DIR.cur.until) return;
    DIR.cands = DIR.cands.filter((c) => now - c.t < 15000);
    if (!DIR.cands.length) { if (DIR.cur && now > DIR.cur.until + 6000) { DIR.cur = null; cap.hidden = true; if (gl3d) gl3d.home(); else isoSet(ISO.rot, 1, 0, 0); } return; }
    const best = DIR.cands.reduce((a, b) => (b.pri > a.pri || (b.pri === a.pri && b.t > a.t)) ? b : a);
    DIR.cands = DIR.cands.filter((c) => c !== best);
    DIR.cur = { until: now + (best.pri >= 8 ? 9000 : 7000) };
    cap.hidden = false; cap.textContent = ""; const chip = document.createElement("span"); chip.className = "dchip"; chip.textContent = "DIRECTOR · automatic · touch to stop";
    cap.append(chip, document.createTextNode(best.caption));
    if (S.view === "3d" && gl3d) gl3d.fly(best.pos[0], best.pos[1], best.pri >= 8 ? 26 : 4.5, false, best.pri >= 8 ? null : [0.5, -1, 0.7]);
    else if (S.view === "iso") isoFocus(best.pos[0], best.pos[1], best.pri >= 8 ? 1 : 2.6);
  }
  $("director").addEventListener("click", () => { DIR.on = !DIR.on; $("director").classList.toggle("sel", DIR.on); $("director").textContent = DIR.on ? "Director: on" : "Director: off"; if (!DIR.on) $("dir-caption").hidden = true; });

  // ------------------------------------------------------------------ simple view: zones, the three-step story, "follow one order"
  const SIMPLE = () => document.body.classList.contains("pm-watch");       // WATCH mode: plain words, zones, follow one order
  function zonesOf(m) {
    // brain map "zones" when the floor carries them (qnx2, Dec 13); else derived from the map: racks / arms+docks / shipping
    if (Array.isArray(m.zones) && m.zones.length) return m.zones.map((z) => {
      const r = z.rect || [z.x0 != null ? z.x0 : z.x, z.y0 != null ? z.y0 : z.y, z.x1 != null ? z.x1 : z.x + z.w, z.y1 != null ? z.y1 : z.y + z.h];
      return { name: String(z.name || "").toUpperCase(), r };
    });
    const box = (pts, pad) => { if (!pts.length) return null; let a = [1e9, 1e9, -1e9, -1e9]; for (const [x, y] of pts) a = [Math.min(a[0], x), Math.min(a[1], y), Math.max(a[2], x), Math.max(a[3], y)]; return [a[0] - pad, a[1] - pad, a[2] + pad, a[3] + pad]; };
    const racks = []; (m.rows || []).forEach((row, j) => { for (let i = 0; i < row.length; i++) if (row[i] === "#") racks.push([(i + 0.5) * CM, (j + 0.5) * CM]); });
    const pick = []; for (const c of m.cells || []) for (const k of ["base", "bin", "order"]) if (c[k]) pick.push(c[k]);
    const out = []; for (const k of ["outbound", "manual"]) if (m[k]) out.push(m[k]); if (Array.isArray(m.outbounds)) for (const o of m.outbounds) if (Array.isArray(o)) out.push(o);
    return [{ name: "STORAGE", r: box(racks, 0.3) }, { name: "PICKING", r: box(pick, 0.8) }, { name: "SHIPPING", r: box(out, 1.0) }].filter((z) => z.r);
  }
  const ZCOL = { STORAGE: "rgba(196,150,90,", PICKING: "rgba(79,209,197,", SHIPPING: "rgba(61,220,151," };
  // the story counters
  const STORY = { fetched: 0, lastWhere: new Map(), lit: [0, 0, 0] };
  function storyTotes(list) {
    for (const t of list) { const p = STORY.lastWhere.get(t[0]); if (p === 0 && t[3] === 1) { STORY.fetched++; lightStep(0); } STORY.lastWhere.set(t[0], t[3]); }
  }
  function lightStep(i) { STORY.lit[i] = vnow() + 1600; }
  function renderStory(now) {
    const m = shiftM();
    const shipped = m.orders_shipped != null ? m.orders_shipped : m.orders_done;
    setTxt("s-shipped", fmtN(shipped)); setTxt("s-shipped2", fmtN(shipped)); setTxt("s-iph", fmtN(m.lines_per_hour));
    setTxt("s-picked", fmtN(m.lines_done)); setTxt("s-fetched", fmtN(STORY.fetched));
    const nAll = (S.map && S.map.robots) || S.robots.size;
    const working = [...S.robots.values()].filter((r) => r.st === 1 || r.st === 2 || r.st === 3).length;
    setTxt("r-robots", S.robots.size ? working + " / " + nAll : "-");
    setTxt("r-problem", fmtN(m.exceptions != null ? m.exceptions : m.lines_manual));
    { const ks = $("kstrip"); if (ks && SHB.restocks.length) { let el = $("r-restocks"); if (!el) { el = document.createElement("div"); el.className = "rail-num"; el.innerHTML = '<div class="rv" id="r-restocks-v"></div><div class="rl">shelf restocks this shift</div>'; el.id = "r-restocks"; ks.insertBefore(el, ks.querySelector(".kq")); }
      setTxt("r-restocks-v", fmtN(SHB.restocks.length)); } }
    const P = STATSD && STATSD.procs, T = P && P.totals;
    setTxt("r-qnx", T ? "Our software: " + fmtN(T.processes) + " QNX processes"   /* owner Dec 14: no deaths count here */
      : (STATSD && STATSD.ipc ? "Our software: separate QNX processes talking by messages" : ""));
    setTxt("r-plat", (S.map && ({ "qnx-qemu": "Running on QNX 8.0 (in an emulator)", "qnx-kvm": "Running on QNX 8.0 (virtual machine)", "qnx-pi4": "Running on QNX 8.0 (Raspberry Pi 4)", "qnx-pi5": "Running on QNX 8.0 (Raspberry Pi 5)", "linux": INTERNAL ? "Running on Linux (development build)" : "Running on a development build" }[S.map.target])) || "Waiting for the brain");
    for (let i = 0; i < 3; i++) $("step" + (i + 1)).classList.toggle("lit", now < STORY.lit[i]);
  }
  $("s-order").addEventListener("click", () => {
    const n = (S.map && S.map.skus) || S.skus.length; if (!n) return;
    const lines = Array.from({ length: 1 + Math.floor(Math.random() * 3) }, () => Math.floor(Math.random() * n));
    cmd({ cmd: "order", lines }, "Your order is in: " + lines.map(plainName).join(", ") + ".");
    FO.want = "next-new";                              // follow the visitor's own order next
    FO.mine = true; DIR.lastUser = -1e9;               // owner Dec 14: the camera follows it shelf -> arm -> shipping, Director on or off
  });
  function plainName(sku) { return skuName(sku).replace(/_/g, " "); }
  function listText(skus) { const c = new Map(); for (const k of skus) c.set(k, (c.get(k) || 0) + 1); return [...c].map(([k, n]) => n + " " + plainName(k)).join(", "); }
  // follow one order end to end (the default Director)
  const ORD = new Map();                               // order -> {id, lines:[{sku,robot,cell,state}], state, t}
  const FO = { order: null, phase: "", until: 0, robot: null, want: null, cap: "" };
  function orderEvent(e) {
    if (e.k !== "order") return;
    let o = ORD.get(e.order);
    if (e.ev === "new") {
      if (!o) { o = { id: e.order, lines: [], state: "new", t: vnow() }; ORD.set(e.order, o); if (ORD.size > 200) ORD.delete(ORD.keys().next().value); }
      if (Array.isArray(e.lines)) o.lines = e.lines.map((sku) => ({ sku, state: "wait" }));
      else if (e.line != null) o.lines[e.line] = { sku: e.sku, state: "wait" };
      if (FO.want === "next-new") { FO.want = null; startFollow(o); }
      return;
    }
    if (!o) return;
    const L = e.line != null ? o.lines[e.line] : null;
    if (e.ev === "line_assigned" && L) { L.robot = e.robot; L.cell = e.cell; L.state = "fetch"; }
    if (e.ev === "line_done" && L) { L.state = "done"; lightStep(1); }
    if ((e.ev === "line_exception" || e.ev === "line_manual") && L) L.state = "problem";
    if (e.ev === "done") { o.state = "done"; o.doneAt = vnow(); lightStep(2); }
    if (e.ev === "shipped") { o.state = "shipped"; lightStep(2); }
    if (FO.order === o.id) followStep(o, e);
  }
  function startFollow(o) {
    FO.order = o.id; FO.phase = "list"; FO.robot = null; FO.until = vnow() + 5000;
    say("New order: " + listText(o.lines.map((l) => l.sku)), "floor");
  }
  function say(text, where) { FO.cap = text; setTxt("story-caption", "Watching one order: " + text); FO.where = where; FO.whereAt = vnow(); }
  function followStep(o, e) {
    const L = e.line != null ? o.lines[e.line] : null;
    if (e.ev === "line_assigned" && L && L.cell != null) { FO.pip = L.cell; FO.pipUntil = vnow() + 60000; }
    if (e.ev === "line_assigned" && L && FO.robot == null) { FO.robot = L.robot; say("A robot drives to the shelves to fetch a tote of " + plainName(L.sku), "robot"); }
    else if (e.ev === "line_done" && L) {
      const left = o.lines.filter((l) => l.state !== "done" && l.state !== "problem").length;
      say("The picking arm put 1 " + plainName(L.sku) + " into the order" + (left ? " - " + left + " to go" : ""), "cell:" + L.cell);
      if (FO.robot === L.robot) FO.robot = null;
      const nxt = o.lines.find((l) => l.state === "fetch"); if (nxt && left) setTimeout(() => { if (FO.order === o.id && FO.robot == null) { FO.robot = nxt.robot; say("Next: a robot brings a tote of " + plainName(nxt.sku), "robot"); } }, 2500);
    }
    else if ((e.ev === "line_exception" || e.ev === "line_manual") && L) say("No robot could pick the " + plainName(L.sku) + " - it goes to the problem shelf", "problem");
    else if (e.ev === "done") { FO.robot = null; say("Order complete - it goes to shipping", "shipping"); FO.until = vnow() + 9000; FO.phase = "ship"; }
    else if (e.ev === "shipped") { say("Shipped!", "shipping"); FO.until = vnow() + 5000; FO.phase = "ship"; }
  }
  function renderShopList() {
    const box = $("shoplist"); const o = FO.order != null ? ORD.get(FO.order) : null;
    if (!o || !SIMPLE()) { box.hidden = true; return; }
    const sig = o.id + ":" + o.lines.map((l) => l.state).join(",");
    if (box.dataset.sig === sig) return; box.dataset.sig = sig; box.hidden = false; box.textContent = "";
    for (const l of o.lines) { const sp = document.createElement("span"); sp.className = l.state === "done" ? "done" : l.state === "problem" ? "problem" : ""; sp.textContent = (l.state === "done" ? "✓ " : "") + "1 " + plainName(l.sku); box.append(sp); }
  }
  function followTick(now) {
    if (!SIMPLE() || !(DIR.on || FO.mine) || !S.map) { if (gl3d && gl3d.followRobot) gl3d.followRobot(null); return; }
    const o = FO.order != null ? ORD.get(FO.order) : null;
    const finished = o && (o.state === "shipped" || (o.state === "done" && now > FO.until)) && now > FO.until;
    if (FO.mine) { if (o && (finished || (o.state === "new" && !o.lines.some((l) => l.state !== "wait") && now - o.t > 600000) || now - o.t > 1200000)) FO.mine = false;   // the visitor's order only (up to 10 min in line), then stop
      else if (o && o.state === "new" && !o.lines.some((l) => l.state !== "wait") && now - o.t > 8000 && now - (FO.waitAt || 0) > 1000) { FO.waitAt = now;
        setTxt("story-caption", "Watching your order: in line for a free robot (" + Math.round((now - o.t) / 1000) + " s)"); } }
    else if (!o || finished || (o.state === "new" && now - o.t > 120000)) {
      const cand = [...ORD.values()].filter((x) => x.state === "new" && x.lines.length && x.lines.some((l) => l.state === "wait" || l.state === "fetch")).pop();
      if (cand && cand.id !== FO.order) startFollow(cand);
      else if (!o) setTxt("story-caption", LAY2 ? floorNow() : "Waiting for the next order");
    }
    const idle = now - DIR.lastUser > 10000;
    if (gl3d && gl3d.followRobot) {          // idle: fly to the order's robot once, then ride along with it
      // the worker: the followed order's robot, else one carrying a tote (kept at least 20 s), else any robot that is moving
      let wid = FO.robot != null && S.robots.has(FO.robot) ? FO.robot : null;
      if (wid == null && idle && S.view === "3d") { const cur = DIR.chase != null ? S.robots.get(DIR.chase) : null;
        if (cur && cur.st !== 5 && now - (DIR.chaseAt || 0) < 20000) wid = DIR.chase;
        else { const rs = [...S.robots.values()].filter((x) => x.st !== 5 && x.st !== 6); const pick = rs.find((x) => x.tote && x.tote < 5000 && x.id !== DIR.chase) || rs.find((x) => x.tote) || rs[0]; wid = pick ? pick.id : null; } }
      const r = idle && wid != null && S.view === "3d" ? S.robots.get(wid) : null;
      if (r && DIR.chase !== wid) { gl3d.fly(r.x, r.y, 7, false, [0.4, -0.9, 0.8]); DIR.chase = wid; DIR.chaseAt = now; }
      if (!idle) DIR.chase = null;
      gl3d.followRobot(r ? wid : null, r ? wid : FO.robot, !!r && now - (DIR.chaseAt || 0) > 1500); }
    if (!idle) return;
    // camera: robot -> follow; cell -> that arm; shipping / problem shelf -> there; list -> whole floor
    if (FO.where && FO.whereAt && now - FO.whereAt < 400) {
      const m = S.map; let pt = null, dist = 5;
      if (FO.where.startsWith("cell:")) { const ci = +FO.where.slice(5); FO.pip = ci; FO.pipUntil = now + 15000;
        const cl = FO.mine ? (m.cells || []).find((c) => c.id === ci) : null; if (cl && (cl.bin || cl.base)) { pt = cl.bin || cl.base; dist = 4; } else FO.where = "floor"; }   // the visitor's order: to the arm that picks it
      else if (FO.where === "shipping") { pt = m.outbound; dist = 10; }
      else if (FO.where === "problem") { pt = m.manual; dist = 9; }
      else if (FO.where === "robot") FO.where = FO.mine ? "" : "floor";   // the visitor's order: the camera rides with that robot instead          // a robot on its way: whole floor, that robot highlighted with its path
      if (pt) { if (S.view === "3d" && gl3d) gl3d.fly(pt[0], pt[1], dist, false, [0.3, -0.8, 1.0]); else if (S.view === "iso") isoFocus(pt[0], pt[1], 2.0); }
      else if (FO.where === "floor") { if (gl3d) gl3d.home(); else if (S.view === "iso") isoSet(ISO.rot, 1, 0, 0); }
      FO.whereAt = 0;
    }

  }
  // four page modes: WATCH | ANALYZE | ENGINEER | SET UP (one visible at a time; #analyze etc. in the URL)
  const PAGE_MODES = ["watch", "analyze", "engineer", "brain", "agents"];   // Set up removed (owner, Dec 14)
  function setPageMode(md) {
    if (!PAGE_MODES.includes(md)) md = "watch";
    if (md === "agents" && AN_AGENTS) md = "engineer";       // owner Dec 14: agent threads live on Engineer; no Agents tab (film capture keeps it)
    for (const x of PAGE_MODES) { document.body.classList.toggle("pm-" + x, x === md); $("m-" + x).hidden = x !== md; }
    for (const b of document.querySelectorAll("#modes button")) b.classList.toggle("sel", b.dataset.m === md);
    if (location.hash.slice(1) !== md) history.replaceState(null, "", md === "watch" ? location.pathname + location.search : "#" + md);
    staticLayer = null; ISO.layer = null; fc.width = 0; try { if (gl3d && gl3d.rebuild) gl3d.rebuild(); } catch (e) { /* 3D not set up yet */ }
    S.pageMode = md; if (md === "engineer") setTimeout(() => showEn(enTab), 0);
    if (md === "analyze") setTimeout(() => renderPlots(true), 0);     // after the whole script has run
    if (md === "brain") setTimeout(() => { try { if (!plotsBuilt || plotsTarget !== PLAT()) buildPlots(); logPlace(); if (STATSD) renderOne("late"); } catch (e) { /* plots not ready yet */ } }, 0);   // Brain tab: the arm-loop card
    if (md === "analyze" && AN_AGENTS) setTimeout(() => { anAgentsPlace(); $("si").hidden = false; if (!SI && !LRN) loadSI(); else if (SI) renderSI(); }, 0);
    if (md === "agents") setTimeout(() => renderAgents(), 0);
    if (md === "setup") setTimeout(() => { try { fdDraw(); } catch (e) { /* not ready */ } }, 0);
  }
  for (const b of document.querySelectorAll("#modes button")) b.addEventListener("click", () => setPageMode(b.dataset.m));
  { const pg = new URLSearchParams(location.search).get("page"); if (pg && document.querySelector('#modes button[data-m="' + pg.replace(/[^a-z]/g, "") + '"]')) setTimeout(() => setPageMode(pg.replace(/[^a-z]/g, "")), 0); }   /* ?page=analyze opens that page */
  setPageMode(new URLSearchParams(location.search).get("details") === "1" ? "setup" : location.hash.slice(1) || "watch");
  $("w-kill").addEventListener("click", () => $("kill").click());
  $("w-person").addEventListener("click", () => $("person").click());

  // ------------------------------------------------------------------ ANALYZE: the scientific view (hub "stats" stream)
  // Built with the dataviz procedure: form first; colour by job from DESIGN.md tokens (identity = --s1.. fixed order,
  // magnitude = the --q ramp, state = status colour + icon + word); 2 px lines, bars <= 24 px with 4 px rounded data ends
  // on a baseline and 2 px gaps; dashed reference lines in --ink-2 with name and number; hover tooltips; a table per plot.
  let STATSD = null, plotsBuilt = false, heatMode = "visits";
  const C = { ink: "#152120", ink2: "#53625f", ink3: "#8a9794", line: "#d5dcda", surf: "#ffffff", surf2: "#e9eeec", acc: "#00766c",
    s: ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"], q: ["#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#0f4a96"],
    good: "#0aac23", warning: "#fbb315", critical: "#dc3c3d", grey: "#c3ccc9" };
  const FONT = "12px 'IBM Plex Sans', system-ui, sans-serif";
  function shortName(t) { t = String(t).replace(/ \([^)]*\)$/, ""); return t.length > 18 ? t.slice(0, 17) + "…" : t; }   // chart labels: no cut words mid-way
  const PLAT = () => ({ "qnx-qemu": "QNX 8.0 in an emulator", "qnx-kvm": "QNX 8.0 in a virtual machine", "qnx-pi4": "QNX 8.0 on a Raspberry Pi 4", "qnx-pi5": "QNX 8.0 on a Raspberry Pi 5", "linux": INTERNAL ? "Linux" : "a development build" }[(STATSD && STATSD.target) || (S.map && S.map.target)] || "platform not reported");
  const PLOTS = [
    { id: "qnx", t: "Our software on QNX", unit: "", how: "Each robot, arm and AI-written skill is its own process of our software; they talk only by messages." },
    { id: "thr", t: "Throughput", unit: "items per hour", how: "Items picked each minute, times 60. Dashed: run average." },
    { id: "cyc", t: "Order cycle time", unit: "s", how: "Time from order placed to order shipped. Dashed: median and p95." },
    { id: "util", t: "Robot utilisation", unit: "% of robot time", how: "Share of robot time in each state, sampled 10 times a second. Carrying = moving with a tote." },
    { id: "heat", t: "Traffic heatmap", unit: "robot-seconds per grid cell", how: "Seconds robots spent in each floor cell. 'Where robots wait' counts waiting time only." },
    { id: "prod", t: "First-try pick success by product", unit: "%", how: "Picks that held on the first try, with 95% interval. Grey: fewer than 10 picks." },
    { id: "ladder", t: "Try ladder", unit: "items", how: "Where each item was finally picked, or sent to the problem shelf." },
    { id: "arm", t: "Time to find the grasp", unit: "ms", how: "From camera picture to chosen grasp point. Dashed: median." },
    { id: "late", t: "Arm control-loop lateness", unit: "µs", how: "Worst lateness of the 1,000-per-second arm loop in each task." },
    { id: "safe", t: "Robot separation", unit: "m", how: "Closest distance between any two robots, each second. Dashed: bodies touching." },
    { id: "stock", t: "Stock left", unit: "items", how: "Items left per product, lowest first. Low = under 20% of the fullest." },
  ];
  const HITS = {};                                     // plot id -> [{x,y,w,h,tip}] or {line:[[x,y,tip],...]}
  const tipEl = document.createElement("div"); tipEl.className = "tip"; tipEl.hidden = true; document.body.append(tipEl);
  let plotsTarget = null;
  const EMU = () => /emulator/.test(PLAT());
  function plotOrder() {
    const list = PLOTS.slice(); const i = list.findIndex((p) => p.id === "late"); list.splice(i, 1); return list;   // public build: no loop-lateness card
    const late = null;
    if (EMU()) { list.push(Object.assign({}, late, { t: "Loop timing (emulator - not representative)" })); }
    else if (["qnx-pi4", "qnx-pi5", "qnx-kvm"].includes(S.map && S.map.target)) list.splice(1, 0, Object.assign({}, late, { t: "Arm loop lateness" })); else list.push(late);   // the card's platform headline says where
    return list;
  }
  function buildPlots() {
    const GRP = { thr: "plots-pick", safe: "plots-floor", cyc: "plots-floor", util: "plots-floor", heat: "plots-floor", prod: "plots-pick", ladder: "plots-pick", arm: "plots-pick", stock: "plots-pick" };
    for (const b of ["plots-floor", "plots-pick", "plots"]) $(b).textContent = ""; plotsTarget = PLAT();
    for (const p of plotOrder()) { const box = $(GRP[p.id] || "plots");
      const d = document.createElement("div"); d.className = "plot"; d.id = "pl-" + p.id;
      d.innerHTML = '<div class="ph"><span class="pt"></span><span class="pk"></span></div><canvas></canvas><div class="legend-row"></div><div class="ptable" hidden></div><div class="pm"></div><div class="pf"><span class="pn"></span><span class="pb"></span></div>';
      const pt = d.querySelector(".pt"); pt.textContent = p.t + " "; if (p.unit) { const sm = document.createElement("small"); sm.textContent = "(" + p.unit + ")"; pt.append(sm); }
      d.querySelector(".pm").textContent = p.how; d.querySelector(".pm").title = p.how;
      const pb = d.querySelector(".pb");
      if (p.id === "heat") { const tg = document.createElement("button"); tg.type = "button"; tg.textContent = "Where robots wait"; tg.addEventListener("click", () => { heatMode = heatMode === "visits" ? "wait" : "visits"; tg.classList.toggle("tg", heatMode === "wait"); renderPlots(true); }); pb.append(tg); }
      const tb = document.createElement("button"); tb.type = "button"; tb.textContent = "Table"; tb.addEventListener("click", () => { const t = d.querySelector(".ptable"); t.hidden = !t.hidden; tb.classList.toggle("tg", !t.hidden); d.querySelector("canvas").hidden = !t.hidden; renderPlots(true); }); pb.append(tb);
      const csv = document.createElement("button"); csv.type = "button"; csv.textContent = "CSV"; csv.addEventListener("click", () => exportCsv(p.id)); pb.append(csv);
      const cvs = d.querySelector("canvas");
      cvs.addEventListener("mousemove", (e) => hover(p.id, cvs, e)); cvs.addEventListener("mouseleave", () => { tipEl.hidden = true; renderPlots(true); });
      box.append(d);
    }
    plotsBuilt = true;
  }
  function hover(id, cvs, e) {
    const r = cvs.getBoundingClientRect(), x = e.clientX - r.left, y = e.clientY - r.top; const H = HITS[id]; if (!H) return;
    let tip = null, cx = null;
    if (H.line) { let best = null, bd = 1e9; for (const p of H.line) { const d = Math.abs(p[0] - x); if (d < bd) { bd = d; best = p; } } if (best && bd < 40) { tip = best[2]; cx = best[0]; } }
    if (H.rects) for (const h of H.rects) if (x >= h.x - 2 && x <= h.x + h.w + 2 && y >= h.y - 3 && y <= h.y + h.h + 3) { tip = h.tip; break; }
    if (!tip) { tipEl.hidden = true; return; }
    tipEl.hidden = false; tipEl.textContent = tip; tipEl.style.left = (e.clientX + 12) + "px"; tipEl.style.top = (e.clientY - 28) + "px";
    if (cx != null) { renderOne(id); const [g, , h] = ctx(id, true); g.strokeStyle = C.ink3; g.beginPath(); g.moveTo(cx, 6); g.lineTo(cx, h - 18); g.stroke(); }
  }
  function ctx(id, keep) { const c = document.querySelector("#pl-" + id + " canvas"); const w = c.clientWidth || 340, h = c.clientHeight || 132; const r = Math.min(2, window.devicePixelRatio || 1);
    if (c.width !== Math.round(w * r) || c.height !== Math.round(h * r)) { c.width = Math.round(w * r); c.height = Math.round(h * r); }
    const g = c.getContext("2d"); g.setTransform(r, 0, 0, r, 0, 0); if (!keep) { g.clearRect(0, 0, w, h); HITS[id] = { rects: [] }; } g.font = FONT; g.lineWidth = 1; return [g, w, h]; }
  function meta(id, key, n) { const d = $("pl-" + id); d.querySelector(".pk").textContent = key; d.querySelector(".pn").textContent = "n = " + n + (AN_AGENTS ? "" : " · " + PLAT()); }
  function legend(id, items) { const L = document.querySelector("#pl-" + id + " .legend-row"); const sig = JSON.stringify(items); if (L.dataset.sig === sig) return; L.dataset.sig = sig; L.textContent = "";
    for (const [col, txt, border] of items) { const sp = document.createElement("span"); const i = document.createElement("i"); i.style.background = col; if (border) i.style.border = "1px solid " + C.ink3; sp.append(i, document.createTextNode(txt)); L.append(sp); } }
  function nice(v) { if (v <= 0) return 1; const e = Math.pow(10, Math.floor(Math.log10(v))); const f = v / e; return (f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10) * e; }
  function yaxis(g, w, x0, y0, y1, lo, hi, fmt) {        // hairline grid + ink-2 ticks, clean numbers
    g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath();
    for (let i = 0; i <= 3; i++) { const v = lo + (hi - lo) * i / 3, y = y0 - (y0 - y1) * i / 3; g.moveTo(x0, y + 0.5); g.lineTo(w - 4, y + 0.5); g.fillText(fmt ? fmt(v) : fmtN(v, hi - lo < 5 ? 1 : 0), x0 - 4, y + 4); }
    g.stroke();
  }
  function refLine(g, x0, x1, y, label) { g.save(); g.strokeStyle = C.ink2; g.lineWidth = 1.5; g.setLineDash([6, 4]); g.beginPath(); g.moveTo(x0, y); g.lineTo(x1, y); g.stroke(); g.restore(); g.fillStyle = C.ink2; g.textAlign = "right"; g.fillText(label, x1, y - 3); }
  function vRef(g, x, y0, y1, label) { g.save(); g.strokeStyle = C.ink2; g.lineWidth = 1.5; g.setLineDash([6, 4]); g.beginPath(); g.moveTo(x, y0); g.lineTo(x, y1); g.stroke(); g.restore(); g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(label, x + 3, y1 + 10); }
  function hbar(g, x, y, w, h, col) { if (w <= 0) return; const r = Math.min(4, w / 2, h / 2); g.fillStyle = col; g.beginPath(); g.moveTo(x, y); g.lineTo(x + w - r, y); g.arcTo(x + w, y, x + w, y + r, r); g.lineTo(x + w, y + h - r); g.arcTo(x + w, y + h, x + w - r, y + h, r); g.lineTo(x, y + h); g.closePath(); g.fill(); }
  function vbar(g, x, y0, w, h, col) { if (h <= 0) return; const r = Math.min(4, w / 2, h / 2), y = y0 - h; g.fillStyle = col; g.beginPath(); g.moveTo(x, y0); g.lineTo(x, y + r); g.arcTo(x, y, x + r, y, r); g.lineTo(x + w - r, y); g.arcTo(x + w, y, x + w, y + r, r); g.lineTo(x + w, y0); g.closePath(); g.fill(); }
  function none(g, msg) { g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(msg, 8, 18); }
  function quant(a, q) { if (!a.length) return null; const b = [...a].sort((x, y) => x - y); return b[Math.min(b.length - 1, Math.floor(q * (b.length - 1) + 0.5))]; }
  function wilson(k, n) { if (!n) return [0, 0]; const z = 1.96, p = k / n, d = 1 + z * z / n, c = p + z * z / (2 * n), m = z * Math.sqrt(p * (1 - p) / n + z * z / (4 * n * n)); return [(c - m) / d, (c + m) / d]; }
  function histo(g, x0, y0, x1, y1, vals, unit, id, nb) {        // columns from one baseline, 2 px gaps, labelled axis ends
    const lo = Math.min(...vals), hi = Math.max(...vals); const n = nb || 14; const bw = (hi - lo) / n || 1; const c = new Array(n).fill(0);
    for (const v of vals) c[Math.min(n - 1, Math.floor((v - lo) / bw))]++;
    const ym = nice(Math.max(...c)); yaxis(g, x1 + 4, x0, y0, y1, 0, ym);
    const W = (x1 - x0) / n, bwid = Math.min(24, W - 2);
    c.forEach((v, i) => { const h = (y0 - y1) * v / ym, x = x0 + i * W + (W - bwid) / 2; vbar(g, x, y0, bwid, h, C.s[0]); HITS[id].rects.push({ x, y: y0 - Math.max(h, 6), w: bwid, h: Math.max(h, 6), tip: fmtN(lo + i * bw, 1) + "–" + fmtN(lo + (i + 1) * bw, 1) + " " + unit + ": " + v }); });
    g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(fmtN(lo, 1) + " " + unit, x0, y0 + 13); g.textAlign = "right"; g.fillText(fmtN(hi, 1) + " " + unit, x1, y0 + 13);
    return { lo, hi, X: (v) => x0 + (x1 - x0) * (v - lo) / ((hi - lo) || 1) };
  }
  // ------------------------------------------------------------------ ANALYZE > Stress test: the same warehouse on QNX and on Linux
  // under growing background load (results JSON from hub/stress.py: qnx2's ramp runs). Small multiples, one stepped line
  // per system in fixed identity colours, named at the line end; each repeat a dot; the limits fixed before the test as
  // dashed lines with their value; a verdict grid (icon + word) and one sentence composed by rules from the numbers.
  let STR = null, stTab = "run", stLoading = false;
  const ST_COL = { qnx: C.s[0], linux: C.s[1], linux_fifo: C.s[2] };
  const ST_PANELS = [
    { id: "lines", t: "Order lines finished in each step", unit: "lines", get: (r) => r.lines_done, how: "Work done: lines the warehouse finished in the step. Each run is a dot.", head: true },
    { id: "age", t: "Oldest robot report the brain acted on", unit: "ms", log: true, get: (r) => r.status_age_max_ms, how: "Worst age of a robot's status when the brain used it to decide. Log scale." },
  ];
  // Repeats: lines and labels use the confirmatory runs (def2_status "confirmatory"); the exploratory first run stays as dots only.
  // With no confirmatory run yet, the judged runs stand in (and the sentence says "First run only:").
  function stBase() { const all = STR.results || []; const conf = all.filter((r) => r.def2_status === "confirmatory"); if (conf.length) return { rows: conf, conf: true };
    const judged = all.filter((r) => typeof r.def2_status === "string"); return { rows: judged.length ? judged : all, conf: false }; }
  function stepShort(st) { const s2 = STR.load_steps.find((x) => x.step === st); const w = s2 ? s2.workers_per_vcpu : st; return w ? w + " per vCPU" : "idle"; }
  function stFlags(arm) {          // [{step, k, n, notes}] where definition 2 flagged this system in the base runs
    const B = stBase().rows, out = [];
    for (const st of STR.load_steps.map((x) => x.step)) { const rs = B.filter((r) => r.arm === arm && r.step === st && typeof r.def2_stops_working === "boolean"); const k = rs.filter((r) => r.def2_stops_working).length;
      if (k) out.push({ step: st, k, n: rs.length, notes: [...new Set(rs.filter((r) => r.def2_stops_working && r.note).map((r) => String(r.note)))] }); }
    return out;
  }
  function med(a) { const b = a.filter((v) => v != null && isFinite(v)).sort((x, y) => x - y); if (!b.length) return null; const m = b.length >> 1; return b.length % 2 ? b[m] : (b[m - 1] + b[m]) / 2; }
  function stVals(arm, step, get, rows) { return (rows || STR.results).filter((r) => r.arm === arm && r.step === step).map(get).filter((v) => v != null && isFinite(v)); }
  function stCompact(on) { $("stress").classList.toggle("compact", on); $("st-compact").classList.toggle("sel", on); if (STR) setTimeout(renderStress, 0); }
  // the under-load proof (organisers' rule: our software on QNX only, one recording, no second platform), from api/loadproof
  let LP = null;
  async function loadProof() {
    if (LP !== null) return; LP = false;
    try { const r = await fetch("api/loadproof"); LP = r.ok ? await r.json() : false; } catch (e) { LP = false; }
    const box = $("loadproof"); if (!LP || LP.workers_per_vcpu == null) { box.hidden = true; return; }
    const mins = Math.round(LP.load_s / 60);
    setTxt("lp-text", "Under heavy background load (" + LP.workers_per_vcpu + " busy workers per processor, " + (mins >= 1 ? mins + " minute" + (mins === 1 ? "" : "s") : LP.load_s + " s") + "): "
      + (LP.safety_breaks === 0 ? "safety distance kept every time (0 breaks)" : "safety distance broken " + LP.safety_breaks + " time" + (LP.safety_breaks === 1 ? "" : "s"))
      + (LP.lines_done != null ? ", " + fmtN(LP.lines_done) + " order lines finished." : "."));
    setTxt("lp-src", "Our software on " + (TARGETS[LP.target] || "QNX") + " · recording " + LP.run + " · robots, items and physics simulated");
    box.hidden = false;
  }
  setTimeout(loadProof, 3000);                       // the card is ready before anyone opens Analyze
  function showAn(tab) {
    loadProof();
    if (!INTERNAL && String(tab).startsWith("stress")) tab = "run";
    if (tab === "stress-compact") { tab = "stress"; stCompact(true); }
    stTab = tab; for (const b of document.querySelectorAll(".an-tabs button")) b.classList.toggle("sel", b.dataset.an === tab);
    $("an-run").hidden = tab !== "run"; $("stress").hidden = tab !== "stress"; setTxt("an-title", tab === "run" ? "Run analysis" : "Stress test");
    if (tab === "stress") loadStress(); else renderPlots(true);
  }
  for (const b of document.querySelectorAll(".an-tabs button")) b.addEventListener("click", () => showAn(b.dataset.an));
  async function loadStress() {
    if (stLoading) return; stLoading = true;
    try { const r = await fetch("api/stress"); STR = r.ok ? await r.json() : null; if (!r.ok) setTxt("st-q", "No stress results yet."); }
    catch (e) { STR = null; setTxt("st-q", "No stress results yet."); }
    stLoading = false;
    if (STR && (!Array.isArray(STR.results) || !STR.results.length)) { setTxt("st-q", "No finished stress steps yet."); STR = null; }
    if (STR) { if (!Array.isArray(STR.arms)) STR.arms = [...new Set(STR.results.map((r) => r.arm))].map((id) => ({ id, label: id }));
      if (!Array.isArray(STR.load_steps)) STR.load_steps = [...new Set(STR.results.map((r) => r.step))].sort((a, b) => a - b).map((st) => ({ step: st, workers_per_vcpu: st, label: st ? st + " per vCPU" : "idle" }));
      if (!STR.thresholds) STR.thresholds = {};
      renderStress(); }
  }
  $("st-compact").addEventListener("click", () => stCompact(!$("stress").classList.contains("compact")));
  $("st-tbl-btn").addEventListener("click", () => { const t = $("st-ntab"); t.hidden = !t.hidden; $("st-tbl-btn").textContent = t.hidden ? "Show the numbers" : "Hide the numbers"; });
  function stepLabel(st) { const s = STR.load_steps.find((x) => x.step === st); return s ? s.label : "step " + st; }
  function renderStress() {
    const T = STR.thresholds || {}, arms = STR.arms || [], steps = (STR.load_steps || []).map((s) => s.step);
    const plat = (a) => a.target === "qnx-kvm" ? "virtual machine" : a.target === "qnx-qemu" ? "emulator" : a.target === "qnx-pi4" ? "Raspberry Pi 4" : a.target === "qnx-pi5" ? "Raspberry Pi 5" : "virtual machine";
    setTxt("st-q", "The same warehouse program" + (STR.robots ? " (" + STR.robots + " robots)" : "") + " on " + arms.map((a) => a.label).join(", ") + ", each in its own " + plat(arms[0] || {}) + " on " + (STR.host || "one host") +
      ", while background work grows step by step" + (STR.repeats ? " · " + STR.repeats + (STR.repeats === 1 ? " repeat so far" : " repeats") : "") + ". Every number below is measured; the world is simulated.");
    const box = $("st-panels");
    if (box.dataset.built !== "1") { box.textContent = ""; for (const p of ST_PANELS) { const d = document.createElement("div"); d.className = "plot" + (p.head ? " head" : ""); d.id = "st-" + p.id;
      const h = document.createElement("h3"); h.textContent = p.t + " (" + p.unit + ")" + (() => { const b = stBase(), n = new Set(b.rows.map((r) => r.repeat)).size; return " · line: median of " + n + (b.conf ? " confirming run" : " run") + (n === 1 ? "" : "s") + (b.conf && b.rows.length < STR.results.length ? "; hollow dots: first (exploratory) run" : ""); })(); const cv = document.createElement("canvas"); const m = document.createElement("div"); m.className = "pm"; m.textContent = p.how;
      d.append(h, cv); if (p.head) { const l2 = document.createElement("div"); l2.className = "st-d2"; d.append(l2); } d.append(m); box.append(d); cv.addEventListener("mousemove", (e) => stTip(p.id, e)); cv.addEventListener("mouseleave", () => { tipEl.hidden = true; }); } box.dataset.built = "1"; }
    for (const p of ST_PANELS) { try { stDraw(p, arms, steps, T); } catch (e) { console.warn("stress panel " + p.id, e); } }   // one bad panel never blanks the rest
    // verdict grid by the pre-declared limits
    const vt = $("st-vtab"); vt.textContent = "";
    const hr = document.createElement("tr"); hr.append(Object.assign(document.createElement("th"), { textContent: "" })); for (const s of steps) hr.append(Object.assign(document.createElement("th"), { textContent: stepLabel(s) })); vt.append(hr);
    for (const a of arms) { const tr = document.createElement("tr"); const th = document.createElement("th"); th.textContent = a.label; tr.append(th);
      for (const s of steps) { const rs = stBase().rows.filter((r) => r.arm === a.id && r.step === s); const td = document.createElement("td");
        if (!rs.length) td.textContent = "not run"; else { const bad = rs.filter((r) => r.verdict === "breaks"); td.className = bad.length ? "v-bad" : "v-ok";
          td.textContent = bad.length ? "breaks in " + bad.length + " of " + rs.length + ": " + [...new Set(bad.map((r) => r.why))].join("; ") : "holds" + (rs.length > 1 ? " (" + rs.length + " of " + rs.length + ")" : ""); }
        tr.append(td); } vt.append(tr); }
    setTxt("st-summary", stSentence(arms, steps));
    // the numbers, one row per run and step
    const nt = $("st-ntab"); nt.textContent = "";
    const cols = [["arm", (r) => (arms.find((a) => a.id === r.arm) || {}).label || r.arm], ["step", (r) => stepLabel(r.step)], ["repeat", (r) => r.repeat], ["lines", (r) => r.lines_done], ["lines/h", (r) => r.lines_per_hour],
      ["report age max ms", (r) => r.status_age_max_ms], ["loop p99 ms", (r) => r.robot_late_p99_us != null ? fmtN(r.robot_late_p99_us / 1000, 2) : "-"], ["loop max ms", (r) => r.robot_late_max_us != null ? fmtN(r.robot_late_max_us / 1000, 1) : "-"],
      ["late cycles %", (r) => r.late_share != null ? fmtN(r.late_share * 100, 3) : "-"], ["stop p99 ms", (r) => r.stop_react_p99_ms], ["stop max ms", (r) => r.stop_react_max_ms], ["contacts", (r) => r.contacts], ["min sep m", (r) => r.min_sep_m], ["lease holds", (r) => r.lease_holds], ["verdict", (r) => r.verdict + (r.why ? ": " + r.why : "")]];
    const h2 = document.createElement("tr"); for (const [k] of cols) h2.append(Object.assign(document.createElement("th"), { textContent: k })); nt.append(h2);
    for (const r of STR.results) { const tr = document.createElement("tr"); for (const [, f] of cols) { const v = f(r); tr.append(Object.assign(document.createElement("td"), { textContent: v == null ? "-" : typeof v === "number" ? fmtN(v, Number.isInteger(v) ? 0 : 2) : v })); } nt.append(tr); }
    setTxt("st-fine", [STR.kernel ? "Linux kernel: " + STR.kernel + " (stock)" : "", STR.not_tested ? STR.not_tested.charAt(0).toUpperCase() + STR.not_tested.slice(1) : "", STR.guest ? "Each guest: " + STR.guest : "",
      STR.protocol ? "Protocol fixed before the first run: " + STR.protocol : "", STR.started_utc ? "Started " + STR.started_utc : "", STR.source ? "Source: " + STR.source : ""].filter(Boolean).join(" · "));
  }
  const ST_HITS = {};
  function stDraw(p, arms, steps, T) {
    const cv = document.querySelector("#st-" + p.id + " canvas"); const w = cv.clientWidth || 500, h = cv.clientHeight || 190, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr) || cv.height !== Math.round(h * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0); g.clearRect(0, 0, w, h); g.font = FONT; ST_HITS[p.id] = [];
    const labW = Math.min(p.head ? 380 : 190, w * (p.head ? 0.24 : 0.26)), x0 = 46, x1 = w - labW, y0 = h - 30, y1 = 10;
    let all = []; for (const a of arms) for (const s of steps) all = all.concat(stVals(a.id, s, p.get));
    const lim = p.lim ? p.lim(T) : null; if (lim != null && isFinite(lim)) all.push(lim);
    if (!all.length) { g.fillStyle = C.ink2; g.fillText("Not measured.", 8, 18); return; }
    let lo, hi, Y;
    if (p.log) { const pos = all.filter((v) => v > 0); lo = Math.pow(10, Math.floor(Math.log10(Math.min(...pos)))); hi = Math.pow(10, Math.ceil(Math.log10(Math.max(...pos) * 1.05)));
      Y = (v) => y0 - (y0 - y1) * (Math.log10(Math.max(v, lo)) - Math.log10(lo)) / (Math.log10(hi) - Math.log10(lo));
      g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath(); for (let v = lo; v <= hi * 1.001; v *= 10) { const y = Y(v); g.moveTo(x0, y + 0.5); g.lineTo(x1, y + 0.5); g.fillText(fmtN(v, v < 1 ? 1 : 0), x0 - 4, y + 4); } g.stroke(); }
    else { lo = 0; const stp = nice((Math.max(...all) * 1.1 || 1) / 4), nT = Math.max(1, Math.ceil(Math.max(...all) * 1.1 / stp)); hi = stp * nT; Y = (v) => y0 - (y0 - y1) * v / hi;   // clean ticks: 0, step, 2 step...
      g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath(); for (let i = 0; i <= nT; i++) { const v = stp * i, y = Y(v); g.moveTo(x0, y + 0.5); g.lineTo(x1, y + 0.5); g.fillText(fmtN(v, stp < 1 ? 1 : 0), x0 - 4, y + 4); } g.stroke(); }
    const band = (x1 - x0) / steps.length, X = (i) => x0 + band * (i + 0.5);
    g.fillStyle = C.ink2; g.textAlign = "center"; steps.forEach((s, i) => { const L = STR.load_steps.find((q) => q.step === s); g.fillText(L && L.workers_per_vcpu ? L.workers_per_vcpu + " per vCPU" : "idle", X(i), y0 + 14); });
    g.textAlign = "left"; g.fillText("background workers →", x0, y0 + 27);
    if (lim != null) { const y = Y(lim); g.save(); g.strokeStyle = C.ink2; g.lineWidth = 1.5; g.setLineDash([6, 4]); g.beginPath(); g.moveTo(x0, y); g.lineTo(x1, y); g.stroke(); g.restore(); g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(p.limTxt(T), x0 + 4, y - 4); }
    const ends = [], d2list = [];
    arms.forEach((a, ai) => {
      const col = ST_COL[a.id] || C.s[3 + ai]; const base = stBase().rows; const pts = steps.map((s, i) => [i, med(stVals(a.id, s, p.get, base))]).filter((q) => q[1] != null);
      if (!pts.length) return;
      g.strokeStyle = col; g.lineWidth = 2; g.lineJoin = "round"; g.beginPath();      // stepped: flat across each step's band
      pts.forEach(([i, v], k) => { const xa = x0 + band * i + 3, xb = x0 + band * (i + 1) - 3, y = Y(v); if (k === 0) g.moveTo(xa, y); else g.lineTo(xa, y); g.lineTo(xb, y); }); g.stroke(); g.lineWidth = 1;
      steps.forEach((s, i) => { const rs = STR.results.filter((r) => r.arm === a.id && r.step === s && p.get(r) != null && isFinite(p.get(r)));
        rs.forEach((r, k) => { const v = p.get(r); const x = X(i) + (ai - (arms.length - 1) / 2) * 7 + (k - (rs.length - 1) / 2) * 3, y = Y(v); const expl = r.def2_status !== "confirmatory" && stBase().conf;
          g.fillStyle = "#ffffff"; g.beginPath(); g.arc(x, y, 5, 0, 7); g.fill();
          if (expl) { g.strokeStyle = col; g.lineWidth = 1.5; g.beginPath(); g.arc(x, y, 3.5, 0, 7); g.stroke(); g.lineWidth = 1; }     // the exploratory first run: hollow dot
          else { g.fillStyle = col; g.beginPath(); g.arc(x, y, 4, 0, 7); g.fill(); }
          ST_HITS[p.id].push({ x, y, tip: a.label + ", " + stepLabel(s) + ", run " + r.repeat + (r.def2_status ? " (" + r.def2_status + ")" : "") + ": " + fmtN(v, v < 10 ? 2 : 0) + " " + p.unit + (r.note ? " - " + r.note : "") }); }); });
      const last = pts[pts.length - 1]; let txt = a.label + " " + fmtN(last[1], last[1] < 10 ? 2 : 0) + " " + p.unit;
      if (p.head) { const fl = stFlags(a.id); const cw = stBase().conf ? "confirming" : "first";    // qnx2's definition 2, counted over the confirmatory runs
        if (fl.length) var txt2 = "definition 2" + (stBase().conf ? ", confirmatory" : ", first run") + ": stops working " + fl.map((f) => "at " + stepShort(f.step) + " in " + f.k + " of " + f.n + " " + cw + " run" + (f.n === 1 ? "" : "s") + (f.notes.length ? " (" + f.notes.join("; ") + ")" : "")).join(", ");
        else if (STR.results.some((r) => r.arm === a.id && typeof r.def2_stops_working === "boolean")) var txt2 = "definition 2" + (stBase().conf ? ", confirmatory" : ", first run") + ": never stops working"; }
      if (p.head && typeof txt2 === "string") d2list.push([col, a.label, txt2]);
      ends.push({ y: Y(last[1]), col, txt, txt2: null });
    });
    ends.sort((a, b) => a.y - b.y); for (let i = 1; i < ends.length; i++) { const gap = ends[i - 1].txt2 ? 28 : 14; if (ends[i].y - ends[i - 1].y < gap) ends[i].y = ends[i - 1].y + gap; }   // direct labels, never overlapping
    for (let i = ends.length - 1; i >= 0; i--) { const lim = i === ends.length - 1 ? h - (ends[i].txt2 ? 20 : 6) : ends[i + 1].y - (ends[i].txt2 ? 28 : 14); if (ends[i].y > lim) ends[i].y = lim; }   // and inside the canvas
    for (const e of ends) { g.fillStyle = e.col; g.fillRect(x1 + 6, e.y - 4, 10, 3); g.fillStyle = C.ink; g.textAlign = "left"; g.fillText(e.txt, x1 + 20, e.y + 4);
      if (e.txt2) { g.fillStyle = C.ink2; g.fillText(e.txt2, x1 + 20, e.y + 18); } }
    if (p.head) { const box = document.querySelector("#st-" + p.id + " .st-d2"); if (box) { box.textContent = "";
      for (const [col, lab, t2] of d2list) { const d = document.createElement("div"); const sw = document.createElement("i"); sw.style.background = col; const b = document.createElement("b"); b.textContent = lab + " · "; d.append(sw, b, document.createTextNode(t2)); box.append(d); } } }
  }
  function stTip(id, e) {
    const cv = document.querySelector("#st-" + id + " canvas"), r = cv.getBoundingClientRect(), x = e.clientX - r.left, y = e.clientY - r.top;
    let best = null, bd = 14; for (const hh of ST_HITS[id] || []) { const d = Math.hypot(hh.x - x, hh.y - y); if (d < bd) { bd = d; best = hh; } }
    if (!best) { tipEl.hidden = true; return; } tipEl.hidden = false; tipEl.textContent = best.tip; tipEl.style.left = (e.clientX + 12) + "px"; tipEl.style.top = (e.clientY - 28) + "px";
  }
  // one plain sentence, composed by rules from the numbers (never written by hand): per system, safety by the fixed limits, then work done
  function stSentence(arms, steps) {
    // Per system, from the confirmatory rows: every step definition 2 flagged, as "k of n"; then shipping at the heaviest
    // step (runs with lines > 0). Definition 1 stated separately. Notes only when qnx2's rows carry "note". No other words.
    const B = stBase(), heavy = steps[steps.length - 1];
    const parts = arms.filter((a) => B.rows.some((r) => r.arm === a.id)).map((a) => {
      const fl = stFlags(a.id);
      const hr = B.rows.filter((r) => r.arm === a.id && r.step === heavy);
      const shipK = hr.filter((r) => (r.lines_done || 0) > 0).length;
      const flagTxt = fl.length ? "flagged at " + fl.map((f) => stepShort(f.step) + " in " + f.k + " of " + f.n + (f.notes.length ? " (" + f.notes.join("; ") + ")" : "")).join(" and at ") : "never flagged";
      return a.label + ": " + flagTxt + (hr.length ? "; shipping at " + stepShort(heavy) + " in " + shipK + " of " + hr.length : "");
    });
    const broke = [];
    for (const a of arms) for (const st of steps) { const rs = B.rows.filter((r) => r.arm === a.id && r.step === st); const k = rs.filter((r) => r.verdict === "breaks").length; if (k) broke.push(a.label + " at " + stepShort(st) + " in " + k + " of " + rs.length); }
    const d1 = broke.length ? "Safety limits crossed: " + broke.join(", ") + "." : "No system crossed the safety limits.";
    return parts.length ? (B.conf ? "" : "First run only: ") + parts.join(". ") + ". " + d1 : "";
  }


  // ------------------------------------------------------------------ ENGINEER > Self-improvement: the engineer agent's rounds per
  // item kind, from qnx3's agent/selfimprove/curve.json (api/selfimprove). x = update round (0 = built-in picker), y = order lines
  // finished fully automated (%), 95% band, filled marker = the gate passed that round's program, hollow = failed / no update.
  let SI = null, enTab = "programs";
  function showEn(tab) {             // owner Dec 13: the self-improvement charts sit at the top of Engineer, no sub-tab to find
    enTab = tab; $("si").hidden = false; $("agent-card").hidden = false; $("cells-card").hidden = false; setTxt("en-title", "Engineer");
    if (!SI && !LRN) loadSI(); if (tab === "selfimprove") $("si").scrollIntoView({ block: "start" });
  }
  { const tabs = document.querySelector(".en-tabs"); if (tabs) tabs.hidden = true; }
  setInterval(() => { if ((S.pageMode === "engineer" || S.pageMode === "analyze") && !document.hidden) loadSI(); }, 60000);   // tables and charts follow new rounds
  for (const b of document.querySelectorAll(".en-tabs button")) b.addEventListener("click", () => showEn(b.dataset.en));
  let LRN = null;
  async function loadLearn() { try { const r = await fetch("api/learning"); LRN = r.ok ? await r.json() : null; } catch (e) { LRN = null; } renderLearn(); }
  // learning loop (Fable's learn.py): x = generation; big panel = lines to the problem shelf per 8-hour shift, small = lines finished;
  // 95% bars; what was kept written under each generation
  function renderLearn() {
    const box = $("si-learn"), G = LRN && Array.isArray(LRN.generations) ? LRN.generations.filter((g) => g.shelf && g.shelf.mean != null) : [];
    for (const g of G) for (const k of ["shelf", "lines"]) if (g[k] && typeof g[k].ci95 === "number") g[k] = Object.assign({}, g[k], { ci95: [g[k].mean - g[k].ci95, g[k].mean + g[k].ci95] });   // learn.py: ci95 = half width
    box.hidden = !G.length; if (!G.length) return; $("si-learn-fake").hidden = !LRN.fake; renderLearnList(G);
    const cv = $("si-learn-c"), w = cv.clientWidth || 1200, h = cv.clientHeight || 470, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0); g.clearRect(0, 0, w, h);
    const x0 = 70, x1 = w - 30, X = (i) => x0 + (x1 - x0) * (G.length === 1 ? 0.5 : i / (G.length - 1)) * 0.9 + (x1 - x0) * 0.05;
    const panel = (yTop, yBot, key, label, col) => {
      const vals = G.flatMap((r) => [r[key].mean, ...(r[key].ci95 || [])]).filter((v) => v != null), hi = Math.max(...vals) * 1.08, lo = key === "shelf" ? 0 : Math.min(...vals) * 0.98;
      const Y = (v) => yBot - (yBot - yTop) * (v - lo) / (hi - lo || 1);
      g.font = "13px 'IBM Plex Sans', system-ui"; g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath();
      for (let k = 0; k <= 3; k++) { const v = lo + (hi - lo) * k / 3; g.moveTo(x0, Y(v) + 0.5); g.lineTo(x1, Y(v) + 0.5); g.fillText(fmtN(v, v < 20 ? 1 : 0), x0 - 6, Y(v) + 4); } g.stroke();
      g.textAlign = "left"; g.fillText(label, x0, yTop - 8);
      g.strokeStyle = col; g.lineWidth = 2.5; g.beginPath(); G.forEach((r, i) => i ? g.lineTo(X(i), Y(r[key].mean)) : g.moveTo(X(i), Y(r[key].mean))); g.stroke();
      G.forEach((r, i) => { const c = r[key].ci95; if (c) { g.strokeStyle = C.ink3; g.lineWidth = 1.5; g.beginPath(); g.moveTo(X(i), Y(c[0])); g.lineTo(X(i), Y(c[1])); g.moveTo(X(i) - 5, Y(c[0])); g.lineTo(X(i) + 5, Y(c[0])); g.moveTo(X(i) - 5, Y(c[1])); g.lineTo(X(i) + 5, Y(c[1])); g.stroke(); }
        g.fillStyle = "#fff"; g.beginPath(); g.arc(X(i), Y(r[key].mean), 7, 0, 7); g.fill(); g.fillStyle = col; g.beginPath(); g.arc(X(i), Y(r[key].mean), 5.5, 0, 7); g.fill();
        if (key === "shelf") { g.fillStyle = C.ink; g.font = "600 13px 'IBM Plex Sans', system-ui"; g.textAlign = "left"; g.fillText(fmtN(r[key].mean, r[key].mean < 20 ? 1 : 0), X(i) + 11, Y(r[key].mean) - 8); g.font = "13px 'IBM Plex Sans', system-ui"; } });
      g.lineWidth = 1; };
    panel(28, 250, "shelf", "order lines to the problem shelf per eight-hour shift (lower is better)", C.s[1]);
    if (G.every((r) => r.lines && r.lines.mean != null)) panel(296, 370, "lines", "order lines finished per shift", C.s[0]);
    g.textAlign = "center"; g.fillStyle = C.ink; g.font = "600 13px 'IBM Plex Sans', system-ui";
    G.forEach((r, i) => { g.fillText(i === 0 && !(r.kept || []).length ? "start" : "generation " + r.gen, X(i), 396); g.font = "12px 'IBM Plex Sans', system-ui"; g.fillStyle = C.ink2;
      (r.kept || []).slice(0, 3).forEach((k, n) => g.fillText("kept: " + String(k.name || k.type).replace(/_/g, " ") + (k.kind && k.kind !== "*" ? " (" + String(k.kind).replace(/_/g, " ") + ")" : ""), X(i), 414 + n * 16));
      g.font = "600 13px 'IBM Plex Sans', system-ui"; g.fillStyle = C.ink; });
  }
  function renderLearnList(G) {               // per generation: what the agents kept and dropped, with their own "why"
    const box = $("si-learn-list"); if (!box) return; box.textContent = "";
    for (const r of G) { const kept = r.kept || [], dropped = r.dropped || []; if (!kept.length && !dropped.length && r.gen > 0) continue;
      const d = document.createElement("div"); d.className = "lg"; const h = document.createElement("h5");
      h.textContent = (r.gen === 0 ? "Start (generation 0)" : "Generation " + r.gen) + " · " + fmtN(r.shelf.mean, 0) + " lines to the problem shelf per shift" + (r.shifts ? " (" + r.shifts + " shifts)" : ""); d.append(h);
      const ul = document.createElement("ul");
      if (!kept.length && !dropped.length) { const li = document.createElement("li"); li.textContent = "the programs in use at the start"; ul.append(li); }
      for (const [arr, cls, word] of [[kept, "k", "kept"], [dropped, "d", "dropped"]]) for (const x of arr) { const li = document.createElement("li"); const b = document.createElement("span"); b.className = cls;
        b.textContent = word + ": " + String(x.name || x.type).replace(/_/g, " ") + (x.kind ? " (" + String(x.kind).replace(/_/g, " ") + ")" : ""); li.append(b, document.createTextNode(x.why ? " - " + cleanTxt(String(x.why)).replace(/agents' gate/g, "agents' test").replace(/gate/g, "test") : "")); ul.append(li); }
      d.append(ul); box.append(d); }
  }
  async function loadSI() {
    loadLearn();
    try { const r = await fetch("api/selfimprove"); SI = r.ok ? await r.json() : null; } catch (e) { SI = null; }
    if (!SI || !Array.isArray(SI.kinds) || !SI.kinds.length) { setTxt("si-foot", "No self-improvement results yet."); return; }
    renderSI();
  }
  function renderSI() {
    $("si-fake").hidden = !SI.fake;                                     // a test file says so on the picture itself
    const cv = $("si-chart"), w = cv.clientWidth || 1200, h = cv.clientHeight || 440, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0); g.clearRect(0, 0, w, h);
    const kinds = SI.kinds, maxR = Math.max(1, ...kinds.flatMap((k) => (k.rounds || []).map((r) => r.round)));
    const x0 = 70, x1 = w - 260, y0 = h - 50, y1 = 40, X = (r) => x0 + (x1 - x0) * r / maxR, Y = (v) => y0 - (y0 - y1) * v / 100;
    g.font = "16px 'IBM Plex Sans', system-ui"; g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath();
    for (let v = 0; v <= 100; v += 25) { g.moveTo(x0, Y(v) + 0.5); g.lineTo(x1, Y(v) + 0.5); g.fillText(v + "%", x0 - 8, Y(v) + 5); } g.stroke();
    g.textAlign = "center"; for (let r = 0; r <= maxR; r++) g.fillText(r === 0 ? "built-in" : "update " + r, X(r), y0 + 24);
    g.textAlign = "left"; g.fillText("% of lines", x0, 16);
    const ends = [];
    kinds.forEach((k, ki) => {
      const col = C.s[ki] || C.s[ki % 8]; const R = (k.rounds || []).filter((r) => r.done != null).sort((a, b) => a.round - b.round); if (!R.length) return;
      // 95% interval band
      if (R.every((r) => r.done_lo != null && r.done_hi != null)) { g.fillStyle = col; g.globalAlpha = 0.14; g.beginPath();
        R.forEach((r, i) => i ? g.lineTo(X(r.round), Y(100 * r.done_hi)) : g.moveTo(X(r.round), Y(100 * r.done_hi)));
        for (let i = R.length - 1; i >= 0; i--) g.lineTo(X(R[i].round), Y(100 * R[i].done_lo)); g.closePath(); g.fill(); g.globalAlpha = 1; }
      g.strokeStyle = col; g.lineWidth = 3; g.lineJoin = "round"; g.beginPath(); R.forEach((r, i) => i ? g.lineTo(X(r.round), Y(100 * r.done)) : g.moveTo(X(r.round), Y(100 * r.done))); g.stroke(); g.lineWidth = 1;
      for (const r of R) { const x = X(r.round), y = Y(100 * r.done); g.fillStyle = "#fff"; g.beginPath(); g.arc(x, y, 8, 0, 7); g.fill();
        if (r.gate === "pass" || r.round === 0) { g.fillStyle = col; g.beginPath(); g.arc(x, y, 6.5, 0, 7); g.fill(); }
        else { g.strokeStyle = col; g.lineWidth = 2.5; g.beginPath(); g.arc(x, y, 5.5, 0, 7); g.stroke(); g.lineWidth = 1; } }
      const last = R[R.length - 1]; ends.push({ y: Y(100 * last.done), col, txt: String(k.kind).replace(/_/g, " ") + "  " + Math.round(100 * last.done) + "%" });
    });
    ends.sort((a, b) => a.y - b.y); for (let i = 1; i < ends.length; i++) if (ends[i].y - ends[i - 1].y < 22) ends[i].y = ends[i - 1].y + 22;
    g.font = "600 18px 'IBM Plex Sans', system-ui"; for (const e of ends) { g.fillStyle = e.col; g.fillRect(x1 + 10, e.y - 5, 14, 4); g.fillStyle = C.ink; g.fillText(e.txt, x1 + 30, e.y + 6); }
    const L = $("si-legend"); L.textContent = "";
    for (const [cls, t] of [["f", "used"], ["h", "not used"]]) { const sp = document.createElement("span"); const i = document.createElement("i"); i.className = cls; sp.append(i, document.createTextNode(t)); L.append(sp); }
    const box = $("si-tables"); box.textContent = "";          // one compact card per item kind; the row on the floor now is marked
    for (const k of kinds) { const R = (k.rounds || []).slice().sort((a, b) => a.round - b.round); if (!R.length) continue;
      let cur = R[0]; for (const r of R) if (r.round && r.gate === "pass") cur = r;
      const card = document.createElement("div"); card.className = "sit";
      const hd = document.createElement("div"); hd.className = "sit-h"; const b = document.createElement("b"); b.textContent = String(k.kind).replace(/_/g, " ");
      const nt = document.createElement("span"); nt.textContent = (cur.first_try != null ? Math.round(100 * cur.first_try) + "% first try now" : "") + (k.ceiling && k.ceiling.best != null ? " · best possible about " + Math.round(100 * k.ceiling.best) + "% (" + (k.ceiling.tool || "") + ")" : "");
      hd.append(b, nt); card.append(hd);
      const t = document.createElement("table"); const hr = document.createElement("tr");
      for (const [c, n] of [["", 0], ["program", 0], ["first try", 0], ["tries / line", 1], ["lines of C", 1], ["agent time", 1]]) hr.append(Object.assign(document.createElement("th"), { textContent: c, className: n ? "n" : "" }));
      t.append(hr);
      for (const r of R) { const tr = document.createElement("tr"); if (r === cur) tr.className = "cur";
        const td0 = document.createElement("td"); td0.className = "rd"; td0.textContent = r.round === 0 ? "start" : "#" + r.round; tr.append(td0);
        const td1 = document.createElement("td"); td1.textContent = r.round === 0 ? "built-in" : (r.program || "-").replace(/_/g, " ");
        if (r.round) { const ch = document.createElement("span"); const ok = r.gate === "pass"; ch.className = "sit-c " + (ok ? "on" : "off"); ch.textContent = ok ? "on floor" : r.gate === "none" ? "no program" : "kept old"; td1.append(" ", ch); }
        if (r === cur) { const ch = document.createElement("span"); ch.className = "sit-c now"; ch.textContent = "in use"; td1.append(" ", ch); }
        tr.append(td1);
        const td2 = document.createElement("td"); td2.className = "ft2"; const pct = r.first_try != null ? Math.round(100 * r.first_try) : null;
        const bar = document.createElement("i"); bar.style.width = (pct || 0) + "%"; const bw = document.createElement("span"); bw.className = "sit-bar"; bw.append(bar);
        td2.append(bw, document.createTextNode(pct != null ? pct + "%" : "-")); tr.append(td2);
        for (const v of [r.tries_per_line != null ? fmtN(r.tries_per_line, 2) : "-", r.loc ? fmtN(r.loc) : "-", r.agent_s ? fmtN(r.agent_s / 60, 1) + " min" : "-"]) tr.append(Object.assign(document.createElement("td"), { textContent: v, className: "n" }));
        t.append(tr); }
      card.append(t); box.append(card); }
    renderSITimeline();
    setTxt("si-foot", [SI.seeds != null ? "Seeds: " + (Array.isArray(SI.seeds) ? SI.seeds.join(", ") : SI.seeds) : "", SI.lines_per_arm != null ? "order lines per arm: " + SI.lines_per_arm : "",
      SI.platform ? "platform: " + cleanTxt(SI.platform) : "", "simulated world (physics, items and robots are simulated; the control software is real)", SI.started ? "run " + SI.started + (SI.finished ? " - " + SI.finished : " (running)") : ""].filter(Boolean).join(" · "));
  }
  function renderSITimeline() {      // paired dots per new kind: whole-floor done before (built-in) and after (the agent's program), 95% bars
    const T = (SI.timeline || []).filter((t) => t.new_kind && t.done_before != null && t.done_after != null); $("si-timeline").hidden = !T.length; if (!T.length) return;
    const cv = $("si-tl"), w = cv.clientWidth || 1200, h = cv.clientHeight || 380, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0); g.clearRect(0, 0, w, h);
    const lo = Math.max(0, Math.floor(20 * Math.min(...T.map((t) => t.done_before_lo != null ? t.done_before_lo : t.done_before))) / 20), hi = 1;
    const x0 = 70, x1 = w - 20, y0 = h - 70, y1 = 60, X = (i) => x0 + (x1 - x0) * (i + 0.5) / T.length, Y = (v) => y0 - (y0 - y1) * (v - lo) / (hi - lo);
    g.font = "16px 'IBM Plex Sans', system-ui"; g.strokeStyle = C.line; g.fillStyle = C.ink2; g.textAlign = "right"; g.beginPath();
    for (let v = lo; v <= hi + 1e-9; v += 0.05) { g.moveTo(x0, Y(v) + 0.5); g.lineTo(x1, Y(v) + 0.5); g.fillText(Math.round(v * 100) + "%", x0 - 8, Y(v) + 5); } g.stroke();
    g.textAlign = "left"; g.fillText("% of lines (axis from " + Math.round(lo * 100) + "%)", x0, 16);
    T.forEach((t, i) => { const x = X(i), col = C.s[i % 8] || C.acc;
      const bar = (xx, a, b) => { if (a == null || b == null) return; g.strokeStyle = C.ink3; g.lineWidth = 2; g.beginPath(); g.moveTo(xx, Y(a)); g.lineTo(xx, Y(b)); g.moveTo(xx - 5, Y(a)); g.lineTo(xx + 5, Y(a)); g.moveTo(xx - 5, Y(b)); g.lineTo(xx + 5, Y(b)); g.stroke(); g.lineWidth = 1; };
      const xb = x - 22, xa = x + 22; bar(xb, t.done_before_lo, t.done_before_hi); bar(xa, t.done_after_lo, t.done_after_hi);
      g.strokeStyle = col; g.lineWidth = 3; g.beginPath(); g.moveTo(xb, Y(t.done_before)); g.lineTo(xa, Y(t.done_after)); g.stroke(); g.lineWidth = 1;
      g.fillStyle = "#fff"; g.beginPath(); g.arc(xb, Y(t.done_before), 8, 0, 7); g.fill(); g.strokeStyle = col; g.lineWidth = 2.5; g.beginPath(); g.arc(xb, Y(t.done_before), 6, 0, 7); g.stroke(); g.lineWidth = 1;
      g.fillStyle = "#fff"; g.beginPath(); g.arc(xa, Y(t.done_after), 8.5, 0, 7); g.fill(); g.fillStyle = col; g.beginPath(); g.arc(xa, Y(t.done_after), 7, 0, 7); g.fill();
      g.fillStyle = C.ink; g.font = "600 15px 'IBM Plex Sans', system-ui"; g.textAlign = "center";
      g.fillText(fmtN(100 * t.done_before, 1) + "% → " + fmtN(100 * t.done_after, 1) + "%", x, Math.min(Y(t.done_before_hi != null ? t.done_before_hi : t.done_before), Y(t.done_after_hi != null ? t.done_after_hi : t.done_after)) - 12);
      g.fillText("+ " + String(t.new_kind).replace(/_/g, " "), x, y0 + 24); g.font = "14px 'IBM Plex Mono', monospace"; g.fillStyle = C.ink2; g.fillText(t.program || "", x, y0 + 44); g.font = "16px 'IBM Plex Sans', system-ui"; });
  }
  // ------------------------------------------------------------------ AGENTS: the ops agents working live-floor cases (src "agent",
  // k "case" stages and k "say" lines from Fable's ops watcher). Background training loops (k start/gate/deploy with "job") are
  // listed apart, collapsed. Everything shown is the agents' own events; nothing here is written by the page.
  const AG = { sel: null, who: null, sig: "", view: null, line: null, src: new Map() };
  const progOf = (c) => { const r = c.events.filter((e) => e.stage === "retry" && e.program).pop(), d = c.events.filter((e) => e.stage === "deploy").pop(); return (r && r.program) || (d && d.name) || null; };
  function loadSrc(name) {                             // a deployed program's C source (api/skill), cached; re-renders when it lands
    const f = /\.c$/.test(name) ? name : name + ".c"; if (AG.src.has(f)) return AG.src.get(f); AG.src.set(f, null);
    fetch("api/skill?name=" + encodeURIComponent(f)).then((r) => r.ok ? r.text() : "").then((t) => { AG.src.set(f, t || ""); if (S.pageMode === "agents") renderAgents(); }).catch(() => AG.src.set(f, ""));
    return null; }
  const AG_STEPS = [["opened", "Opened"], ["writing", "Engineer agent"], ["gate", "Tested"], ["review", "Reviewer agent"], ["deploy", "Deployed on QNX"], ["verify", "Verified on the floor"], ["retry", "Back at the same arm"]];
  function caseAdd(m) {
    if (m.src !== "agent" || m.case == null) return; if (!S.cases) S.cases = {}; if (m.orig_rx) m = Object.assign({}, m, { rx: m.orig_rx });   // a slice keeps the real times
    const c = S.cases[m.case] || (S.cases[m.case] = { events: [], say: [] });
    if (m.k === "case") { if (!c.events.some((x) => x.rx === m.rx && x.stage === m.stage)) c.events.push(m); }
    else if (m.k === "say") { if (!c.say.some((x) => x.rx === m.rx && x.text === m.text)) c.say.push(m); if (c.say.length > 300) c.say.shift(); }
    if (S.pageMode === "agents") renderAgents();
  }
  function caseState(c) {              // -> {stage, open, outcome, t0, t1, opened}
    const ev = c.events; const by = (st) => ev.filter((e) => e.stage === st); const last = ev[ev.length - 1] || {};
    const opened = by("opened")[0], end = ev.find((e) => e.stage === "closed" || e.stage === "failed");
    return { opened, end, last, open: !end, t0: opened ? opened.rx : (ev[0] || {}).rx, t1: end ? end.rx : null };
  }
  function fmtAgo(rx) { return S.t0rx && rx ? fmtT((rx - S.t0rx) / 1e9) : ""; }
  function renderAgents() {
    const cases = S.cases || {}; const ids = Object.keys(cases).filter((k) => k !== "watch" && k !== "analyst" && k !== "tools");
    const live = ids.filter((k) => caseState(cases[k]).open), done = ids.filter((k) => !caseState(cases[k]).open);
    const closedOk = done.filter((k) => { const e = caseState(cases[k]).end; return e && e.stage === "closed"; });   // finished and fixed
    if (!AG.sel || !cases[AG.sel]) AG.sel = live[live.length - 1] || closedOk[closedOk.length - 1] || done[done.length - 1] || null;
    // agents on duty
    const watch = cases.watch; const wOn = watch && watch.events.some((e) => e.stage === "on_duty");
    const cur = AG.sel && cases[AG.sel] ? caseState(cases[AG.sel]) : null;
    const working = (role) => live.find((k) => { const st = caseState(cases[k]).last.stage; return role === "engineer" ? ["opened", "writing", "gate", "analysis"].includes(st) : st === "review"; });
    const anC = cases.analyst; const rep2 = anC && anC.events.filter((e) => e.stage === "report").pop();
    const who = [["watcher", "Watcher", wOn ? "on duty: watching every arm" : "standing by"], ["analyst", "AI analyst agent", rep2 ? "on duty" : "standing by"], ["engineer", "AI engineer agent", working("engineer") ? "working on " + caseName(working("engineer")) : "idle"], ["reviewer", "AI reviewer agent", working("reviewer") ? "reviewing " + caseName(working("reviewer")) : "idle"]];
    const ul = $("ag-who"); ul.textContent = "";
    for (const [id, name, st] of who) { const li = document.createElement("li"); li.className = AG.who === id ? "sel" : ""; const d = document.createElement("span"); d.className = "dot" + (/idle|standing by/.test(st) ? "" : " on");
      const sm = document.createElement("small"); sm.textContent = st; li.append(d, document.createTextNode(name), sm);
      { const act = Object.values(cases).flatMap((x) => x.say).filter((x) => x.role === id && /^\s*\[/.test(x.text || "")).sort((a, b) => (a.rx || 0) - (b.rx || 0)).pop();   // what it is doing this second
        if (act && S.rx && S.rx - act.rx < 300e9 && !/idle|standing by/.test(st)) { const nw = document.createElement("small"); nw.className = "now"; nw.textContent = "now: " + String(act.text).replace(/^\s*\[|\]\s*$/g, "").replace(/^reads /, "reading ").replace(/^runs \.\/gate/, "running the test").replace(/^runs /, "running ").replace(/^writes /, "writing ").replace(/^edits /, "editing ") + " · " + fmtAgo(act.rx); li.append(nw); } }
      li.addEventListener("click", () => { AG.who = AG.who === id ? null : id; renderAgents(); }); ul.append(li); }
    const cl = $("ag-cases"); cl.textContent = "";
    const failedIds = done.filter((k) => !closedOk.includes(k));
    const stageWord = { opened: "case opened", writing: "engineer writing a fix", gate: "testing the fix", analysis: "engineer explaining", review: "reviewer checking", deploy: "going live on QNX", verify: "tote back at the arm", retry: "tote back at the arm", evidence: "case opened", facts: "engineer explaining", draft: "engineer writing a fix", tool: "engineer designing a tool" };
    let failBox = null, fSum = null, nFail = 0;
    for (const k of [...live].reverse().concat([...closedOk].reverse(), [...failedIds].reverse())) { const c = cases[k], cs = caseState(c); const li = document.createElement("li");
      const ok = cs.end && cs.end.stage === "closed"; li.className = (AG.sel === k ? "sel" : "") + (!cs.open && !ok ? " dim" : "");
      const o = cs.opened || {}; const nm = o.kind ? String(o.kind).replace(/_/g, " ") : caseName(k);
      li.append(document.createTextNode((cs.open ? "● " : ok ? "✓ " : "") + nm.charAt(0).toUpperCase() + nm.slice(1) + (o.cell != null ? " · arm " + (o.cell + 1) : "")));
      const mins = (sec) => sec >= 90 ? Math.round(sec / 60) + " min" : fmtN(sec) + " s";
      const sm = document.createElement("small"); sm.textContent = cs.open ? "now: " + (stageWord[cs.last.stage] || cs.last.stage || "")
        : ok ? "fixed in " + mins(cs.end.seconds || 0) + (cs.end.picked != null ? " · " + cs.end.picked + " of " + (Array.isArray(cs.end.totes) ? cs.end.totes.length : cs.end.totes) + " totes picked" : "")
        : whyShort(cs.end && cs.end.why || ""); li.append(sm);
      li.addEventListener("click", () => { AG.sel = k; renderAgents(); });
      if (!cs.open && !ok && AG.sel !== k) { if (!failBox) { failBox = document.createElement("details"); failBox.className = "ag-fold"; failBox.open = AG.foldOpen; failBox.addEventListener("toggle", () => { AG.foldOpen = failBox.open; }); fSum = document.createElement("summary"); failBox.append(fSum, Object.assign(document.createElement("ul"), { className: "ag-cases" })); } failBox.lastChild.append(li); nFail++; }
      else cl.append(li); }
    if (failBox) { fSum.textContent = nFail + " not fixed"; const w = document.createElement("li"); w.className = "fold"; w.append(failBox); cl.append(w); }
    if (!closedOk.length && !/[?&]replay=/.test(location.search)) { const li = document.createElement("li"); li.className = "ex"; const a2 = document.createElement("a");
      a2.href = "?replay=20261213-173702-int1_s7300_7460&t=158#agents"; a2.textContent = "See a finished case: leaning panel, fixed by the agents and picked first try on its return (recorded shift)"; li.append(a2); cl.append(li); }
    if (!ids.length) { const li = document.createElement("li"); li.textContent = "No case yet in this run: the agents open one when an arm keeps failing an item."; cl.append(li); }
    // background training runs (not live-floor cases)
    const bg = $("ag-bg"); bg.textContent = ""; for (const j of Object.values((S.agent && S.agent.jobs) || {})) { const li = document.createElement("li"); const g = j.gates[j.gates.length - 1];
      li.textContent = (j.start && j.start.kind || j.job) + ": " + j.gates.length + " gate runs" + (g ? ", last " + (g.pass ? "pass" : "fail") : "") + (j.deploy ? ", deployed " + j.deploy.skill : ""); bg.append(li); }
    // the selected case, under the analyst agent's latest findings report
    const box = $("ag-case"); box.textContent = "";
    { const tc = cases.tools, tr = tc && tc.events.filter((e) => e.stage === "report").pop();   // the analyst's proposed tools: their own card
      if (tr) { const d = document.createElement("div"); d.className = "blk tools-card"; const h4 = document.createElement("h4"); h4.textContent = "New tools proposed by the analyst (" + fmtAgo(tr.rx) + ")"; const p = document.createElement("div"); p.className = "analysis"; p.textContent = plainMd(tr.text || ""); d.append(h4, p); box.append(d); } }
    if (rep2) { const d = document.createElement("div"); d.className = "blk"; const h4 = document.createElement("h4"); h4.textContent = "Analyst agent's latest findings (" + fmtAgo(rep2.rx) + ")"; const p = document.createElement("div"); p.className = "analysis"; p.textContent = rep2.text || ""; d.append(h4, p); box.append(d); }
    if (!AG.sel) { const p = document.createElement("p"); p.className = "fault"; p.textContent = "Agents on duty. No open case."; box.append(p); renderSay(null); return; }
    const c = cases[AG.sel], cs = caseState(c), o = cs.opened || {};
    const h = document.createElement("h2"); h.textContent = (o.kind ? String(o.kind).replace(/_/g, " ") : AG.sel) + (o.cell != null ? " · picking arm " + (o.cell + 1) : ""); box.append(h);
    // the fault in plain words, from the event that opened the case (a brain adapt line may arrive cut off: read its fields one by one)
    const fault = document.createElement("p"); fault.className = "fault"; const wo = typeof o.why === "object" && o.why ? o.why : null;
    let why = wo && typeof wo.why === "string" ? wo.why.charAt(0).toUpperCase() + wo.why.slice(1) + "."
      : wo && wo.k === "pick" ? "The arm could not pick it" + (wo.tries ? " after " + wo.tries + (wo.tries === 1 ? " try" : " tries") : "") + (wo.tool ? " (" + wo.tool + ")" : "") + "."
      : wo ? JSON.stringify(wo) : String(o.why || "");
    if (o.shelved) why += " " + o.shelved + " tote" + (o.shelved === 1 ? "" : "s") + " taken to the problem shelf.";
    const fld = (k) => { const m2 = new RegExp('"' + k + '":\\s*"?([^",}]+)').exec(why); return m2 ? m2[1] : null; };
    if (/"k":\s*"adapt"/.test(why)) { const rs = fld("reason"), ex = fld("exceptions"), pk = fld("picks"), sp = fld("s_per_line"), spa = fld("s_per_line_all");
      why = "The brain flagged " + String(o.kind || "").replace(/_/g, " ") + " as " + (rs || "a problem") + (pk ? " over its last " + pk + " picks" : "") + (ex != null ? ", " + ex + " sent to the problem shelf" : "") + (sp ? ", " + sp + " s per line" + (spa ? " against " + spa + " s for all items" : "") : "") + "."; }
    fault.textContent = cleanTxt((o.mode === "repair" ? "A pick program needs repair. " : "") + why); box.append(fault);
    const steps = document.createElement("div"); steps.className = "ag-steps2"; const stagesSeen = new Set(c.events.map((e) => e.stage)); const curStage = cs.last.stage;
    for (const [st, name] of AG_STEPS) { const d = document.createElement("div"); const seen = stagesSeen.has(st) || (st === "writing" && stagesSeen.has("analysis"));
      const e = c.events.filter((x) => x.stage === st).pop(); d.className = seen ? (cs.open && (curStage === st || (st === "writing" && curStage === "analysis")) ? "now" : "done") : "";
      if (st === "gate" && e && e.pass === false && !c.events.some((x) => x.stage === "gate" && x.pass)) d.className = cs.open ? "now" : "bad";
      let sub = e ? fmtAgo(e.rx) : "", label = name;
      const vetoes = c.events.filter((x) => x.stage === "review" && x.state === "veto"), attempts = c.events.filter((x) => x.stage === "writing").length;
      if (st === "writing" && attempts > 1) label = name + " · attempt " + attempts;
      if (st === "review" && e && e.state === "veto") { d.className = "veto"; sub = "sent back: " + shortWhy(e.why); }    // the reviewer's veto is its own moment
      else if (st === "review" && e && e.state === "approve" && vetoes.length) sub = fmtAgo(e.rx) + " · approved after " + vetoes.length + " sent back";
      const b = document.createElement("b"); b.textContent = label; const sm = document.createElement("span"); sm.textContent = sub; d.append(b, sm); steps.append(d); }
    steps.dataset.v = "steps"; box.append(steps);
    const blk = (title, text, cls) => { if (!text) return; const d = document.createElement("div"); d.className = "blk"; const h4 = document.createElement("h4"); h4.textContent = title; const p = document.createElement("div"); if (cls) p.className = cls; p.textContent = plainMd(text); d.append(h4, p); if (cls === "analysis" && /analysis/.test(title)) d.dataset.v = "analysis"; box.append(d); };
    let att = 0; const gl = []; for (const e of c.events) { if (e.stage === "writing") att = e.attempt || att + 1; if (e.stage === "gate") gl.push((att > 1 ? "attempt " + att + ", " : "") + "try " + e.try + ": " + (e.pass ? "PASS" : "fail") + " - " + (e.why || "")); }
    blk("Tested against the program in use, on the same items", gl.join("\n"), "analysis");
    blk("The engineer agent's analysis, in its own words", joinStage(c, "analysis"), "analysis");
    for (const v of c.events.filter((e) => e.stage === "review" && e.state === "veto")) blk("Reviewer agent sent it back" + (v.attempt ? " (attempt " + v.attempt + ")" : ""), v.why || "", "veto");
    const rv = c.events.filter((e) => e.stage === "review").pop(); if (rv && rv.state !== "veto") blk("Reviewer agent", (rv.state === "approve" ? "Approved: " : "Reading" + (rv.attempt > 1 ? " attempt " + rv.attempt : "") + (rv.why ? ": " : "")) + (rv.why || ""));
    blk("The reviewer agent's review, in its own words", joinStage(c, "review_text"), "analysis");
    const dp = c.events.filter((e) => e.stage === "deploy").pop();
    if (dp) { const d = document.createElement("div"); d.className = "blk"; const h4 = document.createElement("h4"); h4.textContent = "Deployed on QNX"; const p = document.createElement("div");
      p.textContent = dp.name + " (" + (dp.lines || "?") + " lines" + (dp.built_qnx ? ", built for QNX" : "") + (dp.replaces ? ", replaces " + dp.replaces : "") + ") ";
      const a = document.createElement("a"); a.href = "api/skill?name=" + encodeURIComponent(dp.name + ".c"); a.textContent = "source"; a.target = "_blank"; a.rel = "noopener"; p.append(a); d.append(h4, p); box.append(d); }
    const vf = c.events.filter((e) => e.stage === "verify").pop(); blk("Verified on the floor", vf && ((vf.state || "") + (vf.need ? " (needs " + vf.need + ")" : "")));
    // back at the same arm: each shelved tote returned to the arm that could not pick it, now with the new program
    const rts = c.events.filter((e) => e.stage === "retry");
    if (rts.length) { const d = document.createElement("div"); d.className = "blk"; d.dataset.v = "retry"; const h4 = document.createElement("h4"); h4.textContent = "Back at the same arm"; const ul = document.createElement("ul"); ul.className = "ag-retry";
      const last = new Map(); for (const r of rts) last.set(r.tote, r);
      for (const r of last.values()) { const li = document.createElement("li");
        li.textContent = "Tote " + r.tote + (r.arm != null ? " at arm " + r.arm : "") + ": " + (r.ok === true ? "picked" + (r.program ? " by " + r.program : "") + (r.tries != null ? " (" + r.tries + (r.tries === 1 ? " try" : " tries") + (r.tool ? ", " + r.tool : "") + ")" : "") : r.ok === false ? "the arm could not pick it" : "the tote went back to the same arm" + (r.program ? ", retry with " + r.program : ""));
        ul.append(li); } d.append(h4, ul); box.append(d); }
    // the program the engineer agent wrote, its C source as deployed
    const prog = progOf(c);
    if (prog) { const d = document.createElement("div"); d.className = "blk"; d.dataset.v = "program"; const h4 = document.createElement("h4"); h4.textContent = "Program: " + prog + ".c (written by the engineer agent)"; d.append(h4);
      const src = loadSrc(prog); const pre = document.createElement("pre"); pre.className = "ag-code";
      if (src) src.replace(/\n$/, "").split("\n").forEach((ln, i) => { const sp = document.createElement("span"); sp.textContent = ln || " "; if (AG.line === i + 1) sp.className = "hl"; pre.append(sp); });
      else { const sp = document.createElement("span"); sp.textContent = src === "" ? "source not found" : "loading"; pre.append(sp); }
      d.append(pre); box.append(d); }
    if (cs.end) { const p = document.createElement("p"); p.className = "outcome"; const e = cs.end;
      const mins = (sec) => sec >= 60 ? Math.floor(sec / 60) + " min " + Math.round(sec % 60) + " s" : fmtN(sec) + " s";
      const last = new Map(); for (const r of rts) last.set(r.tote, r); const rv2 = [...last.values()];
      const nOk = e.picked != null ? e.picked : rv2.filter((r) => r.ok === true).length, nOf = e.totes != null ? (Array.isArray(e.totes) ? e.totes.length : e.totes) : rv2.length;
      const pg = e.program || prog;
      p.textContent = e.stage === "closed" ? (nOf ? nOk + " of " + nOf + " shelved tote" + (nOf === 1 ? "" : "s") + " picked" + (pg ? " by " + pg : "") + " at the arm" + (nOf === 1 ? " that" : "s that") + " could not pick " + (nOf === 1 ? "it" : "them") + ". " : "")
        + "Closed in " + mins(e.seconds || 0) + ", no human." + (!nOf && e.solved != null ? " " + e.solved + " of " + e.of + " solved." : "") : "Failed: " + (e.why || ""); box.append(p); }
    caseFacts(box, c, cs, o);
    if (AG.view) { const el = box.querySelector('[data-v="' + AG.view + '"]'); if (el) { el.classList.add("focus"); if (!AG.viewDone) { el.scrollIntoView({ block: "start" }); AG.viewDone = true; } } }
    if (AG.line) { const hl = box.querySelector(".ag-code span.hl"); if (hl && !AG.lineDone) { const pre = hl.parentNode; pre.scrollTop = Math.max(0, hl.offsetTop - pre.offsetTop - pre.clientHeight / 3); AG.lineDone = true; } }
    renderSay(c);
  }
  // film zoom (caseView(id, panel, {zoom})): the chosen panel alone, scaled to fill the frame (text >= 22 px at 1080p)
  function zoomBox() {
    let ov = $("ag-zoom"); if (!AG.zoom || !AG.view) { if (ov) ov.hidden = true; return; }
    if (!ov) { ov = document.createElement("div"); ov.id = "ag-zoom"; ov.className = "ag-zoom"; document.body.append(ov); }
    const src = $("ag-case").querySelector('[data-v="' + AG.view + '"]'); ov.textContent = ""; ov.hidden = !src; if (!src) return;
    const cs = (S.cases || {})[AG.sel], o2 = cs && caseState(cs).opened || {};
    const h = document.createElement("div"); h.className = "agz-h"; h.textContent = (o2.kind ? String(o2.kind).replace(/_/g, " ") : AG.sel) + (o2.cell != null ? " · picking arm " + (o2.cell + 1) : ""); ov.append(h);
    const cl = src.cloneNode(true); cl.classList.remove("focus"); cl.style.zoom = String(AG.zoom); ov.append(cl);
    const pre = cl.querySelector(".ag-code"); if (pre) { pre.style.maxHeight = "none"; const hl = cl.querySelector(".ag-code span.hl"); const spans = [...pre.children];
      if (hl) { const k = spans.indexOf(hl); spans.forEach((sp, i) => { if (i < k - 8 || i > k + 22) sp.style.display = "none"; }); } else spans.forEach((sp, i) => { if (i > 30) sp.style.display = "none"; }); }
  }
  // long agent texts come in parts ({part, parts}): join the latest complete-or-partial set per case and stage, in order
  function joinStage(c, stage) {
    const ev = c.events.filter((e) => e.stage === stage); if (!ev.length) return null; const last = ev[ev.length - 1];
    if (!(last.parts > 1)) return last.text || null;
    const key = (e) => (e.attempt != null ? e.attempt : "") + "|" + (e.role || "") + "|" + e.parts, k0 = key(last), by = new Map();
    for (const e of ev) if (key(e) === k0 && e.part != null) by.set(+e.part, e.text || "");
    return [...by.keys()].sort((a, b) => a - b).map((k) => by.get(k)).join("");
  }
  function caseName(k) { return String(k || "").replace(/^\d+-/, "").replace(/_/g, " "); }
  function whyShort(t) {                 // owner: failures in 6 words or fewer, no gate talk
    const x = String(t || "").toLowerCase();
    if (/veto/.test(x)) return "reviewer said no"; if (/shelved|not retried|totes? picked/.test(x)) return "totes still not picked";
    if (/gate|no pass|not better/.test(x)) return "no better program found"; if (/time|budget|limit/.test(x)) return "ran out of time"; return "not fixed"; }
  function shortWhy(t) { t = plainMd(t || ""); return t.length > 90 ? t.slice(0, 88).replace(/\s+\S*$/, "") + "…" : t; }
  function plainMd(t) { return String(cleanTxt(t)).replace(/\*\*([^*]+)\*\*/g, "$1").replace(/`([^`]+)`/g, "$1").replace(/^#{1,4} /gm, "").replace(/ ## /g, " "); }   // the agents write markdown; the page shows words
  // the case as facts (owner Dec 13: "too much text, not enough facts"): one row of large cards, a timeline with clock times; the
  // agents' full analysis, review and code stay behind "show full text", closed unless the film asks for a panel
  function firstSentence(t) { t = plainMd(t || "").replace(/\s+/g, " ").trim(); const m = /^(.{12,220}?[.!?])(\s|$)/.exec(t); return m ? m[1] : t.slice(0, 200); }
  function sectionSentence(t, re) { const txt = String(t || ""); const m = re.exec(txt); return m ? firstSentence(txt.slice(m.index + m[0].length)) : null; }
  function clockOf(rx) { if (!rx || !S.t0rx) return ""; const wall = (S.runStartMs || 0) ? new Date(S.runStartMs + (rx - S.t0rx) / 1e6) : null; return wall ? wall.toTimeString().slice(0, 8) : fmtT((rx - S.t0rx) / 1e9); }
  function caseFacts(box, c, cs, o) {
    const ev = c.events, last = (st) => ev.filter((e) => e.stage === st).pop(), first = (st) => ev.find((e) => e.stage === st);
    const an = joinStage(c, "analysis") || "", dep = last("deploy"), rv = last("review"), vetoes = ev.filter((e) => e.stage === "review" && e.state === "veto");
    const gates = ev.filter((e) => e.stage === "gate"), gOK = [...gates].reverse().find((g) => g.pass) || gates[gates.length - 1];
    const nums = (w, key) => { const m = new RegExp(key + "\\s+([\\d.]+)%?\\s+vs\\s+([\\d.]+)%?").exec(w || ""); return m ? [m[1], m[2]] : null; };
    const done = gOK && nums(gOK.why, "done"), tries = gOK && nums(gOK.why, "tries per line"), exc = gOK && nums(gOK.why, "exceptions");
    const rts = ev.filter((e) => e.stage === "retry"), wo = typeof o.why === "object" && o.why ? o.why : {};
    const facts = last("facts") || {};
    const cause = facts.cause ? plainMd(facts.cause) : sectionSentence(an, /why (the items|it|they) failed\W*:?\**/i) || firstSentence(an);
    const fix = facts.fix ? plainMd(facts.fix) : sectionSentence(an, /what the (new )?program does\W*:?\**/i) || (dep ? dep.name + ", " + (dep.lines || "?") + " lines of C" : null);
    const clip = (t, n) => { t = String(t || "").replace(/\s+/g, " ").trim(); return t.length > n ? t.slice(0, n - 2).replace(/\s+\S*$/, "") + "…" : t; };
    const cards = document.createElement("div"); cards.className = "fact-row";
    // the picture the engineer looks at: the failed tries' camera frames (case stage "evidence", else that arm's tries just before "opened")
    const evd = last("evidence"); let evTries = [];
    if (evd && Array.isArray(evd.frames)) evTries = evd.frames.map((f) => VIS_BY_FRAME.get(f) || { frame: f, cell: evd.cell != null ? evd.cell : o.cell, w: 200, h: 134, x0: -0.675, y0: -0.901, res: 0.003, zfloor: 0.32, run: evd.run });
    else if (o.cell != null && cs.opened) evTries = (VIS_HIST.get(o.cell) || []).filter((v) => v.rx <= cs.opened.rx && v.rx > cs.opened.rx - 600e9).slice(-6);
    if (!evTries.length && o.cell != null && cs.opened) {        // older cases: the arm's saved frames before the case opened (hub api/frames)
      const key = AG.sel, run = S.mode === "replay" && S.replay ? S.replay.run : CAPTURE ? (new URLSearchParams(location.search).get("replay") || "current").replace(/_s\d+_\d+$/, "") : "current";
      const got = EVF.get(key);
      if (got) evTries = got.map((f) => VIS_BY_FRAME.get(f) || { frame: f, cell: o.cell, w: 200, h: 134, x0: -0.675, y0: -0.901, res: 0.003, zfloor: 0.32, run, rx: +(/_(\d+)\.f32$/.exec(f) || [0, 0])[1] * 1e6 });
      else if (got === undefined) { EVF.set(key, null); fetch("api/frames?run=" + encodeURIComponent(run) + "&cell=" + o.cell + "&before_ms=" + Math.round(cs.opened.rx / 1e6)).then((r) => r.ok ? r.json() : null).then((j) => { EVF.set(key, j && j.frames && j.frames.length ? j.frames.slice(-6) : []); if (S.pageMode === "agents") renderAgents(); }).catch(() => EVF.set(key, [])); } }
    const evBox = document.createElement("div"); evBox.className = "evidence";
    if (evTries.length) { const h3 = document.createElement("h4"); h3.textContent = "Arm camera, failed tries"; evBox.append(h3);
      const row = document.createElement("div"); row.className = "ev-row"; evBox.append(row);
      for (const v of evTries.slice().reverse()) { const fig = document.createElement("figure"); const cv = document.createElement("canvas"); cv.width = 360; cv.height = 250; cv._vis = v; fig.append(cv);
        const fc = document.createElement("figcaption"); fc.textContent = clockOf(v.rx) + (v.tool ? " · " + v.tool : "") + (v.method ? " · " + visLabel(v).replace(/^\S+ ?·? ?/, "") : ""); fig.append(fc); row.append(fig); }
      if (false && evd && Array.isArray(evd.causes) && evd.causes.length) { const p2 = document.createElement("p"); p2.className = "ev-why"; p2.textContent = "What the arm said: " + evd.causes.slice(0, 3).map((x) => cleanTxt(String(x))).join(" · "); evBox.append(p2); }
      drawEvidence(evBox); }
    const card = (label, big, small, cls) => { if (big == null || big === "") return; const d = document.createElement("div"); d.className = "fact " + (cls || ""); const l = document.createElement("span"); l.textContent = label; const b = document.createElement("b"); b.textContent = big; d.append(l, b); if (small) { const s2 = document.createElement("small"); s2.textContent = small; d.append(s2); } cards.append(d); };
    card("Item and arm", String(o.kind || "?").replace(/_/g, " "), o.cell != null ? "picking arm " + (o.cell + 1) + (o.shelved ? " · " + o.shelved + " tote" + (o.shelved === 1 ? "" : "s") + " to the problem shelf" : "") : null);
    card("What failed", wo.tries ? wo.tries + " tries" : "could not pick it", [wo.tool, o.skill && o.skill !== "builtin" ? "program " + o.skill : "built-in program"].filter(Boolean).join(" · "));
    card("Cause", cause ? clip(firstSentence(cause), 110) : null, null, "wide");
    card("Fix", fix ? clip(firstSentence(fix), 110) : null, dep ? dep.name : null, "wide");
    if (done) card("Test: picked", done[1] + "% → " + done[0] + "%", "program in use → new" + (tries ? " · tries per line " + tries[1] + " → " + tries[0] : ""), "good");
    else if (gates.length) card("Test", gOK && gOK.pass ? "better" : "not better", firstSentence(gOK && gOK.why));
    if (rv) card("Reviewer", rv.state === "approve" ? (vetoes.length ? "approved after " + vetoes.length + " sent back" : "approved") : rv.state === "veto" ? "sent back" : "reading", rv.state === "veto" ? clip(firstSentence(rv.why), 90) : null, rv.state === "veto" ? "warn" : "");
    if (dep && cs.opened) card("Failure to live on QNX", fmtDur((dep.rx - cs.opened.rx) / 1e9), dep.built_qnx ? "built for QNX" : null);
    if (rts.length) { const r = rts[rts.length - 1]; card("Retry, same arm", r.ok === true ? "picked" : r.ok === false ? "could not pick it" : "on its way", "tote " + r.tote + (r.tries != null ? " · " + r.tries + (r.tries === 1 ? " try" : " tries") : "") + (r.program ? " · " + r.program : ""), r.ok === true ? "good" : ""); }
    else if (cs.end) card("Result", cs.end.stage === "closed" ? "closed" : "failed", firstSentence(cs.end.why || ""));
    // timeline with the clock times
    const tl = document.createElement("ol"); tl.className = "fact-tl";
    const step = (e, t) => { if (!e) return; const li = document.createElement("li"); const tm = document.createElement("b"); tm.textContent = clockOf(e.rx); li.append(tm, document.createTextNode(t)); tl.append(li); };
    step(cs.opened, "failure seen, case opened"); step(first("writing"), "engineer agent starts"); for (const g of gates) step(g, "test " + (g.pass ? "better" : "not better"));
    for (const v of vetoes) step(v, "reviewer sent it back"); step(ev.find((e) => e.stage === "review" && e.state === "approve"), "reviewer approved"); step(dep, "live on QNX"); for (const r of rts) step(r, "retry: " + (r.ok === true ? "picked" : r.ok === false ? "not picked" : "sent"));
    step(cs.end, cs.end && cs.end.stage === "closed" ? "case closed" : "case ended");
    // everything else behind "show full text"
    const det = document.createElement("details"); det.className = "fact-more"; const sm = document.createElement("summary"); sm.textContent = "Show full text and code"; det.append(sm);
    const keep = new Set(["H2"]); for (const el of [...box.children]) { if (keep.has(el.tagName) || el.classList.contains("outcome") || el.classList.contains("tools-card")) continue; if (el.classList.contains("fault")) { el.remove(); continue; } det.append(el); }
    { const tcd = box.querySelector(".tools-card"); if (tcd) box.append(tcd); }
    const h2 = box.querySelector("h2"); (h2 || box.firstChild) ? (h2 ? h2.after(evBox, cards, tl, det) : box.prepend(evBox, cards, tl, det)) : box.append(evBox, cards, tl, det);
    if (AG.view || AG.zoom) det.open = true;
  }
  setInterval(() => { if (!S.t0rx) return;     // the run's wall clock start (api/runs started_utc), for the run on screen now
    const want = CAPTURE ? new URLSearchParams(location.search).get("replay") : S.mode === "replay" && S.replay ? S.replay.run : "live";
    if (S.runStartMs && S.runStartFor === want) return;
    if (S.runStartFor !== want) { S.runStartMs = 0; S.runStartFor = want; }
    fetch("api/runs").then((r) => r.json()).then((j) => { if (S.runStartFor !== want) return; const name = want === "live" ? j.live : want.replace(/_s\d+_\d+$/, ""); const r = (j.runs || []).find((x) => x.run === name);
      if (r && r.started_utc) { let ms = Date.parse(r.started_utc); const sl = want !== "live" && /_s(\d+)_\d+$/.exec(want); if (sl) ms += (+sl[1]) * 1000; S.runStartMs = ms;
        for (const li of $("feed").children) if (li.dataset.rx) li.firstChild.textContent = utcMs(+li.dataset.rx); } }).catch(() => {}); }, 3000);
  function drawEvidence(root2) {           // each frame: the cell's own height picture, the tried grab point marked
    for (const cv of (root2 || document).querySelectorAll(".evidence canvas")) { const v = cv._vis; if (!v) continue; const g = cv.getContext("2d");
      drawTopDown(g, 0, 0, cv.width, cv.height, null, v, false, v.cell, null); }
  }
  setInterval(() => { if (S.pageMode === "agents") drawEvidence(); }, 1500);
  function fmtDur(sec) { if (!(sec >= 0)) return "-"; return sec >= 3600 ? Math.floor(sec / 3600) + " h " + Math.round(sec % 3600 / 60) + " min" : sec >= 60 ? Math.floor(sec / 60) + " min " + Math.round(sec % 60) + " s" : Math.round(sec) + " s"; }
  function renderSay(c) {
    const ol = $("ag-say"); ol.textContent = ""; const role = ["engineer", "reviewer", "analyst"].includes(AG.who) ? AG.who : null;
    setTxt("ag-say-who", (role ? ({ engineer: "AI engineer agent", reviewer: "AI reviewer agent", analyst: "AI analyst agent" })[role] : "all agents") + (c && (caseState(c).opened || {}).kind ? " · " + String(caseState(c).opened.kind).replace(/_/g, " ") : ""));
    let lines = c && role !== "analyst" ? c.say : Object.values(S.cases || {}).flatMap((x) => x.say).sort((a, b) => (a.rx || 0) - (b.rx || 0));
    if (role) lines = lines.filter((x) => x.role === role);
    // the agents' own words are the stream; their actions ("[reads TASK.md]", "[runs ./gate]") become a "now:" line under each agent
    const words = lines.filter((x) => !/^\s*\[/.test(x.text || ""));
    for (const x of words.slice(-20).reverse()) { const li = document.createElement("li"); li.className = "word " + (x.role || ""); li.addEventListener("click", () => li.classList.toggle("open"));
      const t = document.createElement("span"); t.className = "tm"; t.textContent = fmtAgo(x.rx) + " · " + ({ engineer: "engineer", reviewer: "reviewer", analyst: "analyst" }[x.role] || x.role || ""); li.append(t, document.createTextNode(plainMd(x.text || ""))); ol.append(li); }
    if (!words.length) { const li = document.createElement("li"); li.textContent = lines.length ? "The agents are working; their own words appear here as they write them." : "No agent is speaking right now."; ol.append(li); }
  }
  // ------------------------------------------------------------------ the arm's camera, isometric (owner Dec 13): the stock tote at
  // this arm's bin dock as a shaded 3D height surface seen from ~35 degrees, two view directions (every 6 s or "Turn the view"),
  // the grasp candidates as pins (cell vision "cand", else its chosen x,y) with the chosen one ringed, the gripped item lit.
  // Source of the heights: the camera frame (api/frame) when the cell saved one; otherwise the height map is rebuilt from the
  // world's own item list for that tote (the same items the simulated camera images) - the label says which.
  const TOTE_C0 = [-0.375, -0.50];                    // bin dock in the cell frame (CONTRACT v2.0); v2.2: from the map (bin - arm_base)
  function toteC(cell) { const cl = S.map && (S.map.cells || []).find((c) => c.id === cell); return cl && cl.bin && cl.base ? [cl.bin[0] - cl.base[0], cl.bin[1] - cl.base[1]] : TOTE_C0; }
  const AV = { az: 0, lastTurn: 0, frames: new Map() };
  function armTote(cell) {                            // the stock tote at this arm's bin dock (where 2, nearest the dock)
    { const w = S.watch.get("c" + cell), v = S.vision.get(cell);   // qnx2 Dec 14: the arm's own word first (its watch line, else its camera), not the nearest where-2 tote
      const id = (w && w.cmd && w.cmd.stock_tote) || (v && v.tote); if (id && S.totes.get(id)) return S.totes.get(id); }
    const cl = S.map && (S.map.cells || []).find((c) => c.id === cell); if (!cl || !cl.bin) return null; let best = null, bd = 0.6;
    for (const t of S.totes.values()) if (t[3] === 2) { const d = Math.hypot(t[1] - cl.bin[0], t[2] - cl.bin[1]); if (d < bd) { bd = d; best = t; } } return best;
  }
  function heightGrid(tote) {                         // 60 x 40 samples over the 0.60 x 0.40 interior, metres above the tote floor
    const W = 60, H = 40, g = new Float32Array(W * H); const items = S.bins.get(tote[0]) || []; const held = new Set([...S.held.values()].map((h) => h.item));
    const owner = new Int32Array(W * H).fill(-1);
    items.forEach((it, idx) => { if (held.has(it[0])) return; const [, , ix, iy, iz, rz, sx, sy, sz] = it;
      if (it.length >= 14 && it[10] != null) {         // full orientation (leaning panel, tilted spanner): top of the box along each vertical ray
        const [qw, qx, qy, qz] = [it[10], it[11], it[12], it[13]];
        const R = [1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw), 2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw), 2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy)];
        const hx = (sx || 0.08) / 2, hy = (sy || 0.08) / 2, hz = sz || 0.05; const dl = [R[6], R[7], R[8]];   // world up in the item frame (R^T e_z)
        const reach = Math.hypot(hx * 2, hy * 2, hz) / 2 + 0.01, ccx = ix + R[2] * hz / 2, ccy = iy + R[5] * hz / 2;
        for (let j = 0; j < H; j++) { const y = -0.20 + (j + 0.5) * 0.01; if (Math.abs(y - ccy) > reach) continue;
          for (let i = 0; i < W; i++) { const x = -0.30 + (i + 0.5) * 0.01; if (Math.abs(x - ccx) > reach) continue;
            const wx = x - ix, wy = y - iy, wz = -(iz || 0);              // ray origin at the tote floor, relative to the item origin, in the item frame:
            const o = [R[0] * wx + R[3] * wy + R[6] * wz, R[1] * wx + R[4] * wy + R[7] * wz, R[2] * wx + R[5] * wy + R[8] * wz];
            let t0 = -1e9, t1 = 1e9; const lo = [-hx, -hy, 0], hi = [hx, hy, hz];
            for (let a = 0; a < 3 && t0 <= t1; a++) { if (Math.abs(dl[a]) < 1e-9) { if (o[a] < lo[a] || o[a] > hi[a]) t1 = -1e9; continue; }
              let ta = (lo[a] - o[a]) / dl[a], tb = (hi[a] - o[a]) / dl[a]; if (ta > tb) { const tt = ta; ta = tb; tb = tt; } if (ta > t0) t0 = ta; if (tb < t1) t1 = tb; }
            if (t0 <= t1 && t1 > 0 && t1 > g[j * W + i]) { g[j * W + i] = t1; owner[j * W + i] = idx; } } }
        return; } const c = Math.cos(-(rz || 0)), s2 = Math.sin(-(rz || 0)), top = (iz || 0) + (sz || 0.05);
      for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) { const x = -0.30 + (i + 0.5) * 0.01 - ix, y = -0.20 + (j + 0.5) * 0.01 - iy; const lx = x * c - y * s2, ly = x * s2 + y * c;
        if (Math.abs(lx) <= (sx || 0.08) / 2 && Math.abs(ly) <= (sy || 0.08) / 2 && top > g[j * W + i]) { g[j * W + i] = top; owner[j * W + i] = idx; } } });
    return { g, W, H, owner, items };
  }
  // a clicked tote: its product, how many items, where it is, and the same iso height view (world bin = what is inside)
  const TC = { id: null };
  function openTote(id) { TC.id = id; $("tote-card").hidden = id == null; renderTote(); }
  window.verraFocusTote = (id) => openTote(id == null ? null : +id);   // qnx2 Dec 14: the agents' tote is focused (camera glides to it)
  function toteWhere(t) {
    if (!t) return "";
    const carried = [...S.robots.values()].find((r) => r.tote === t[0]);
    const cl = (S.map && S.map.cells || []).find((c) => (c.bin && Math.hypot(t[1] - c.bin[0], t[2] - c.bin[1]) < 0.6) || (c.order && Math.hypot(t[1] - c.order[0], t[2] - c.order[1]) < 0.6));
    if (cl) return "at picking arm " + (cl.id + 1) + (carried ? " (on robot " + carried.id + ")" : "");
    if (carried) return "on robot " + carried.id;
    return ({ 0: "on a storage shelf", 1: "on a robot", 2: "at a picking arm", 3: "at a picking arm", 4: "on the problem shelf", 5: "shipped" })[t[3]] || "";
  }
  function renderTote() {
    if (TC.id == null) return; const t = S.totes.get(TC.id); const items = S.bins.get(TC.id);
    const order = TC.id >= 5000; const n = items ? items.filter((it) => ![...S.held.values()].some((h) => h.item === it[0])).length : (t && t.length > 5 ? t[5] : null);
    setTxt("tc-title", (order ? "Order tote " : "Tote ") + TC.id + (!order && t && t[4] != null ? " · " + plainName(t[4]) : ""));
    setTxt("tc-sub", [n != null ? n + (n === 1 ? " item" : " items") + " inside" : "contents not reported yet", toteWhere(t)].filter(Boolean).join(" · "));
    const nm = (k) => { const sk = S.skus.find((x) => x.kind === k); return (sk ? sk.name : String(k)).replace(/_/g, " "); };
    const kinds = new Map(); for (const it of items || []) kinds.set(nm(it[1]), (kinds.get(nm(it[1])) || 0) + 1);
    setTxt("tc-list", [...kinds].map(([k, c]) => c + " × " + k).join(", "));
    const cv = $("tc-cam"), w = cv.clientWidth || 380, h = cv.clientHeight || 230, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0);
    const cl = t && (S.map && S.map.cells || []).find((c) => c.bin && Math.hypot(t[1] - c.bin[0], t[2] - c.bin[1]) < 0.6); const vis = cl ? S.vision.get(cl.id) : null;
    const live = vis && !(S.pickTask && S.pickTask.get(cl.id) === vis.task), half = Math.floor(w * 0.56);
    drawToteIso(g, 0, 0, half - 4, h, t && items ? t : null, { vis, live, cell: cl ? cl.id : null, az: AV.az, empty: items ? "This tote is empty." : "The world has not sent this tote's contents yet." });
    drawTopDown(g, half + 4, 0, w - half - 4, h, t && items ? t : null, vis, live, cl ? cl.id : null);
  }
  setInterval(() => { if (TC.id != null) renderTote(); }, 1000);
  $("tc-close").addEventListener("click", () => openTote(null));
  // drill down: the Analyze page with What happened filtered to one tote, arm or robot (owner Dec 14)
  function analyzeFor(kind, id) {
    if (id == null) return;
    $("feed-filter").value = ""; $("feed-arm").value = ""; $("feed-tote").value = ""; $("feed-robot").value = "";
    feedF = ""; for (const c of document.querySelectorAll("#feed-chips .chip")) c.classList.toggle("sel", !c.dataset.f);
    if (kind === "c") { const sel = $("feed-arm"); if (!sel.querySelector('option[value="' + id + '"]')) sel.add(new Option("Arm " + id + " (cell " + id + ")", String(id))); sel.value = String(id); }
    else if (kind === "t") $("feed-tote").value = String(id); else if (kind === "r") $("feed-robot").value = String(id);
    feedApply(); setPageMode("analyze");
    setTimeout(() => { const lg = document.querySelector(".an-log"); if (lg) lg.scrollIntoView({ behavior: "smooth", block: "start" }); }, 60);
  }
  $("tc-an").addEventListener("click", () => analyzeFor("t", TC.id));
  $("fc-an").addEventListener("click", () => { if (S.focus) analyzeFor(S.focus.k, S.focus.id); });
  function drawArmView(cv, cell, wall) {
    const w = cv.clientWidth || 600, h = cv.clientHeight || 300, rr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * rr)) { cv.width = Math.round(w * rr); cv.height = Math.round(h * rr); }
    const g = cv.getContext("2d"); g.setTransform(rr, 0, 0, rr, 0, 0);
    const tote = armTote(cell); const vis = S.vision.get(cell);
    const live = vis && !(S.pickTask && S.pickTask.get(cell) === vis.task);          // contact point shown from the vision until its pick
    const half = Math.floor(w * 0.56);
    const jt = S.joints.get(cell), tool = jt && Array.isArray(jt.tool) ? jt.tool : null;
    const lab = drawToteIso(g, 0, 0, half - 4, h, tote, { vis, live, cell, tool, grip: jt && jt.grip, az: AV.az, empty: "No tote at this arm's dock right now." });
    drawTopDown(g, half + 4, 0, w - half - 4, h, tote, vis, live, cell, tool);
    return lab;
  }
  // the arm's camera picture from straight above: the cell's own height frame (vision.frame via api/frame: float32 metres, row j = y
  // increasing, NaN = no return), darker = lower; without a saved frame, the world's items seen from above (labelled so)
  const FRM = new Map();
  function frameOf(vis) {
    if (!vis || !vis.frame || !vis.w || !vis.h) return null; const k = vis.frame; if (FRM.has(k)) return FRM.get(k); FRM.set(k, null); if (FRM.size > 24) FRM.delete(FRM.keys().next().value);
    const run = vis.run ? vis.run : S.mode === "replay" && S.replay ? S.replay.run : CAPTURE ? (new URLSearchParams(location.search).get("replay") || "current") : "current";
    fetch("api/frame?run=" + encodeURIComponent(run) + "&f=" + encodeURIComponent(k)).then((r) => r.ok ? r.arrayBuffer() : null).then((b) => { if (b && b.byteLength >= vis.w * vis.h * 4) FRM.set(k, new Float32Array(b, 0, vis.w * vis.h)); }).catch(() => {});
    return null;
  }
  function drawTopDown(g, X0, Y0, w, h, tote, vis, live, cell, tool) {
    const TOTE_C = toteC(cell);
    g.save(); g.beginPath(); g.rect(X0, Y0, w, h); g.clip(); g.translate(X0, Y0); g.fillStyle = "#1b2226"; g.fillRect(0, 0, w, h);
    g.fillStyle = "#e8eef0"; g.font = "600 13px 'IBM Plex Sans', system-ui"; g.fillText("The arm's camera, from above", 8, 18);
    const fr = vis ? frameOf(vis) : null;
    let M = null;                                       // cell frame (x,y) -> pixel
    if (fr && vis) {
      const s2 = Math.min((w - 16) / vis.w, (h - 44) / vis.h), ox = (w - vis.w * s2) / 2, oy = 28 + (h - 36 - vis.h * s2) / 2;
      const img = g.createImageData(vis.w, vis.h); const zf = vis.zfloor != null ? vis.zfloor : 0.32;
      for (let j = 0; j < vis.h; j++) for (let i = 0; i < vis.w; i++) { const z = fr[j * vis.w + i], o = ((vis.h - 1 - j) * vis.w + i) * 4;
        if (!isFinite(z)) { img.data[o] = img.data[o + 1] = img.data[o + 2] = 96; img.data[o + 3] = 255; continue; }
        const t = Math.max(0, Math.min(1, (z - zf) / 0.2)); const v = 30 + 225 * Math.pow(t, 0.7);
        img.data[o] = v * 0.92; img.data[o + 1] = v * 0.97; img.data[o + 2] = v; img.data[o + 3] = 255; }
      const tmp = document.createElement("canvas"); tmp.width = vis.w; tmp.height = vis.h; tmp.getContext("2d").putImageData(img, 0, 0);
      g.imageSmoothingEnabled = false; g.drawImage(tmp, ox, oy, vis.w * s2, vis.h * s2);
      M = (x, y) => [ox + (x - vis.x0) / vis.res * s2, oy + (vis.h - (y - vis.y0) / vis.res) * s2];
      g.fillStyle = "#9fb3c0"; g.font = "11px 'IBM Plex Sans', system-ui"; g.fillText("height frame saved by the cell · darker = lower, grey = no return", 8, h - 8);
    } else if (tote) {                                  // no saved frame: the world's items from above (tote frame -> cell frame)
      const TS = Array.isArray(S.toteSize) ? S.toteSize : [0.6, 0.4, 0.2]; const s2 = Math.min((w - 16) / TS[0], (h - 44) / TS[1]), cx = w / 2, cy = 28 + (h - 36) / 2;
      M = (x, y) => [cx + (x - TOTE_C[0]) * s2, cy - (y - TOTE_C[1]) * s2];
      const a = M(TOTE_C[0] - TS[0] / 2, TOTE_C[1] + TS[1] / 2); g.fillStyle = "#26343c"; g.fillRect(a[0], a[1], TS[0] * s2, TS[1] * s2);
      const HG = heightGrid(tote); for (let j = 0; j < HG.H; j++) for (let i = 0; i < HG.W; i++) { const z = HG.g[j * HG.W + i]; if (z <= 0.0005) continue; const v = Math.round(30 + 225 * Math.pow(Math.min(1, z / 0.2), 0.7));
        g.fillStyle = "rgb(" + Math.round(v * 0.92) + "," + Math.round(v * 0.97) + "," + v + ")"; const p = M(TOTE_C[0] - 0.30 + i * 0.01, TOTE_C[1] - 0.20 + (j + 1) * 0.01); g.fillRect(p[0], p[1], 0.01 * s2 + 0.5, 0.01 * s2 + 0.5); }
      g.fillStyle = "#9fb3c0"; g.font = "11px 'IBM Plex Sans', system-ui"; g.fillText("no saved frame: the world's items seen from above", 8, h - 8);
    } else { g.fillStyle = "#9aa6a3"; g.font = "13px 'IBM Plex Sans', system-ui"; g.fillText("No tote at this arm's dock right now.", 8, 40); }
    if (M && vis) contactMarks(g, M, vis, live, 1);
    if (M && tool) toolMark(g, M(tool[0], tool[1]), vis && vis.x != null ? M(vis.x, vis.y) : null, "arm");
    if (fr && vis && vis.rx && S.rx) { const age = (S.rx - vis.rx) / 1e9; if (age >= 0) { g.fillStyle = "#9fb3c0"; g.font = "11px 'IBM Plex Sans', system-ui"; g.fillText("picture taken " + (age < 1 ? "just now" : fmtN(age, 0) + " s ago") + ", when this try started", 8, 34); } }
    g.restore();
  }
  // the pick contact point before the arm moves: suction = a ringed dot, fingers = two finger marks open/2 either side along yaw;
  // pulsing while the try is pending; the other candidates small and dim
  function visLabel(v) {               // by how the point was chosen; a pick program's score field is not a rating (always 0): never shown
    const sc = v.score != null ? Number(v.score).toFixed(2) : null, tool = v.tool || "grasp";
    if (v.method === "net") return tool + " score " + sc + " (net's estimate it holds)";
    if (/^rule/.test(v.method || "")) return tool + " · rule's choice" + (sc != null ? " (score " + sc + ")" : "");
    if (v.method === "skill") return tool + " · pick program's choice";
    if (v.method === "click") return tool + " · operator's point";
    return tool + (sc != null ? " · score " + sc : "");
  }
  function toolMark(g, p, target, label) {         // the tool tip, and a dashed line to the point it is going for
    if (target) { g.strokeStyle = "rgba(21,181,168,.8)"; g.lineWidth = 1.5; g.setLineDash([4, 4]); g.beginPath(); g.moveTo(p[0], p[1]); g.lineTo(target[0], target[1]); g.stroke(); g.setLineDash([]); }
    g.strokeStyle = "#15b5a8"; g.lineWidth = 2.5; g.beginPath(); g.arc(p[0], p[1], 7, 0, 7); g.stroke(); g.beginPath(); g.moveTo(p[0] - 11, p[1]); g.lineTo(p[0] + 11, p[1]); g.moveTo(p[0], p[1] - 11); g.lineTo(p[0], p[1] + 11); g.stroke();
    if (label !== null) { g.fillStyle = "#9ff0e6"; g.font = "600 12px 'IBM Plex Sans', system-ui"; g.textAlign = "right"; g.fillText(label || "arm", p[0] - 12, p[1] + 18); g.textAlign = "left"; }
  }
  function contactMarks(g, M, vis, live, k) {
    if (Array.isArray(vis.cand)) for (const c of vis.cand) { const p = M(c[0], c[1]); g.fillStyle = "rgba(160,220,255,.45)"; g.beginPath(); g.arc(p[0], p[1], 2.5 * k, 0, 7); g.fill(); }
    if (vis.x == null) return; const p = M(vis.x, vis.y), pulse = live ? 0.5 + 0.5 * Math.sin(vnow() / 160) : 0, col = live ? "#ffd84d" : "rgba(255,216,77,.55)";
    if (vis.tool === "fingers" && vis.open > 0) { const dx = Math.cos(vis.yaw || 0) * vis.open / 2, dy = Math.sin(vis.yaw || 0) * vis.open / 2;
      for (const sgn of [-1, 1]) { const q = M(vis.x + sgn * dx, vis.y + sgn * dy), r = M(vis.x + sgn * dx * 1.7, vis.y + sgn * dy * 1.7); g.strokeStyle = col; g.lineWidth = 6; g.lineCap = "round"; g.beginPath(); g.moveTo(q[0], q[1]); g.lineTo(r[0], r[1]); g.stroke(); }
      g.strokeStyle = col; g.lineWidth = 1.5; g.setLineDash([3, 3]); const q1 = M(vis.x - dx, vis.y - dy), q2 = M(vis.x + dx, vis.y + dy); g.beginPath(); g.moveTo(q1[0], q1[1]); g.lineTo(q2[0], q2[1]); g.stroke(); g.setLineDash([]); }
    else { g.fillStyle = col; g.beginPath(); g.arc(p[0], p[1], 5, 0, 7); g.fill(); }
    if (live) { g.strokeStyle = "rgba(255,216,77," + (0.9 - 0.6 * pulse) + ")"; g.lineWidth = 2.5; g.beginPath(); g.arc(p[0], p[1], 9 + 7 * pulse, 0, 7); g.stroke(); }
    g.fillStyle = "#fff4c2"; g.font = "600 12px 'IBM Plex Sans', system-ui"; g.fillText(visLabel(vis) + (live ? "" : " · picked"), p[0] + 14, p[1] - 10);
  }
  // a tote's contents in 3D, seen from ~22 degrees above (owner Dec 13: heights must read, nothing exaggerated). Every item is a solid
  // box from the world's bin row (size sx,sy,sz; base z; orientation qw..qz or rz), lit top, darker sides, a soft contact shadow,
  // tops shaded in 2 cm steps; the tote's floor grid (5 cm), back walls, rim at its real depth with a cm scale; the view sways
  // slowly (+-10 degrees) so depth shows. o: {vis, az 0|1, empty, small}
  function drawToteIso(g, X0, Y0, w, h, tote, o) {
    const TOTE_C = toteC(o && o.cell);
    o = o || {}; g.save(); g.beginPath(); g.rect(X0, Y0, w, h); g.clip(); g.translate(X0, Y0);
    g.fillStyle = "#1b2226"; g.fillRect(0, 0, w, h);
    if (!tote) { g.fillStyle = "#9aa6a3"; g.font = (o.small ? "12px" : "15px") + " 'IBM Plex Sans', system-ui"; g.fillText(o.empty || "No tote here right now.", 10, o.small ? 18 : 28); g.restore(); return "no tote"; }
    const vis = o.vis || null, TS = Array.isArray(S.toteSize) ? S.toteSize : [0.6, 0.4, 0.2], LX = TS[0] / 2, LY = TS[1] / 2, TD = TS[2] || 0.2;
    const sway = 0;                                      // one fixed angle for every arm and tote (owner)
    // oriented like the arm's camera picture beside it: +x to the right, +y away from the viewer (a right-handed view, never mirrored),
    // seen from 30 degrees above and turned 20 degrees off square so the item sides show; "Turn the view" looks from the other end
    const el = 30 * Math.PI / 180, ang = (o.az ? Math.PI : 0) + 20 * Math.PI / 180 + sway;
    const dx = -Math.sin(ang), dy = -Math.cos(ang), se = Math.sin(el), ce = Math.cos(el);     // toward the viewer, on the floor
    const rx = -dy, ry = dx;                                                                   // screen right
    const sc = Math.min(w / (2 * LX * 1.25 + 2 * LY * 0.5), h / ((LX + LY) * se * 1.2 + TD * ce * 1.7)), cy0 = h * 0.56;
    const P = (x, y, z) => [w / 2 + (x * rx + y * ry) * sc, cy0 + ((x * dx + y * dy) * se - z * ce) * sc];
    const D = [dx * ce, dy * ce, se];                    // toward the viewer: larger = nearer, drawn later
    const poly = (pts, fill, stroke) => { g.beginPath(); pts.forEach((p, k) => { const q = P(p[0], p[1], p[2]); k ? g.lineTo(q[0], q[1]) : g.moveTo(q[0], q[1]); }); g.closePath(); if (fill) { g.fillStyle = fill; g.fill(); } if (stroke) { g.strokeStyle = stroke; g.stroke(); } };
    // tote floor and grid
    poly([[-LX, -LY, 0], [LX, -LY, 0], [LX, LY, 0], [-LX, LY, 0]], "#26343c", null);
    g.lineWidth = 1; g.strokeStyle = "rgba(120,160,200,.28)"; g.beginPath();
    for (let x = -LX; x <= LX + 1e-6; x += 0.05) { const a = P(x, -LY, 0), b = P(x, LY, 0); g.moveTo(a[0], a[1]); g.lineTo(b[0], b[1]); }
    for (let y = -LY; y <= LY + 1e-6; y += 0.05) { const a = P(-LX, y, 0), b = P(LX, y, 0); g.moveTo(a[0], a[1]); g.lineTo(b[0], b[1]); } g.stroke();
    // walls: the two far from the viewer filled (lit inside), the near two only outlined after the items
    const walls = [[[-LX, -LY], [LX, -LY], [0, 1]], [[LX, -LY], [LX, LY], [-1, 0]], [[LX, LY], [-LX, LY], [0, -1]], [[-LX, LY], [-LX, -LY], [1, 0]]];
    const far = (wl) => wl[2][0] * D[0] + wl[2][1] * D[1] > 0;          // inward normal facing the viewer = a back wall we see the inside of
    for (const wl of walls) if (far(wl)) poly([[wl[0][0], wl[0][1], 0], [wl[1][0], wl[1][1], 0], [wl[1][0], wl[1][1], TD], [wl[0][0], wl[0][1], TD]], "rgba(70,110,150,.32)", "rgba(140,185,230,.55)");
    // items as boxes
    const held = new Set([...S.held.values()].map((x) => x.item)); const boxes = []; let top = 0;
    for (const it of S.bins.get(tote[0]) || []) { if (held.has(it[0])) continue;
      const [, kind, ix, iy, iz, rz, sx0, sy0, sz0] = it; const hx = (sx0 || 0.08) / 2, hy = (sy0 || 0.08) / 2, hz = sz0 || 0.05;
      let R; if (it.length >= 14 && it[10] != null) { const [qw, qx, qy, qz] = [it[10], it[11], it[12], it[13]];
        R = [1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw), 2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw), 2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy)]; }
      else { const c = Math.cos(rz || 0), s2 = Math.sin(rz || 0); R = [c, -s2, 0, s2, c, 0, 0, 0, 1]; }
      const W = (lx, ly, lz) => [ix + R[0] * lx + R[1] * ly + R[2] * lz, iy + R[3] * lx + R[4] * ly + R[5] * lz, (iz || 0) + R[6] * lx + R[7] * ly + R[8] * lz];
      const F = shapeFaces(shapeOfKind(kind), hx, hy, hz).map((f) => ({ pts: f.pts.map((q) => W(q[0], q[1], q[2])), n: f.n, hole: f.hole }));
      const C = F.flatMap((f) => f.pts);
      const ztop = Math.max(...C.map((p) => p[2])); if (ztop > top) top = ztop;
      const ctr = W(0, 0, hz / 2); boxes.push({ C, F, R, kind, ztop, depth: ctr[0] * D[0] + ctr[1] * D[1] + ctr[2] * D[2] * 0.3 }); }
    // soft contact shadows (footprints on the floor), under everything
    for (const b of boxes) { const pts = b.C.map((p) => [p[0] + 0.006, p[1] + 0.006]); const hull = convexHull(pts); g.fillStyle = "rgba(0,0,0,.38)"; g.beginPath();
      hull.forEach((p, k) => { const q = P(p[0], p[1], 0.0005); k ? g.lineTo(q[0], q[1]) : g.moveTo(q[0], q[1]); }); g.closePath(); g.fill(); }
    boxes.sort((a, b) => a.depth - b.depth);
    const FACES = [[[0, 2, 6, 4], [-1, 0, 0]], [[1, 5, 7, 3], [1, 0, 0]], [[0, 4, 5, 1], [0, -1, 0]], [[2, 3, 7, 6], [0, 1, 0]], [[0, 1, 3, 2], [0, 0, -1]], [[4, 6, 7, 5], [0, 0, 1]]];
    // corner index = a*4 + b*2 + c with a: x-, x+; b: y-, y+; c: bottom, top  -> faces listed by local normal
    const FX = [[[0, 1, 3, 2], [-1, 0, 0]], [[4, 6, 7, 5], [1, 0, 0]], [[0, 4, 5, 1], [0, -1, 0]], [[2, 3, 7, 6], [0, 1, 0]], [[0, 2, 6, 4], [0, 0, -1]], [[1, 5, 7, 3], [0, 0, 1]]];
    const LIGHT = [-0.35, -0.45, 0.82];
    for (const b of boxes) {
      const col = hexRgb(skuColorKind(b.kind)), R = b.R;
      const vis2 = b.F.map((f) => { const n = f.n; const wn = [R[0] * n[0] + R[1] * n[1] + R[2] * n[2], R[3] * n[0] + R[4] * n[1] + R[5] * n[2], R[6] * n[0] + R[7] * n[1] + R[8] * n[2]]; return [f, wn]; })
        .filter(([f, wn]) => f.hole || wn[0] * D[0] + wn[1] * D[1] + wn[2] * D[2] > 0.01);      // facing the viewer (a coil's hole is drawn over its top)
      vis2.sort((a, c) => (a[0].hole ? 1 : 0) - (c[0].hole ? 1 : 0));
      for (const [f, wn] of vis2) {
        if (f.hole) { if (wn[2] > 0) poly(f.pts, "rgba(27,34,38,.92)", "rgba(10,16,20,.55)"); continue; }
        const lit = Math.max(0, wn[0] * LIGHT[0] + wn[1] * LIGHT[1] + wn[2] * LIGHT[2]); const up = wn[2] > 0.7;
        const step = up ? 0.92 + 0.08 * Math.min(1, Math.floor(b.ztop / 0.02) / 8) : 0;        // tops: 2 cm steps, higher = lighter
        const k = up ? step * (0.75 + 0.25 * lit) : 0.38 + 0.32 * lit;                        // sides clearly darker than tops
        poly(f.pts, "rgb(" + col.map((v) => Math.round(Math.min(255, v * k))).join(",") + ")", f.soft ? null : "rgba(10,16,20,.55)"); } }
    for (const wl of walls) if (!far(wl)) { g.lineWidth = 1.5; poly([[wl[0][0], wl[0][1], 0], [wl[1][0], wl[1][1], 0], [wl[1][0], wl[1][1], TD], [wl[0][0], wl[0][1], TD]], "rgba(70,110,150,.10)", "rgba(160,200,240,.85)"); }
    // rim scale: cm ticks up the nearest corner and the tote's depth written at the rim
    { let cx = LX, cy = LY, best = -1e9; for (const [x, y] of [[-LX, -LY], [LX, -LY], [LX, LY], [-LX, LY]]) { const d2 = x * D[0] + y * D[1]; if (d2 > best) { best = d2; cx = x; cy = y; } }
      g.fillStyle = "rgba(200,225,245,.9)"; g.font = "11px 'IBM Plex Sans', system-ui"; g.textAlign = "right";
      for (let z = 0.05; z <= TD + 1e-6; z += 0.05) { const a = P(cx, cy, z); g.fillRect(a[0] - 5, a[1], 10, 1); if (!o.small) g.fillText(Math.round(z * 100) + " cm", a[0] - 8, a[1] + 4); }
      if (!o.small) { const a = P(cx, cy, TD); g.textAlign = "left"; g.font = "600 12px 'IBM Plex Sans', system-ui"; g.fillText("tote " + Math.round(TD * 100) + " cm deep", a[0] + 8, a[1] - 6); } g.textAlign = "left"; }
    if (!o.small && vis) {                                // the pick contact point (cell frame -> tote frame), raised to its z
      const zc = (z) => z != null ? Math.max(0, z - (vis.zfloor != null ? vis.zfloor : 0.32)) : 0;
      contactMarks(g, (x, y) => P(x - TOTE_C[0], y - TOTE_C[1], zc(vis.z)), vis, o.live !== false && o.live, 1); }
    if (!o.small && o.tool) {                              // the arm's tool, live from its joints: you see it go down to the point it picks
      const t = o.tool, lx = t[0] - TOTE_C[0], ly = t[1] - TOTE_C[1], lz = t[2] - 0.32;
      if (Math.abs(lx) < 0.6 && Math.abs(ly) < 0.5) { const tip = P(lx, ly, Math.max(0, lz)), top = P(lx, ly, Math.max(0, lz) + 0.28);
        g.strokeStyle = "#e8eef0"; g.lineWidth = 5; g.lineCap = "round"; g.beginPath(); g.moveTo(top[0], top[1]); g.lineTo(tip[0], tip[1]); g.stroke();
        g.strokeStyle = "#15b5a8"; g.lineWidth = 3; g.beginPath(); g.moveTo(tip[0] - 7, tip[1]); g.lineTo(tip[0] + 7, tip[1]); g.stroke();
        toolMark(g, tip, vis && vis.x != null ? P(vis.x - TOTE_C[0], vis.y - TOTE_C[1], vis.z != null ? Math.max(0, vis.z - (vis.zfloor != null ? vis.zfloor : 0.32)) : 0) : null, o.grip ? "arm · holding" : "arm"); }
      else { g.fillStyle = "#9fb3c0"; g.font = "12px 'IBM Plex Sans', system-ui"; g.fillText("the arm is away from this tote (at the order tote or the tool rack)", 8, 18); } }
    g.fillStyle = "#e8eef0"; g.font = (o.small ? "600 11px" : "600 13px") + " 'IBM Plex Sans', system-ui"; g.textAlign = "left";
    g.fillText(top > 0.0005 ? "tallest item " + fmtN(top * 100, top < 0.1 ? 1 : 0) + " cm" : "empty", 8, h - 8);
    g.restore();
    return vis && vis.cams === 2 ? "two 3D cameras, fused" : "3D view of the tote, rebuilt from the world's item list for tote " + tote[0] + " (real sizes)";
  }
  // a product's solid as convex faces in its item frame (origin = bottom centre, z up to hz): box, ring (12-gon prism with the
  // hole drawn on its top), cylinder (16-gon prism, axis along the odd dimension), pouch (soft octagonal mound)
  function shapeFaces(shape, hx, hy, hz) {
    const box = () => { const P2 = (a, b, c) => [a * hx, b * hy, c * hz];
      return [{ pts: [P2(-1, -1, 0), P2(-1, -1, 1), P2(-1, 1, 1), P2(-1, 1, 0)], n: [-1, 0, 0] }, { pts: [P2(1, -1, 0), P2(1, 1, 0), P2(1, 1, 1), P2(1, -1, 1)], n: [1, 0, 0] },
        { pts: [P2(-1, -1, 0), P2(1, -1, 0), P2(1, -1, 1), P2(-1, -1, 1)], n: [0, -1, 0] }, { pts: [P2(-1, 1, 0), P2(-1, 1, 1), P2(1, 1, 1), P2(1, 1, 0)], n: [0, 1, 0] },
        { pts: [P2(-1, -1, 0), P2(-1, 1, 0), P2(1, 1, 0), P2(1, -1, 0)], n: [0, 0, -1] }, { pts: [P2(-1, -1, 1), P2(1, -1, 1), P2(1, 1, 1), P2(-1, 1, 1)], n: [0, 0, 1] }]; };
    const prism = (N, rx, ry, z0, z1, rx1, ry1, cx, cy, axis) => {   // an N-gon prism / frustum; axis "z" (default), or lying along "x" / "y"
      const out = [], ring = (r1, r2, z) => Array.from({ length: N }, (_, i) => { const a = 2 * Math.PI * i / N; return [Math.cos(a) * r1, Math.sin(a) * r2, z]; });
      const lo = ring(rx, ry, z0), hi = ring(rx1, ry1, z1), map = (p) => axis === "x" ? [p[2] - (z0 + z1) / 2, p[1], p[0] + cx] : axis === "y" ? [p[0], p[2] - (z0 + z1) / 2, p[1] + cy] : p;   // lying: the ring's second radius becomes height
      const nmap = (n) => axis === "x" ? [n[2], n[1], n[0]] : axis === "y" ? [n[0], n[2], n[1]] : n;
      for (let i = 0; i < N; i++) { const j = (i + 1) % N, a = 2 * Math.PI * (i + 0.5) / N, slope = (rx - rx1) / Math.max(1e-6, z1 - z0);
        out.push({ pts: [lo[i], lo[j], hi[j], hi[i]].map(map), n: nmap([Math.cos(a), Math.sin(a), Math.min(2, slope)]), soft: true }); }
      out.push({ pts: hi.slice().map(map), n: nmap([0, 0, 1]) }); out.push({ pts: lo.slice().reverse().map(map), n: nmap([0, 0, -1]) });
      return out; };
    if (shape === "ring") { const f = prism(16, hx, hy, 0, hz, hx, hy); f.push({ pts: Array.from({ length: 16 }, (_, i) => { const a = 2 * Math.PI * i / 16; return [Math.cos(a) * hx * 0.45, Math.sin(a) * hy * 0.45, hz + 0.0005]; }), n: [0, 0, 1], hole: true }); return f; }
    if (shape === "cyl") { const d = Math.max(hx, hy, hz), round = Math.abs(hx - hy) < 0.25 * d;
      if (round) return prism(16, hx, hy, 0, hz, hx, hy);
      if (hx >= hy) return prism(16, hz / 2, hy, -hx, hx, hz / 2, hy, hz / 2, 0, "x");      // lying along x: round section hz x 2*hy, length 2*hx
      return prism(16, hx, hz / 2, -hy, hy, hx, hz / 2, 0, hz / 2, "y"); }
    if (shape === "pouch") return prism(10, hx, hy, 0, hz, hx * 0.72, hy * 0.72);
    return box();
  }
  const SHAPE_C = new Map();
  function shapeOfKind(kind) {           // world skus "shape" -> how the solid is drawn
    if (SHAPE_C.has(kind)) return SHAPE_C.get(kind); const sk = S.skus.find((x) => x.kind === kind || x.sku === kind); if (!sk) return "box";
    const sh = String(sk.shape || "").toLowerCase(), k = String(sk.kind || kind).toLowerCase(); let r = "box";
    if (/coil|ring/.test(sh)) r = "ring"; else if (/cyl|shaft|can|bottle|tube|roll/.test(sh) || /shaft|can|bottle/.test(k)) r = "cyl"; else if (/pouch|bag|sack/.test(sh) || /bag|pouch|sack|harness/.test(k)) r = "pouch";
    if (S.skus.length) SHAPE_C.set(kind, r); return r;
  }
  function convexHull(pts) { const p = pts.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]); const cr = (o2, a, b) => (a[0] - o2[0]) * (b[1] - o2[1]) - (a[1] - o2[1]) * (b[0] - o2[0]);
    const lo = []; for (const q of p) { while (lo.length >= 2 && cr(lo[lo.length - 2], lo[lo.length - 1], q) <= 0) lo.pop(); lo.push(q); }
    const up = []; for (const q of p.slice().reverse()) { while (up.length >= 2 && cr(up[up.length - 2], up[up.length - 1], q) <= 0) up.pop(); up.push(q); } return lo.slice(0, -1).concat(up.slice(0, -1)); }
  function hexRgb(c) { const m = /^#?([0-9a-f]{6})$/i.exec(c || ""); if (!m) { const m2 = /rgb\((\d+),\s*(\d+),\s*(\d+)/.exec(c || ""); return m2 ? [+m2[1], +m2[2], +m2[3]] : [200, 170, 120]; } const n = parseInt(m[1], 16); return [n >> 16 & 255, n >> 8 & 255, n & 255]; }
  function skuColorKind(kind) { const sk = S.skus.find((x) => x.kind === kind || x.sku === kind); return sk ? skuColor(sk.sku) : "#c8aa78"; }

  $("fc-cam-turn").addEventListener("click", () => { AV.az = 1 - AV.az; AV.lastTurn = vnow(); });
  const CINAV = { cell: null };
  const CINP = { cell: null };                        // cinema: pickDetail caption strip
  function drawCinCap() {
    const lg = S.ulog.get("c" + CINP.cell) || [], box = $("cin-cap"), sig = lg.length + ":" + (lg.length ? lg[lg.length - 1][0] : 0); if (box.dataset.sig === sig) return; box.dataset.sig = sig; box.textContent = "";
    for (const x of lg.slice(-2).reverse()) { const d = document.createElement("div"); if (/nudge|prod/.test(x[1] || "")) d.className = "prod";
      const b = document.createElement("b"); b.textContent = "Cell " + CINP.cell + " · " + (x[1] || ""); d.append(b, document.createTextNode(x[2] || "")); box.append(d); }
    if (!lg.length) box.textContent = "Cell " + CINP.cell + ": no decisions logged yet.";
  }
  const CINU = { k: null, id: null };                 // cinema: the clicked unit's panel (clickUnit)
  function drawCinUnit() {
    const { k, id } = CINU, key = k + id; let title, state;
    if (k === "r") { const r = S.robots.get(id); title = "Robot " + id; state = r ? (STATE_NAMES[r.st] || r.st) + (r.tote ? ", carrying tote " + r.tote : "") : "not on the floor"; }
    else { const h = S.held.get(id); title = "Cell " + id + " · picking arm"; const kd = dockKind(id); state = [kd ? "tote of " + kd.replace(/_/g, " ") : "", S.tool.get(id) ? "tool: " + S.tool.get(id) : "", h ? "holding item " + h.item : ""].filter(Boolean).join(" · "); }
    setTxt("cu-title", title); setTxt("cu-state", (state || "") + "  ·  its own decisions, newest first");
    const lg = S.ulog.get(key) || [], ol = $("cu-log"), sig = lg.length + ":" + (lg.length ? lg[lg.length - 1][0] : 0);
    if (ol.dataset.sig !== sig) { ol.dataset.sig = sig; ol.textContent = "";
      for (const x of lg.slice(-9).reverse()) { const li = document.createElement("li"); const b = document.createElement("b"); b.textContent = (S.t0rx && x[0] ? fmtT((x[0] - S.t0rx) / 1e9) : "") + " " + (x[1] || ""); li.append(b, document.createTextNode(x[2] || "")); ol.append(li); }
      if (!lg.length) { const li = document.createElement("li"); li.textContent = "No decisions logged for it yet."; ol.append(li); } }
    const cv = $("cu-cam"); cv.hidden = k !== "c"; setTxt("cu-note", k === "c" ? drawArmView(cv, id, vnow()) || "" : "");
  }
  function renderPlots(force) { if (stTab === "stress") return; if (!plotsBuilt || plotsTarget !== PLAT()) buildPlots(); if (!STATSD) return; for (const p of PLOTS) renderOne(p.id); }
  function renderOne(id) {
    const st = STATSD; if (!st) return; const card = $("pl-" + id); if (!card) return;
    const tbl = card.querySelector(".ptable"); if (!tbl.hidden) { renderTable(id, tbl); }
    const [g, w, h] = ctx(id); const x0 = 40, y0 = h - 18, y1 = 8;
    if (id === "qnx") {
      const ipc = st.ipc || {}; const P = st.procs || {}; const tot = P.totals || null; const nR = (S.map && S.map.robots) || S.robots.size, nC = ((S.map && S.map.cells) || []).length;
      const procs = P.brain || (P.robots && P.robots.rows) ? P : null;
      const nProc = tot ? tot.processes : (ipc.api ? 1 + nR + nC : null);
      if (tot) { ipc.msgs_per_s = tot.msgs_per_s; ipc.api = P.ipc || ipc.api; }
      meta("qnx", PLAT(), (ipc.msg_rx != null ? fmtN(ipc.msg_rx) + " messages" : "-"));
      if (AN_AGENTS) {               // owner Dec 14 (via Fable): three big numbers, priorities on one line, no empty band
        const rpr = P.robots && P.robots.rows.length ? P.robots.rows[0][(P.robots.cols || []).indexOf("prio")] : null;
        const big = [[nProc != null ? fmtN(nProc) : "-", "processes"], [fmtN((S.metric && S.metric.robots_alive) != null ? S.metric.robots_alive : nR), "robots alive"], [fmtN(tot ? tot.deaths_detected : (st.deaths || 0)), "process deaths caught"]];
        const cw = w / 3; big.forEach(([v, l], i) => { g.textAlign = "left"; g.fillStyle = C.ink; g.font = "600 30px 'IBM Plex Sans', system-ui"; g.fillText(v, 8 + i * cw, 34); g.font = "13px 'IBM Plex Sans', system-ui"; g.fillStyle = C.ink2; g.fillText(l, 8 + i * cw, 54); });
        g.font = "13px 'IBM Plex Sans', system-ui"; g.fillStyle = C.ink2; g.textAlign = "left";
        g.fillText("Thread priority (higher runs first): brain messages " + (P.brain && P.brain.ipc_prio != null ? P.brain.ipc_prio : 21) + " · robot loops " + (rpr != null ? rpr : 20) + " · planner " + (P.brain && P.brain.prio != null ? P.brain.prio : 10), 8, 84);
        g.font = FONT; legend("qnx", []); card.querySelector(".pm").textContent = "Every robot, arm and skill is its own process, talking only by messages."; return; }
      g.fillStyle = C.ink; g.textAlign = "left"; g.font = "600 16px 'IBM Plex Sans', system-ui"; g.fillText("Our software on this floor now", 8, 18); g.font = FONT;   // the card heading names the platform
      const lines = [["our processes", nProc != null ? fmtN(nProc) + " (1 brain, " + ((P.robots && P.robots.rows.length) || nR) + " robots, " + ((P.cells && P.cells.length) || nC) + " arms" + (P.skills && P.skills.length ? ", " + P.skills.length + " skills" : "") + ")" : "-"],
        ["robot process deaths the brain caught", fmtN(tot ? tot.deaths_detected : (st.deaths || 0))],];
      const narrow = w < 520, half = narrow ? w : Math.min(w * 0.52, 420);
      const lh2 = narrow ? 17 : 15;
      lines.forEach(([k, v], i) => { g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(k, 8, (narrow ? 42 : 34) + i * lh2); g.fillStyle = C.ink; g.textAlign = "right"; g.fillText(v, half - 16, (narrow ? 42 : 34) + i * lh2); });
      // the priority ladder: reported by brain procs when present, else the design's ladder (labelled as such)
      // reported priorities where brain procs carries them (brain thread, its message thread, robot loops); arm loops: design value
      const rprio = P.robots && P.robots.rows.length ? P.robots.rows[0][(P.robots.cols || []).indexOf("prio")] : null;
      const ladder = [["brain message thread", P.brain && P.brain.ipc_prio != null ? P.brain.ipc_prio : 21], ["robot loops", rprio != null ? rprio : 20], ["brain planner", P.brain && P.brain.prio != null ? P.brain.prio : 10]];
      const ox = narrow ? 8 : half, oy = narrow ? 134 : 0;
      const lx = ox + 160, lw = w - lx - 40, mxp = Math.max(...ladder.map((x) => x[1]), 1);
      g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText("Priority we give our threads (higher runs first)", ox, oy + 14);
      const rh = narrow ? 22 : 14;
      ladder.forEach(([nm, pr], i) => { const y = oy + 20 + i * rh; g.fillStyle = C.ink; g.textAlign = "right"; g.fillText(nm, lx - 8, y + 10); hbar(g, lx, y + 1, lw * pr / mxp, rh - 4, C.acc); g.textAlign = "left"; g.fillText(String(pr), lx + lw * pr / mxp + 6, y + 10);
        HITS.qnx.rects.push({ x: lx, y, w: lw, h: 18, tip: nm + ": priority " + pr }); });
      legend("qnx", []);
      card.querySelector(".pm").textContent = "Each robot, arm and AI-written skill is its own process of our software; they talk only by messages. The brain learns of a process death through a QNX death notice.";
      return;
    }
    if (id === "thr") {
      const tp = st.throughput || []; const vals = tp.map((x) => x[1]); const avg = vals.length ? vals.reduce((a, b) => a + b, 0) / vals.length : 0; const pk = vals.length ? Math.max(...vals) : 0;
      meta("thr", vals.length ? fmtN(avg) + " average" : "-", tp.length + " minutes"); setTxt("fg-thr", vals.length ? fmtN(avg) : "-");
      if (!tp.length) return none(g, "No items picked yet.");
      const ym = nice(pk * 1.1); yaxis(g, w, x0, y0, y1, 0, ym); const X = (i) => x0 + (w - x0 - 8) * i / Math.max(1, tp.length - 1), Y = (v) => y0 - (y0 - y1) * v / ym;
      g.fillStyle = "rgba(37,125,224,.10)"; g.beginPath(); g.moveTo(X(0), y0); tp.forEach((p, i) => g.lineTo(X(i), Y(p[1]))); g.lineTo(X(tp.length - 1), y0); g.closePath(); g.fill();
      g.strokeStyle = C.s[0]; g.lineWidth = 2; g.lineJoin = "round"; g.beginPath(); tp.forEach((p, i) => i ? g.lineTo(X(i), Y(p[1])) : g.moveTo(X(i), Y(p[1]))); g.stroke(); g.lineWidth = 1;
      refLine(g, x0, w - 8, Y(avg), "average " + fmtN(avg));
      const ip = vals.indexOf(pk); g.fillStyle = C.s[0]; g.beginPath(); g.arc(X(ip), Y(pk), 4, 0, 7); g.fill(); g.fillStyle = C.ink; g.textAlign = ip > tp.length / 2 ? "right" : "left"; g.fillText("peak " + fmtN(pk), X(ip) + (ip > tp.length / 2 ? -6 : 6), Y(pk) + 4);
      g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText("minute " + tp[0][0], x0, y0 + 13); g.textAlign = "right"; g.fillText("minute " + tp[tp.length - 1][0], w - 8, y0 + 13);
      HITS.thr = { line: tp.map((p, i) => [X(i), Y(p[1]), "minute " + p[0] + ": " + fmtN(p[1]) + " items/h"]) };
      return;
    }
    if (id === "cyc") {
      const c = st.cycle_s || []; meta("cyc", c.length ? "median " + fmtN(quant(c, 0.5), 1) + " s" : "-", c.length + " orders, " + (st.open_orders || 0) + " open"); setTxt("fg-ord", fmtN(st.open_orders || 0));
      if (!c.length) return none(g, "No order finished yet.");
      const H = histo(g, x0, y0, w - 8, y1 + 10, c, "s", "cyc"); vRef(g, H.X(quant(c, 0.5)), y0, y1, "median " + fmtN(quant(c, 0.5), 1)); vRef(g, H.X(quant(c, 0.95)), y0, y1 + 12, "p95 " + fmtN(quant(c, 0.95), 1));
      return;
    }
    if (id === "util") {
      const cats = st.util_cats || []; const per = st.util || {}; const ids = Object.keys(per).sort((a, b) => a - b);
      // fixed identity order (validated): carrying s1, waiting s2, driving empty s3, loading s4, idle = surface-2 with a border, rest after
      const order = ["carrying", "waiting", "driving_empty", "loading", "idle", "charging", "stopped_for_person", "down"];
      const col = { carrying: C.s[0], waiting: C.s[1], driving_empty: C.s[2], loading: C.s[3], idle: C.surf2, charging: C.s[4], stopped_for_person: C.s[6], down: C.s[7] };
      const tot = {}; for (const c of cats) tot[c] = ids.reduce((a, id2) => a + (per[id2][cats.indexOf(c)] || 0), 0); const T = Object.values(tot).reduce((a, b) => a + b, 0) || 1;
      const busy = (tot.carrying || 0) + (tot.driving_empty || 0) + (tot.loading || 0);
      meta("util", fmtN(100 * busy / T) + "% moving or loading", ids.length + " robots");
      if (!ids.length) return none(g, "No robot data yet.");
      let x = 8; const bw = w - 16, by = 14, bh = 24;
      for (const c of order) { const v = tot[c] || 0; if (!v) continue; const ww = bw * v / T; g.fillStyle = col[c]; g.fillRect(x, by, Math.max(0, ww - 2), bh); if (c === "idle") { g.strokeStyle = C.ink3; g.strokeRect(x + 0.5, by + 0.5, Math.max(0, ww - 3), bh - 1); }
        HITS.util.rects.push({ x, y: by, w: ww, h: bh, tip: c.replace(/_/g, " ") + ": " + fmtN(100 * v / T, 1) + "% of robot time" });
        if (ww > 44) { g.fillStyle = c === "idle" ? C.ink : "#ffffff"; g.textAlign = "center"; g.fillText(fmtN(100 * v / T) + "%", x + ww / 2, by + 16); } x += ww; }
      // compact per-robot table under the bar: busy share, sorted
      const rows = ids.map((id2) => { const u = per[id2]; const s2 = u.reduce((a, b) => a + b, 0) || 1; const bz = (u[cats.indexOf("carrying")] + u[cats.indexOf("driving_empty")] + u[cats.indexOf("loading")]) / s2; return [id2, bz, u[cats.indexOf("waiting")] / s2]; }).sort((a, b) => b[1] - a[1]);
      g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText("busiest robots (moving or loading)", 8, by + bh + 18);
      rows.slice(0, 6).forEach((r, i) => { const cx = 8 + (i % 3) * ((w - 16) / 3), cy = by + bh + 36 + Math.floor(i / 3) * 16; g.fillStyle = C.ink; g.textAlign = "left"; g.fillText("robot " + r[0], cx, cy); g.textAlign = "right"; g.fillText(fmtN(100 * r[1]) + "%", cx + (w - 16) / 3 - 12, cy); });
      legend("util", order.filter((c) => tot[c]).map((c) => [col[c], c.replace(/_/g, " "), c === "idle"]));
      return;
    }
    if (id === "heat") {
      const cells = heatMode === "wait" ? st.heat_wait : st.heat;
      if (!cells || !st.w) { meta("heat", "-", 0); return none(g, "No robot positions yet."); }
      const k = Math.min((w - 70) / st.w, h / st.h), ox = 4; const mx = Math.max(1, ...cells.map((c) => c[2]));
      g.fillStyle = "#f7f9f8"; g.fillRect(ox, 0, st.w * k, st.h * k);
      if (S.map && S.map.rows) S.map.rows.forEach((row, j) => { for (let i = 0; i < row.length; i++) if (row[i] === "#" || row[i] === "W") { g.fillStyle = row[i] === "#" ? "#e3dccf" : "#d5dcda"; g.fillRect(ox + i * k, (st.h - 1 - j) * k, k, k); } });
      const step = (v) => C.q[Math.min(5, Math.floor(6 * Math.sqrt(v / mx)))];
      for (const [i, j, v] of cells) { g.fillStyle = step(v); g.fillRect(ox + i * k, (st.h - 1 - j) * k, Math.max(1, k - 0.5), Math.max(1, k - 0.5)); HITS.heat.rects.push({ x: ox + i * k, y: (st.h - 1 - j) * k, w: k, h: k, tip: "cell (" + i + ", " + j + "): " + fmtN(v, 1) + " robot-seconds" }); }
      const lx = ox + st.w * k + 10; g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(heatMode === "wait" ? "waiting" : "all time", lx, 12);
      C.q.forEach((c, i) => { g.fillStyle = c; g.fillRect(lx, 20 + (5 - i) * 13, 14, 11); }); g.fillStyle = C.ink2;
      g.fillText(fmtN(mx) + " robot-s", lx + 18, 29); g.fillText(fmtN(mx / 4) + " robot-s", lx + 18, 20 + 2.5 * 13 + 9); g.fillText("0 robot-s", lx + 18, 20 + 5 * 13 + 9);   // sqrt scale: mid step = max/4
      meta("heat", heatMode === "wait" ? "where robots wait" : "where robots drive", cells.length + " cells"); return;
    }
    if (id === "prod") {
      const pr = Object.entries(st.prod || {}).map(([k2, v]) => ({ sku: +k2, n: v[0], first: v[1], tries: v[2] })).filter((x) => x.n).sort((a, b) => b.n - a.n);
      const N = pr.reduce((a, b) => a + b.n, 0); const big = pr.filter((p) => p.n >= 10); const Nb = big.reduce((a, b) => a + b.n, 0);
      meta("prod", Nb ? fmtN(100 * big.reduce((a, b) => a + b.first, 0) / Nb) + "% at first try" : "too few picks yet", N + " picks, " + pr.length + " products"); setTxt("fg-pick", N ? fmtN(100 * pr.reduce((a, b) => a + b.first, 0) / N) + "%" : "-");   // all picks so far
      if (!pr.length) return none(g, "No picks yet.");
      const rowH = 16, xl = 112, W2 = w - xl - 112; const rows = pr.slice(0, Math.floor((h - 4) / rowH));
      rows.forEach((p, j) => { const y = 4 + j * rowH, bh = 10; const small = p.n < 10; const f = p.first / p.n; const [lo, hi] = wilson(p.first, p.n);
        g.fillStyle = C.ink; g.textAlign = "right"; g.fillText(shortName(plainName(p.sku)), xl - 6, y + 10);
        g.fillStyle = C.surf2; g.fillRect(xl, y + 1, W2, bh); hbar(g, xl, y + 1, W2 * f, bh, small ? C.grey : C.s[0]);
        if (!small) { g.strokeStyle = C.ink2; g.beginPath(); g.moveTo(xl + W2 * lo, y + 6); g.lineTo(xl + W2 * hi, y + 6); g.moveTo(xl + W2 * lo, y + 3); g.lineTo(xl + W2 * lo, y + 9); g.moveTo(xl + W2 * hi, y + 3); g.lineTo(xl + W2 * hi, y + 9); g.stroke(); }
        g.fillStyle = small ? C.ink3 : C.ink; g.textAlign = "left"; g.fillText(small ? "too few picks (" + p.n + ")" : fmtN(100 * f) + "%", xl + W2 + 6, y + 10);
        HITS.prod.rects.push({ x: xl, y, w: W2 + 60, h: rowH, tip: plainName(p.sku) + ": " + p.first + " of " + p.n + " at first try" + (small ? " (too few to judge)" : ", 95% CI " + fmtN(100 * lo) + "–" + fmtN(100 * hi) + "%") + ", " + fmtN(p.tries / p.n, 1) + " tries per item" }); });
      return;
    }
    if (id === "ladder") {
      const L = st.ladder || [0, 0, 0, 0, 0]; const names = ["first grasp", "second spot", "finger gripper", "stir and retry", "problem shelf"]; const tot = L.reduce((a, b) => a + b, 0);
      meta("ladder", tot ? fmtN(100 * L[0] / tot) + "% at the first grasp" : "-", tot + " items");
      if (!tot) return none(g, "No items finished yet.");
      const xl = 112, W2 = w - xl - 50, rowH = (h - 6) / 5, mx = Math.max(...L);
      names.forEach((nm, i) => { const y = 3 + i * rowH, bh = Math.min(20, rowH - 6); const prob = i === 4;
        g.fillStyle = prob ? C.critical : C.ink; g.textAlign = "right"; g.fillText((prob ? "✕ " : "") + nm, xl - 6, y + bh / 2 + 4);
        hbar(g, xl, y, W2 * L[i] / mx, bh, prob ? C.critical : C.s[0]); g.fillStyle = C.ink; g.textAlign = "left"; g.fillText(fmtN(L[i]), xl + W2 * L[i] / mx + 6, y + bh / 2 + 4);
        HITS.ladder.rects.push({ x: xl, y, w: W2, h: bh, tip: nm + ": " + L[i] + " items (" + fmtN(100 * L[i] / tot, 1) + "%)" }); });
      return;
    }
    if (id === "arm") {
      const v = (st.vision_ms || []).slice(-500);
      meta("arm", v.length ? fmtN(quant(v, 0.5), 1) + " ms median" : "-", v.length + " grasps");
      if (!v.length) return none(g, "No grasps yet.");
      const H = histo(g, x0, y0, w - 8, y1 + 10, v, "ms", "arm", 16); vRef(g, H.X(quant(v, 0.5)), y0, y1, "median " + fmtN(quant(v, 0.5), 1));
      return;
    }
    if (id === "late") {
      const lh = st.late_hist || [], ed = st.late_edges || []; const n = st.late_n || 0;
      meta("late", n ? PLAT() : "-", n + " tasks");
      if (!n) return none(g, "No arm tasks finished yet.");
      const mxl = nice(Math.max(1, ...lh)); yaxis(g, w, x0, y0, y1, 0, mxl); const W = (w - x0 - 8) / Math.max(1, lh.length), bwid = Math.min(24, W - 2);
      lh.forEach((c, i) => { const bh = (y0 - y1) * c / mxl, x = x0 + i * W + (W - bwid) / 2; vbar(g, x, y0, bwid, bh, C.s[0]); g.fillStyle = C.ink2; g.textAlign = "center"; if (i % 2 === 0 || W > 40) g.fillText("<" + fmtN((ed[i + 1] || 1e5) / (ed[i + 1] >= 1000 ? 1000 : 1)) + (ed[i + 1] >= 1000 ? "k" : ""), x + bwid / 2, y0 + 13);
        HITS.late.rects.push({ x, y: y0 - Math.max(bh, 6), w: bwid, h: Math.max(bh, 6), tip: (ed[i] || 0) + "–" + (ed[i + 1] || "∞") + " µs: " + c + " tasks" }); });
      return;
    }
    if (id === "safe") {
      const ms = st.min_sep || []; const lo = ms.length ? Math.min(...ms.map((x) => x[1])) : null;
      meta("safe", lo != null ? "closest " + fmtN(lo, 2) + " m" : "-", ms.length + " seconds"); setTxt("fg-safe", lo != null ? fmtN(lo, 2) + " m" : "-");
      if (!ms.length) return none(g, "No separation data yet.");
      const yl = Math.min(0.6, lo - 0.05), yh = Math.max(lo + 0.5, ...ms.map((x) => x[1])) ; const t0 = ms[0][0], t1 = ms[ms.length - 1][0] || 1;
      yaxis(g, w, x0, y0, y1, yl, yh, (v) => fmtN(v, 2)); const X = (t) => x0 + (w - x0 - 8) * (t - t0) / Math.max(1, t1 - t0), Y = (v) => y0 - (y0 - y1) * (v - yl) / (yh - yl);
      refLine(g, x0, w - 8, Y(0.70), "contact 0.70 m");
      g.strokeStyle = C.s[0]; g.lineWidth = 2; g.beginPath(); ms.forEach((p, i) => i ? g.lineTo(X(p[0]), Y(p[1])) : g.moveTo(X(p[0]), Y(p[1]))); g.stroke(); g.lineWidth = 1;
      g.fillStyle = C.ink2; g.textAlign = "left"; g.fillText(fmtN(t0) + " s", x0, y0 + 13); g.textAlign = "right"; g.fillText(fmtN(t1) + " s", w - 8, y0 + 13);
      HITS.safe = { line: ms.map((p) => [X(p[0]), Y(p[1]), fmtN(p[0]) + " s: closest " + fmtN(p[1], 2) + " m"]) }; return;
    }
    if (id === "stock") {
      const sk = Object.entries(st.stock || {}).map(([k2, v]) => [+k2, v]).sort((a, b) => a[1] - b[1]); const mx = Math.max(1, ...sk.map((x) => x[1]));
      meta("stock", sk.length ? "lowest: " + plainName(sk[0][0]) + ", " + sk[0][1] : "-", sk.reduce((a, b) => a + b[1], 0) + " items");
      if (!sk.length) return none(g, "No stock reported yet.");
      const xl = 112, W2 = w - xl - 70, rowH = 15;
      sk.slice(0, Math.floor((h - 4) / rowH)).forEach(([k2, v], j) => { const y = 3 + j * rowH; const low = v < mx * 0.2;
        g.fillStyle = C.ink; g.textAlign = "right"; g.fillText(shortName(plainName(k2)), xl - 6, y + 10); hbar(g, xl, y + 1, W2 * v / mx, 10, low ? C.warning : C.s[0]);
        g.fillStyle = C.ink; g.textAlign = "left"; g.fillText(fmtN(v) + (low ? "  ⚠ low" : ""), xl + W2 * v / mx + 6, y + 10);
        HITS.stock.rects.push({ x: xl, y, w: W2, h: rowH, tip: plainName(k2) + ": " + v + " items left" + (low ? " (low)" : "") }); });
    }
  }
  function csvRows(id) {
    const st = STATSD || {};
    if (id === "qnx") {
      const P = st.procs || {}; const rows = [["process", "pid", "priority", "policy", "state"]];
      if (P.brain) rows.push([P.brain.name, P.brain.pid, P.brain.prio + " (ipc " + P.brain.ipc_prio + ")", P.brain.policy, P.brain.state]);
      for (const c of P.cells || []) rows.push([c.name, c.pid, c.prio != null ? c.prio : "", c.policy || "", c.state]);
      const cols = (P.robots && P.robots.cols) || []; for (const r of (P.robots && P.robots.rows) || []) { const g2 = (k) => r[cols.indexOf(k)]; rows.push(["vr_robot " + g2("id"), g2("pid"), g2("prio"), g2("policy"), g2("state")]); }
      for (const k of P.skills || []) rows.push([k.name || JSON.stringify(k), k.pid || "", k.prio || "", k.policy || "", k.state || ""]);
      if (rows.length === 1) rows.push(["(no process table yet)", "", "", "", ""]);
      return rows;
    }
    if (id === "thr") return [["minute", "items_per_hour"], ...(st.throughput || [])];
    if (id === "cyc") return [["order_cycle_s"], ...(st.cycle_s || []).map((v) => [v])];
    if (id === "util") return [["robot", ...(st.util_cats || []).map((c) => c + "_s")], ...Object.entries(st.util || {}).map(([k, v]) => [k, ...v])];
    if (id === "heat") return [["col", "row", "robot_seconds"], ...((heatMode === "wait" ? st.heat_wait : st.heat) || [])];
    if (id === "prod") return [["product", "picks", "first_try_ok", "first_try_pct", "tries_per_item"], ...Object.entries(st.prod || {}).map(([k, v]) => [plainName(+k), v[0], v[1], v[0] ? fmtN(100 * v[1] / v[0], 1) : "", v[0] ? fmtN(v[2] / v[0], 2) : ""])];
    if (id === "ladder") return [["step", "items"], ...["first grasp", "second spot", "finger gripper", "stir and retry", "problem shelf"].map((n, i) => [n, (st.ladder || [])[i] || 0])];
    if (id === "arm") return [["vision_ms"], ...(st.vision_ms || []).map((v) => [v])];
    if (id === "late") return [["loop_late_from_us", "tasks"], ...(st.late_hist || []).map((c, i) => [(st.late_edges || [])[i], c])];
    if (id === "safe") return [["t_s", "min_sep_m"], ...(st.min_sep || [])];
    if (id === "stock") return [["product", "items_left"], ...Object.entries(st.stock || {}).map(([k, v]) => [plainName(+k), v])];
    return [];
  }
  function renderTable(id, el) {
    const rows = csvRows(id).slice(0, 400); const sig = JSON.stringify(rows).length + ":" + rows.length; if (el.dataset.sig === sig) return; el.dataset.sig = sig;
    const t = document.createElement("table"); rows.forEach((r, i) => { const tr = document.createElement("tr"); for (const c of r) { const td = document.createElement(i ? "td" : "th"); td.textContent = c; tr.append(td); } t.append(tr); });
    el.textContent = ""; el.append(t);
  }
  function exportCsv(id) {
    const text = "# " + (PLOTS.find((p) => p.id === id) || {}).t + " - " + PLAT() + " - run " + (S.run || "") + "\n" + csvRows(id).map((r) => r.join(",")).join("\n");
    const a = document.createElement("a"); a.href = URL.createObjectURL(new Blob([text], { type: "text/csv" })); a.download = "verra-" + id + "-" + (S.run || "run") + ".csv"; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 2000);
  }
  // event log filter
  $("feed-filter").addEventListener("input", feedApply); for (const id of ["feed-arm", "feed-tote", "feed-robot"]) { const el = $(id); if (el) el.addEventListener("input", feedApply); }
  for (const c of document.querySelectorAll("#feed-chips .chip")) c.addEventListener("click", () => { feedF = c.dataset.f; for (const o of document.querySelectorAll("#feed-chips .chip")) o.classList.toggle("sel", o === c); feedApply(); });

  // ------------------------------------------------------------------ SET UP: Design a floor (zones -> shelves fill in like parking bays)
  const FD = { look: "ecommerce", w: 64, h: 40, zones: [], tool: "STORAGE", depth: 2, aisle: 1, run: "ns", arms: 3, robots: 24, preview: null, drag: null, timer: 0, seq: 0 };
  const FD_COL = { STORAGE: "196,150,90", PICKING: "79,209,197", SHIPPING: "61,220,151", PARKING: "122,162,255" };
  // how each floor names its zones on the page (the map keys stay STORAGE / PICKING / SHIPPING / PARKING)
  const FD_LOOK = { car_factory: { label: { STORAGE: "PARTS STORE", PICKING: "KITTING", SHIPPING: "TO ASSEMBLY LINE", PARKING: "PARKING" }, col: { SHIPPING: "244,114,48" }, belt: "assembly line", flow: "Kits of parts for each car: robots bring parts totes from the parts store, the arms build one kit per car into a kit tote, and the kits go to the stations on the assembly line." },
    ecommerce: { label: {}, col: {}, belt: "parcel belt to the trucks", flow: "Customer orders: robots bring product totes from storage, the arms pick each ordered item into the order tote, and finished orders ride the parcel belt to the delivery trucks." },
    dense: { label: {}, col: {}, belt: "parcel belt", flow: "Dense storage: tighter aisles and more shelves for the same work as the online store." } };
  // starting points: the brain's own example layouts (brain/scenarios/specs), scaled to the chosen size
  const FD_BASE = {
    // the brain's own specs (brain/scenarios/specs/*.json): size, shelf direction, arms and robots differ, not only the zones
    ecommerce: { w: 40, h: 26, run: "ns", arms: 3, robots: 16, z: [["PARKING", 2, 2, 37, 3], ["STORAGE", 2, 6, 14, 23], ["PICKING", 17, 6, 26, 23], ["SHIPPING", 29, 16, 37, 23]],
      goods: "consumer goods: small and large boxes, bottles standing and lying, cans, flat pouches, blister cards, paint tins, polybags, tubes, mallets", ship: "one shipping dock to the delivery trucks" },
    car_factory: { w: 64, h: 40, run: "ew", arms: 8, robots: 53, z: [["PARKING", 2, 2, 61, 5], ["STORAGE", 2, 8, 26, 37], ["PICKING", 29, 8, 42, 37], ["SHIPPING", 45, 22, 61, 37]],
      goods: "car parts for line-side kitting: brackets, bolt boxes, sensor modules, hose coils, brake pads, small castings, wiring harnesses, sheet panels standing on edge, bags of loose parts, open-end spanners, gear shafts", ship: "three docks to the assembly line" },
    dense: { w: 96, h: 48, z: [["PARKING", 2, 2, 93, 9], ["STORAGE", 2, 12, 56, 45], ["PICKING", 59, 12, 72, 45], ["SHIPPING", 75, 32, 93, 45]] },
  };
  const FD_PRESETS = Object.fromEntries(Object.entries(FD_BASE).map(([k, B]) => [k, (w, h) => B.z.map(([n, x0, y0, x1, y1]) => {
    const sx = (v) => v <= 2 ? v : v >= B.w - 3 ? w - (B.w - v) : Math.round(v * w / B.w), sy = (v) => v <= 2 ? v : v >= B.h - 3 ? h - (B.h - v) : Math.round(v * h / B.h);
    return { name: n, rect: [sx(x0), sy(y0), sx(x1), sy(y1)] }; })]));


  function fdSpec() { return { w: FD.w, h: FD.h, zones: FD.zones.map((z) => ({ name: z.name, rect: z.rect.slice() })), rack_depth: FD.depth, aisle: FD.aisle, rack_run: FD.run, arms: FD.arms, robots: FD.robots }; }
  function fdLoad(p) { FD.edited = false;
    const B = FD_BASE[p]; if (B) { FD.w = B.w; FD.h = B.h; if (B.run) FD.run = B.run; if (B.robots) FD.robots = B.robots; if (B.arms) { FD.arms = B.arms; FD.armsPreset = true; const ai = $("fd-arms"); ai.value = B.arms; $("fd-armsv").textContent = String(B.arms); }
      for (const [id, key, unit] of [["fd-w", "w", " cells"], ["fd-h", "h", " cells"], ["fd-robots", "robots", ""], ["fd-arms", "arms", ""]]) { const inp = $(id); if (!inp || inp.disabled) continue; inp.value = FD[key]; $(id + "v").textContent = inp.value + unit + (key === "w" || key === "h" ? " (" + fmtN(inp.value * 0.75, 1) + " m)" : ""); }
      for (const x of document.querySelectorAll("#fd-run button")) x.classList.toggle("sel", x.dataset.v === FD.run);
      for (const x of document.querySelectorAll("#fd-tools button[data-p]")) x.classList.toggle("sel", x.dataset.p === p);
      let g = $("fd-goods"); if (!g) { g = document.createElement("div"); g.id = "fd-goods"; g.className = "fd-goods"; const wrap = document.querySelector(".fd-wrap"); wrap.after(g); }
      g.textContent = ""; const fl = document.createElement("b"); fl.textContent = (FD_LOOK[p] || {}).flow || ""; g.append(fl);
      if (B.goods) g.append(document.createElement("br"), document.createTextNode("Goods: " + B.goods + (B.ship ? "; " + B.ship : "") + "."));
      const liveR = S.map && /car/.test(S.map.scenario || "") === (p === "car_factory") ? S.map.robots : null;
      if (liveR && liveR !== B.robots) g.append(document.createElement("br"), document.createTextNode("Robots: " + B.robots + " is this floor's default; the floor running now has " + liveR + ".")); }
    FD.look = p;
    { const LK = FD_LOOK[p] || FD_LOOK.ecommerce, base = { STORAGE: "Storage", PICKING: "Picking", SHIPPING: "Shipping", PARKING: "Parking" };   // the draw buttons use this floor's words
      for (const x of document.querySelectorAll("#fd-tools button[data-z]")) { const z = x.dataset.z; if (base[z]) x.textContent = LK.label[z] ? LK.label[z].charAt(0) + LK.label[z].slice(1).toLowerCase() : base[z]; } }
    FD.zones = FD_PRESETS[p](FD.w, FD.h).map((z) => ({ name: z.name, rect: z.rect.map((v) => Math.max(1, v)) })); fdClamp(); fdPreviewSoon(0); }
  function fdClamp() { for (const z of FD.zones) { const r = z.rect; r[0] = Math.max(1, Math.min(FD.w - 2, r[0])); r[2] = Math.max(1, Math.min(FD.w - 2, r[2])); r[1] = Math.max(1, Math.min(FD.h - 2, r[1])); r[3] = Math.max(1, Math.min(FD.h - 2, r[3])); } }
  function fdPreviewSoon(ms) { clearTimeout(FD.timer); FD.timer = setTimeout(fdPreview, ms == null ? 180 : ms); fdDraw(); }
  function fdPreview() {
    const seq = ++FD.seq;
    fetch("api/floor/preview", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ spec: fdSpec() }) })
      .then((r) => r.json()).then((j) => { if (seq !== FD.seq) return; FD.preview = j.ok ? j : null; $("fd-reason").textContent = j.ok ? "" : (j.reason || "cannot build this floor");
        $("fd-engine").textContent = "";
        $("fd-run-btn").disabled = !(j.ok && j.engine === "gen_floor");
        const c = (j.counts || {}); const box = $("fd-counts"); box.textContent = "";
        for (const [k, lab] of [["storage_bays", "storage bays"], ["arms", "picking arms"], ["parking", "parking spots"], ["max_fleet", "largest fleet it supports"]]) { const d = document.createElement("div"); const b = document.createElement("b"); b.textContent = c[k] != null ? fmtN(c[k]) : "-"; const sp = document.createElement("span"); sp.textContent = lab; d.append(b, sp); box.append(d); }
        fdDraw(); }).catch(() => { $("fd-reason").textContent = "the hub did not answer"; });
  }
  const fdc = $("fd-canvas");
  function fdGeom() { const w = fdc.clientWidth || 700; const k = w / FD.w; return { k, h: Math.round(k * FD.h) }; }
  function fdDraw() {
    const { k, h } = fdGeom(); const r = Math.min(2, window.devicePixelRatio || 1); const W = fdc.clientWidth || 700;
    if (fdc.width !== Math.round(W * r) || fdc.height !== Math.round(h * r)) { fdc.width = Math.round(W * r); fdc.height = Math.round(h * r); fdc.style.height = h + "px"; }
    const g = fdc.getContext("2d"); g.setTransform(r, 0, 0, r, 0, 0); g.fillStyle = "#f7f9f8"; g.fillRect(0, 0, W, h);
    const Y = (j) => (FD.h - 1 - j) * k;                // row 0 at the bottom, like every other view
    const pv = FD.preview; const TILE = { "#": "#b8a184", "K": "#9dc8f7", "C": "#00b894", "O": "#7fd8c4", "X": "#0aac23", "M": "#ee7fac", "W": "#8a9794", "H": "#f3e3a6" };
    if (pv && pv.rows && pv.w === FD.w && pv.h === FD.h) pv.rows.forEach((row, j) => { for (let i = 0; i < row.length; i++) { const ch = row[i]; const col = TILE[ch] || (/[<>^vabcd]/.test(ch) ? "#e3e8e6" : null); if (col) { g.fillStyle = col; g.fillRect(i * k + 0.5, Y(j) + 0.5, k - 1, k - 1); } } });
    else { g.fillStyle = "#c3ccc9"; g.fillRect(0, 0, W, k); g.fillRect(0, h - k, W, k); g.fillRect(0, 0, k, h); g.fillRect(W - k, 0, k, h); }
    g.strokeStyle = "rgba(21,33,32,.07)"; g.beginPath(); for (let i = 0; i <= FD.w; i++) { g.moveTo(i * k, 0); g.lineTo(i * k, h); } for (let j = 0; j <= FD.h; j++) { g.moveTo(0, j * k); g.lineTo(W, j * k); } g.stroke();
    const LK = FD_LOOK[FD.look] || FD_LOOK.ecommerce;
    for (const z of FD.zones) { const [x0, y0, x1, y1] = z.rect; const c = LK.col[z.name] || FD_COL[z.name]; const x = x0 * k, y = Y(y1), ww = (x1 - x0 + 1) * k, hh = (y1 - y0 + 1) * k;
      g.fillStyle = "rgba(" + c + ",0.12)"; g.fillRect(x, y, ww, hh); g.strokeStyle = "rgba(" + c + ",0.95)"; g.lineWidth = 2; g.strokeRect(x + 1, y + 1, ww - 2, hh - 2);
      g.fillStyle = "rgba(" + c + ",1)"; g.font = "800 " + Math.max(11, Math.min(18, k * 1.4)) + "px system-ui"; g.textAlign = "left"; { const tx = LK.label[z.name] || z.name, fs = Math.max(14, k * 1.5); g.fillStyle = "rgba(255,255,255,.88)"; g.fillRect(x + 3, y + 3, g.measureText(tx).width + 8, fs + 2); g.fillStyle = "rgba(" + c + ",1)"; g.fillText(tx, x + 7, y + fs); }
      for (const [hx, hy] of [[x, y], [x + ww, y], [x, y + hh], [x + ww, y + hh]]) { g.fillStyle = "#fff"; g.fillRect(hx - 4, hy - 4, 8, 8); } }
    if (pv && pv.rows && pv.w === FD.w && pv.h === FD.h) {
      // the problem shelf the generator puts in the delivery zone (tile M): named, it is the centre of the story
      let mi = null; pv.rows.forEach((row, j) => { for (let i = 0; i < row.length; i++) if (row[i] === "M" && !mi) mi = [i, j]; });
      if (mi) { g.fillStyle = "#c2185b"; g.font = "700 " + Math.max(10, Math.min(13, k * 1.1)) + "px system-ui"; g.textAlign = "right"; g.fillText("PROBLEM SHELF", mi[0] * k - 4, Y(mi[1]) + k * 0.8); g.textAlign = "left"; }
      // the docks (tile X) feed the belt along the outer wall: the assembly line with car stations, or the parcel belt
      const xs = []; pv.rows.forEach((row, j) => { for (let i = 0; i < row.length; i++) if (row[i] === "X") xs.push([i, j]); });
      if (xs.length) { const ys = xs.map((p) => p[1]), j0 = Math.min(...ys) - 2, j1 = Math.max(...ys) + 2, bx = (FD.w - 1) * k;
        g.fillStyle = FD.look === "car_factory" ? "#3b4248" : "#6b7a80"; g.fillRect(bx, Y(j1), k, (j1 - j0 + 1) * k);
        if (FD.look === "car_factory") for (let j = j0 + 1; j <= j1; j += 3) { g.fillStyle = "#f47230"; g.fillRect(bx + k * 0.15, Y(j) + k * 0.1, k * 0.7, k * 1.6); }      // car bodies at their stations
        g.save(); g.translate(bx - 4, Y(j1) + 4); g.rotate(Math.PI / 2); g.textBaseline = "bottom"; g.fillStyle = FD.look === "car_factory" ? "#c2410c" : "#53625f"; g.font = "700 " + Math.max(10, Math.min(13, k * 1.1)) + "px system-ui"; g.textAlign = "left"; g.fillText(LK.belt.toUpperCase(), 0, 0); g.restore(); }
    }
    if (FD.drag && FD.drag.kind === "new") { const [x0, y0, x1, y1] = FD.drag.rect; g.strokeStyle = "#fff"; g.setLineDash([5, 4]); g.strokeRect(Math.min(x0, x1) * k, Y(Math.max(y0, y1)), (Math.abs(x1 - x0) + 1) * k, (Math.abs(y1 - y0) + 1) * k); g.setLineDash([]); }
  }
  function fdCell(ev) { const rc = fdc.getBoundingClientRect(); const { k } = fdGeom(); const i = Math.floor((ev.clientX - rc.left) / k), j = FD.h - 1 - Math.floor((ev.clientY - rc.top) / k); return [Math.max(1, Math.min(FD.w - 2, i)), Math.max(1, Math.min(FD.h - 2, j))]; }
  fdc.addEventListener("pointerdown", (ev) => {
    fdc.setPointerCapture(ev.pointerId); const [i, j] = fdCell(ev);
    const hit = [...FD.zones].reverse().find((z) => i >= z.rect[0] - 1 && i <= z.rect[2] + 1 && j >= z.rect[1] - 1 && j <= z.rect[3] + 1);
    if (FD.tool === "ERASE") { if (hit) { FD.zones = FD.zones.filter((z) => z !== hit); fdPreviewSoon(0); } return; }
    if (hit) { const r = hit.rect; const nearX = Math.abs(i - r[0]) <= 1 ? 0 : Math.abs(i - r[2]) <= 1 ? 2 : -1, nearY = Math.abs(j - r[1]) <= 1 ? 1 : Math.abs(j - r[3]) <= 1 ? 3 : -1;
      FD.drag = nearX >= 0 && nearY >= 0 ? { kind: "resize", z: hit, cx: nearX, cy: nearY } : { kind: "move", z: hit, from: [i, j], orig: r.slice() }; }
    else FD.drag = { kind: "new", rect: [i, j, i, j] };
  });
  fdc.addEventListener("pointermove", (ev) => {
    const d = FD.drag; if (!d) return; const [i, j] = fdCell(ev);
    if (d.kind === "new") d.rect[2] = i, d.rect[3] = j;
    else if (d.kind === "resize") { d.z.rect[d.cx] = i; d.z.rect[d.cy] = j; }
    else { const dx = i - d.from[0], dy = j - d.from[1]; const o = d.orig; const ww = o[2] - o[0], hh = o[3] - o[1];
      const nx = Math.max(1, Math.min(FD.w - 2 - ww, o[0] + dx)), ny = Math.max(1, Math.min(FD.h - 2 - hh, o[1] + dy)); d.z.rect = [nx, ny, nx + ww, ny + hh]; }
    if (d.kind !== "new") { const r = d.z.rect; if (r[0] > r[2]) [r[0], r[2]] = [r[2], r[0]]; if (r[1] > r[3]) [r[1], r[3]] = [r[3], r[1]]; if (d.kind === "resize") { d.cx = r[0] === i ? 0 : 2; d.cy = r[1] === j ? 1 : 3; } }
    fdPreviewSoon(250);
  });
  fdc.addEventListener("pointerup", () => {
    const d = FD.drag; FD.drag = null; if (!d) return; FD.edited = true;
    if (d.kind === "new") { const r = [Math.min(d.rect[0], d.rect[2]), Math.min(d.rect[1], d.rect[3]), Math.max(d.rect[0], d.rect[2]), Math.max(d.rect[1], d.rect[3])];
      if (r[2] - r[0] >= 1 && r[3] - r[1] >= 0) FD.zones.push({ name: FD.tool, rect: r }); }
    fdPreviewSoon(0);
  });
  for (const b of document.querySelectorAll("#fd-tools button[data-z]")) b.addEventListener("click", () => { FD.tool = b.dataset.z; for (const x of document.querySelectorAll("#fd-tools button[data-z]")) x.classList.toggle("sel", x === b); });
  for (const b of document.querySelectorAll("#fd-tools button[data-p]")) b.addEventListener("click", () => fdLoad(b.dataset.p));
  function fdSeg(id, key, num) { for (const b of document.querySelectorAll("#" + id + " button")) b.addEventListener("click", () => { FD[key] = num ? +b.dataset.v : b.dataset.v; for (const x of document.querySelectorAll("#" + id + " button")) x.classList.toggle("sel", x === b); fdPreviewSoon(0); }); }
  fdSeg("fd-depth", "depth", true); fdSeg("fd-aisle", "aisle", true); fdSeg("fd-run", "run", false);
  for (const [id, key, unit] of [["fd-w", "w", " cells"], ["fd-h", "h", " cells"], ["fd-arms", "arms", ""], ["fd-robots", "robots", ""]]) {
    const inp = $(id); const show = () => { $(id + "v").textContent = inp.value + unit + (key === "w" || key === "h" ? " (" + fmtN(inp.value * 0.75, 1) + " m)" : ""); };
    inp.addEventListener("input", () => { FD[key] = +inp.value; show(); if (key === "w" || key === "h") fdClamp(); fdPreviewSoon(); }); show();
  }
  function fdArmsFromMap() {                             // the arms control shows the number of arms running; it is fixed until the launcher can change it
    const n = S.map && S.map.cells ? S.map.cells.length : null; const inp = $("fd-arms"); if (!n) return;
    if (!inp.disabled) { inp.disabled = true; if (!FD.armsPreset) { inp.value = n; FD.arms = n; $("fd-armsv").textContent = String(n); fdPreviewSoon(); } }
  }
  setInterval(fdArmsFromMap, 2000);
  // Run this floor (owner Dec 13): says when that floor already runs, asks before restarting it for everyone, is off while a recorded
  // shift runs (brain lock error / hub refusal), and shows the world's refusal of a scenario
  function fdRunState() {
    const b = $("fd-run-btn"); if (!b) return; const sc = (S.map && S.map.scenario) || "", look = FD.look;
    const same = look === "car_factory" ? /car/.test(sc) : look === "ecommerce" ? /^ecommerce/.test(sc) : look === "dense" ? /dense/.test(sc) : false;
    const lock = S.shiftLock && (!S.shiftLock.until || Date.now() < S.shiftLock.until);
    if (lock) { b.disabled = true; b.textContent = "Floor changes are off"; $("fd-reason").textContent = "A recorded shift is running" + (S.shiftLock.untilTxt ? " until " + S.shiftLock.untilTxt : "") + "; floor changes are off."; return; }
    if (same && !FD.edited) { b.disabled = true; b.textContent = "This floor is running now"; return; }
    if (b.textContent !== "Run this floor") b.textContent = "Run this floor";
  }
  setInterval(fdRunState, 1000);
  setInterval(() => { if (S.pageMode !== "setup" || CAPTURE) return; fetch("api/status").then((r) => r.json()).then((j) => { if (j && "shift_lock" in j) S.shiftLock = j.shift_lock ? { until: 0, untilTxt: (/until (\d\d:\d\d)/.exec(j.shift_lock) || [])[1] } : null; }).catch(() => {}); }, 5000);
  $("fd-run-btn").addEventListener("click", () => {
    if (!confirm("Run this floor?\n\nThis restarts the warehouse for everyone watching and ends the run in progress. The robots drive to parking and the new floor starts.")) return;
    $("fd-run-btn").disabled = true;
    fetch("api/floor/run", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ spec: fdSpec() }) }).then((r) => r.json()).then((j) => {
      if (!j.ok) { const r = j.reason || j.err || "refused"; if (/lock|recorded shift|shift/i.test(r)) S.shiftLock = { until: 0, untilTxt: (/until (\d\d:\d\d)/.exec(r) || [])[1] }; $("fd-reason").textContent = r; $("fd-run-btn").disabled = false; return; }
      toast("Your floor " + j.name + " is starting."); setPageMode("watch");
    }).catch(() => { $("fd-reason").textContent = "the hub did not answer"; $("fd-run-btn").disabled = false; });
  });
  window.addEventListener("resize", () => fdDraw());
  fdLoad("ecommerce"); setTimeout(() => { const sc = S.map && S.map.scenario || ""; if (/car/.test(sc)) fdLoad("car_factory"); else if (/dense/.test(sc)) fdLoad("dense"); }, 4000);   // start from the floor in force
  // ------------------------------------------------------------------ engineer agent panel (contract v1.6; telemetry only)
  let agShown = "", codeFor = null;
  function fmtRate(st) { if (!st) return "-"; const n = st[0] + st[1]; return n ? Math.round(100 * st[1] / n) + "% of " + n : "-"; }
  function renderAgent() {
    const a = S.agent; if (!a) return;
    const any = a.adapts.length || Object.keys(a.jobs).length || a.rollbacks.length || Object.keys(a.versions).length;
    $("ag-empty").hidden = !!any; $("ag-body").hidden = !any; if (!any) return;
    const key = JSON.stringify([a.adapts.length, Object.values(a.jobs).map((j) => [j.gates.length, !!j.deploy]), a.rollbacks.length, a.versions, a.kpick, [...SKOFF.keys()]]);
    if (key === agShown) return; agShown = key;
    const ad = a.adapts[a.adapts.length - 1];
    $("ag-trigger").textContent = ad ? (ad.kind.replace(/_/g, " ") + ": " + ad.exceptions + " of " + ad.picks + " picks failed" + (ad.reason ? " - " + ad.reason : "")) : "";
    $("ag-trigger").hidden = !ad;
    const steps = [];      // [rx, tag-class, tag text, text, skill-to-view]
    const byKind = new Map();                          // one row per product the brain flagged: count + latest numbers
    for (const x of a.adapts) { const r = byKind.get(x.kind) || { n: 0 }; r.n++; r.last = x; byKind.set(x.kind, r); }
    for (const [k, r] of byKind) steps.push([r.last.rx, "adapt", "flagged", k.replace(/_/g, " ") + ": flagged " + r.n + (r.n > 1 ? " times" : " time") + " - latest " + r.last.exceptions + " of " + r.last.picks + " picks failed"]);
    for (const j of Object.values(a.jobs)) {
      if (j.start) steps.push([j.start.rx, "start", "agent start", "Engineer agent started (job " + j.job + ") for " + (j.start.kind || j.start.brief || "?")]);
      for (const g of j.gates) steps.push([g.rx, g.pass ? "pass" : "fail", "try " + g["try"] + (g.pass ? " pass" : " fail"),
        "Gate: " + (g.why || "") + (g.rate_new != null ? " (new " + fmtN(g.rate_new, 2) + " vs current " + fmtN(g.rate_old, 2) + ")" : "")]);
      if (j.deploy) steps.push([j.deploy.rx, "deploy", "deployed", (j.deploy.by === "operator" ? "Operator deployed " : "Deployed ") + j.deploy.skill + " (" + j.deploy.lines + " lines, sha " + String(j.deploy.sha256 || "").slice(0, 12) + ")" + (j.deploy.note ? " - " + j.deploy.note : ""), j.deploy]);
    }
    for (const r of a.rollbacks) steps.push([r.rx, "rollback", "rollback", "Fence tripped: rolled back to " + r.skill + "_v" + r.version + " - " + (r.why || "")]);
    steps.sort((x, y) => (x[0] || 0) - (y[0] || 0));
    const ol = $("ag-steps"); ol.textContent = "";
    for (const [rx, cls, tag, txt, dep] of steps) {
      const li = document.createElement("li"); const t = document.createElement("span"); t.className = "tag " + cls; t.textContent = tag;
      const d = document.createElement("span"); d.textContent = (S.t0rx && rx ? fmtT((rx - S.t0rx) / 1e9) + "  " : "") + txt;
      if (dep) { const b = document.createElement("button"); b.type = "button"; b.textContent = " view code"; b.addEventListener("click", () => showCode(dep)); d.append(b); }
      li.append(t, d); ol.append(li);
    }
    // per product: the program in use (brain skill) and, from cell pick, what each program actually did
    const tb = $("ag-kinds"); tb.textContent = "";
    const kp = a.kpick || {};
    const kinds = [...new Set([...Object.keys(a.versions), ...Object.keys(kp).filter((k) => Object.keys(kp[k]).some((s2) => s2 !== "builtin"))])];
    const cellTxt = (c) => c && c[3] ? c[0] + " of " + c[3] + " finished · " + c[1] + " to problem shelf · " + fmtN(c[2] / c[3], 1) + " tries per line" : "-";
    for (const k of kinds) {
      const v = a.versions[k]; const cur = v ? v.skill : "builtin"; const per = kp[k] || {};
      // every agent-written program that actually picked this product, each with its own numbers
      const named = Object.keys(per).filter((s2) => s2 !== "builtin" && per[s2][3]);
      const tr = document.createElement("tr");
      const offOn = [...SKOFF.values()].filter((o) => o.skill === cur).map((o) => o.cell + 1);
      for (const c of [k.replace(/_/g, " "), cur + (v && (v.after_rollback || v.rollback) ? " (after rollback)" : "") + (offOn.length ? " · switched off on arm " + offOn.join(", ") + " (built-in there)" : ""), cellTxt(per.builtin), named.length ? named.map((n) => n + ": " + cellTxt(per[n])).join(" | ") : "-"]) { const td = document.createElement("td"); td.textContent = c; tr.append(td); }
      tb.append(tr);
    }
    const lastDep = Object.values(a.jobs).map((j) => j.deploy).filter(Boolean).pop();
    if (lastDep && !codeFor) showCode(lastDep);
    else if (!lastDep && !codeFor) {                 // no agent deploy line in this log: show the agent-written program that picked last
      const used = Object.values(a.kpick || {}).flatMap((per) => Object.keys(per).filter((n) => n !== "builtin" && per[n][3]));
      if (used.length) showCode({ skill: used[used.length - 1] });
    }
  }
  function showCode(dep) {
    codeFor = dep.skill; $("ag-code-title").textContent = dep.skill + ".c - as deployed";
    $("ag-code").textContent = "loading...";
    fetch("api/skill?name=" + encodeURIComponent(dep.skill + ".c")).then((r) => r.ok ? r.text().then((t) => [t, r.headers.get("X-Skill-Sha256")]) : Promise.reject(r.status))
      .then(([t, sha]) => { $("ag-code").textContent = t;
        $("ag-code-sha").textContent = !dep.sha256 || sha === dep.sha256 ? "" : "Changed since deployed"; })
      .catch(() => { $("ag-code").textContent = ""; $("ag-code-sha").textContent = ""; });
  }

  // ------------------------------------------------------------------ setup panel (contract v1.3)
  const SPEC_UI = [
    ["robots", "Robots", 4, 200, 1, ""], ["robot_speed", "Robot speed", 0.5, 3.0, 0.1, " m/s"],
    ["robot_accel", "Robot accel", 0.3, 2.0, 0.1, " m/s²"], ["arm_speed", "Arm speed", 0.5, 2.5, 0.1, " m/s"],
    ["stop_radius", "Stop radius", 1.0, 3.0, 0.1, " m"], ["orders_per_min", "Orders / min", 0, 600, 5, ""],
    ["help_timeout", "Help timeout", 5, 60, 1, " s"], ["cells", "Picking cells", 1, 8, 1, ""]];
  const D = { name: "ecommerce", robots: 53, seed: 1, specs: {}, grasp: "rule", dirty: false };
  const slEls = {};
  (function buildSpecs() {
    const box = $("specs");
    for (const [k, label, lo, hi, step, unit] of SPEC_UI) {
      const row = document.createElement("label"); row.className = "sl";
      const l = document.createElement("span"); l.className = "sl-l"; l.textContent = label;
      const inp = document.createElement("input"); inp.type = "range"; inp.min = lo; inp.max = hi; inp.step = step;
      const v = document.createElement("span"); v.className = "sl-v";
      row.append(l, inp, v); box.append(row);
      inp.addEventListener("input", () => { D.dirty = true; if (k === "robots") D.robots = +inp.value; else D.specs[k] = +inp.value; renderSetup(); });
      slEls[k] = { inp, v, unit, step };
    }
    for (const b of $("scn-pick").querySelectorAll(".scn")) b.addEventListener("click", () => { D.name = b.dataset.scn; D.dirty = true; renderSetup(); });
    for (const b of $("grasp").querySelectorAll("button")) b.addEventListener("click", () => { D.grasp = b.dataset.g; D.dirty = true; renderSetup(); });
    for (const b of $("assist").querySelectorAll("button")) b.addEventListener("click", () => { D.assist = b.dataset.a === "on"; D.dirty = true; renderSetup(); });
    $("seed-new").addEventListener("click", () => { D.seed = Math.floor(Math.random() * 2147483647); D.dirty = true; renderSetup(); });
    $("apply").addEventListener("click", () => {
      const specs = {}; for (const [k] of SPEC_UI) if (k !== "robots" && D.specs[k] != null) specs[k] = D.specs[k];
      specs.grasp = D.grasp; specs.human_assist = !!D.assist;
      cmd({ cmd: "scenario", name: D.name, robots: D.robots, seed: D.seed, specs }, "Restarting the floor. A new run starts now.");
      D.dirty = false;
    });
  })();
  function inForce() { const m = S.map || {}; return { name: m.scenario, robots: m.robots, seed: m.seed, specs: m.specs || {} }; }
  function fmtSpec(k, v) { const e = slEls[k]; if (v == null) return "-"; return (e.step < 1 ? Number(v).toFixed(1) : String(Math.round(v))) + e.unit; }
  function renderSetup() {
    const f = inForce();
    if (!D.dirty && S.map) { D.name = f.name || D.name; D.robots = f.robots || D.robots; D.seed = f.seed != null ? f.seed : D.seed;
      D.specs = Object.assign({}, f.specs); D.grasp = f.specs.grasp || D.grasp; D.assist = !!f.specs.human_assist; }
    for (const b of $("scn-pick").querySelectorAll(".scn")) { b.classList.toggle("sel", b.dataset.scn === D.name); b.classList.toggle("inforce", b.dataset.scn === f.name); }
    for (const b of $("grasp").querySelectorAll("button")) b.classList.toggle("sel", b.dataset.g === D.grasp);
    for (const b of $("assist").querySelectorAll("button")) b.classList.toggle("sel", (b.dataset.a === "on") === !!D.assist);
    const on = !!f.specs.human_assist;
    $("auto").textContent = on ? "Human assist is ON for this run: a robot that cannot pick asks a visitor before parking the tote as an exception."
      : "Fully automated: no people take part in this run unless a visitor turns on human assist or walks a person onto the floor.";
    for (const [k] of SPEC_UI) {
      const e = slEls[k]; const want = k === "robots" ? D.robots : D.specs[k]; const now = k === "robots" ? f.robots : f.specs[k];
      if (want != null && document.activeElement !== e.inp) e.inp.value = want;
      const html = fmtSpec(k, want != null ? want : now);
      const diff = now != null && want != null && Math.abs(now - want) > 1e-9;
      e.v.textContent = html; const sm = document.createElement("small"); sm.className = diff ? "diff" : "";
      sm.textContent = now == null ? "in force: -" : "in force " + fmtSpec(k, now); e.v.append(sm);
    }
    $("seed-v").textContent = "seed " + D.seed + (f.seed != null && f.seed !== D.seed ? " (in force " + f.seed + ")" : "");
    const names = { ecommerce: "Online store", car_factory: "Car factory", dense: "Dense storage" };
    $("scn-now").textContent = f.name ? "in force: " + (names[f.name] || f.name) : "";
    const fx = (S.map && S.map.fixed) || null; const box = $("fixed"); box.textContent = "";
    const chips = fx ? Object.entries(fx).filter(([k]) => k !== "cells").map(([k, v]) => k.replace(/_/g, " ") + " " + v)
      : [];
    for (const c of chips) { const sp = document.createElement("span"); sp.textContent = c + " · fixed"; box.append(sp); }
    syncApply();
  }
  function syncApply() {
    const b = $("apply"); const live = S.mode === "live"; const w = S.scnWait || 0;
    b.disabled = !live || w > 0;
    const t = !live ? "Setup works on the live system" : w > 0 ? "Next floor change in " + w + " s" : "Restart the floor with these settings";
    if (b.textContent !== t) b.textContent = t;
  }

  // ------------------------------------------------------------------ feed connections
  function setMode(m) { S.mode = m; const el = $("mode"); el.className = "pill mode is-" + m; el.textContent = { live: "LIVE", replay: "REPLAY", idle: "LIVE - no telemetry", connecting: "connecting", offline: "offline" }[m] || m; syncControls(); }
  function close() { if (es) { es.close(); es = null; } }
  function notice(t) { const n = $("notice"); n.hidden = !t; n.textContent = t || ""; }

  function goLive() {
    close(); reset(); S.replay = null; setMode("connecting");
    $("scrub").disabled = true; $("play").disabled = true; $("rtime").textContent = "live";
    es = new EventSource("api/stream");
    es.addEventListener("snap", (e) => { const s = JSON.parse(e.data); reset(); S.run = s.run; S.t0rx = s.run_t0 || s.rx || s.now; apply(s, true); setMode("live"); S.lastRxChangeWall = vnow(); });
    es.addEventListener("full", (e) => {           // the live view is at its bandwidth cap: watch the same run a few minutes behind
      const f = JSON.parse(e.data); close();
      notice("Live view full; showing the recording");
      $("runs").value = f.run; goReplay(f.run, -300);
    });
    es.addEventListener("b", (e) => apply(JSON.parse(e.data), false));
    es.addEventListener("stats", (e) => { const d = JSON.parse(e.data); if (!d.heat && STATSD) { d.heat = STATSD.heat; d.heat_wait = STATSD.heat_wait; d.w = STATSD.w; d.h = STATSD.h; d.grid = STATSD.grid; } STATSD = d; window.__VERRA_STATS = d; });
    es.addEventListener("f", (e) => { const d = JSON.parse(e.data); S.traces.set(d.focus, d.traces || []); if (d.route && d.focus[0] === "r") S.routes.set(+d.focus.slice(1), d.route); });
    es.addEventListener("w", (e) => { const x = JSON.parse(e.data); S.watch.set(x.robot != null ? "r" + x.robot : "c" + x.cell, x); S.watchDropped = null; });
    es.addEventListener("wd", (e) => { S.watchDropped = JSON.parse(e.data).focus; });
    es.onerror = () => { if (S.mode === "live") setMode("connecting"); };
  }

  function goReplay(run, t) {
    close(); reset();
    const speed = $("speed").value;
    S.replay = S.replay && S.replay.run === run ? S.replay : { run, t: 0, dur: 0, playing: true };
    S.replay.playing = true; S.run = run; setMode("replay");
    $("scrub").disabled = false; $("play").disabled = false; $("play").textContent = "Pause";
    es = new EventSource("api/replay?run=" + encodeURIComponent(run) + "&t=" + (t || 0).toFixed(1) + "&speed=" + encodeURIComponent(speed));
    es.addEventListener("info", (e) => { const i = JSON.parse(e.data); S.replay.dur = i.dur_s; S.t0rx = i.t0; });
    es.addEventListener("snap", (e) => { const s = JSON.parse(e.data); reset(); apply(s, true); });
    es.addEventListener("b", (e) => apply(JSON.parse(e.data), false));
    es.addEventListener("end", () => { close(); S.replay.playing = false; $("play").textContent = "Play"; });
    es.addEventListener("stats", (e) => { const d = JSON.parse(e.data); if (!d.heat && STATSD) { d.heat = STATSD.heat; d.heat_wait = STATSD.heat_wait; d.w = STATSD.w; d.h = STATSD.h; d.grid = STATSD.grid; } STATSD = d; window.__VERRA_STATS = d; });
    es.addEventListener("full", () => { close(); S.replay.playing = false; $("play").textContent = "Play"; setMode("offline");
      notice("Too busy now; try again later"); });
    es.onerror = () => { close(); };
  }

  function loadRuns(autoReplayIfIdle) {
    return fetch("api/runs").then((r) => r.json()).then((j) => {
      const sel = $("runs"); const cur = sel.value; sel.textContent = "";
      const o0 = document.createElement("option"); o0.value = ""; o0.textContent = "Recorded runs..."; sel.append(o0);
      for (const r of j.runs) {
        if (!INTERNAL && (/stress|linux/i.test(r.run) || r.target === "linux" || (Array.isArray(r.targets) && r.targets.includes("linux")))) continue;   // organisers' rule: no other OS on the visitor page
        const o = document.createElement("option"); o.value = r.run;
        const SHORT = { "qnx-qemu": "QNX emulator", "qnx-kvm": "QNX virtual machine", "qnx-pi4": "QNX on Raspberry Pi 4", "qnx-pi5": "QNX on Raspberry Pi 5", "linux": INTERNAL ? "Linux" : "development build" };
        const tg = Array.isArray(r.targets) && r.targets.length > 1 ? r.targets.map((x) => SHORT[x] || x).join(", then ") : r.target ? (TARGETS[r.target] || r.target) : "";
        o.textContent = r.run + (r.live ? " (recording now)" : "") + (tg ? " - " + tg : "");
        sel.append(o);
      }
      if (cur) sel.value = cur;
      return j;
    }).catch(() => null);
  }

  $("go-live").addEventListener("click", () => { notice(""); goLive(); });
  $("runs").addEventListener("change", (e) => { if (e.target.value) goReplay(e.target.value, 0); });
  $("speed").addEventListener("change", () => { if (S.replay && S.replay.playing) goReplay(S.replay.run, S.replay.t); });
  $("play").addEventListener("click", () => {
    if (!S.replay) return;
    if (S.replay.playing) { close(); S.replay.playing = false; $("play").textContent = "Play"; }
    else goReplay(S.replay.run, S.replay.t >= S.replay.dur - 0.5 ? 0 : S.replay.t);
  });
  const scrub = $("scrub"); let scrubbing = false;
  scrub.addEventListener("input", () => { scrubbing = true; if (S.replay) $("rtime").textContent = fmtT(scrub.value / 1000 * S.replay.dur) + " / " + fmtT(S.replay.dur); });
  scrub.addEventListener("change", () => { scrubbing = false; if (S.replay) goReplay(S.replay.run, scrub.value / 1000 * S.replay.dur); });

  // ------------------------------------------------------------------ frame loop
  function frame() {
    const wall = vnow();
    if (S.map) { drawFloor(wall); drawCells(wall); }
    drawHelp(wall);
    if (S.mode === "live" || S.mode === "idle") {
      const age = (wall - S.lastRxChangeWall) / 1000;
      $("age").textContent = S.rx ? (age < 1.5 ? "telemetry live" : "last telemetry " + age.toFixed(0) + " s ago") : "no telemetry yet";
      if (S.mode === "live" && age > 5) setMode("idle"); else if (S.mode === "idle" && age < 1.5) setMode("live");
    } else if (S.replay) {
      $("age").textContent = "replaying " + S.replay.run;
      if (!scrubbing && S.replay.dur) { scrub.value = Math.round(1000 * Math.min(1, S.replay.t / S.replay.dur)); $("rtime").textContent = fmtT(S.replay.t) + " / " + fmtT(S.replay.dur); }
    }
    if (S.sel != null && frame.n++ % 15 === 0) updateSel();
    if (S.focus && (CAPTURE || frame.n % 6 === 0)) renderFocus(false);   // capture: every frame (one frame may be a second of run time)
    if (SIMPLE()) { followTick(wall); renderStory(wall); renderShopList(); }
    if (document.body.classList.contains("pm-analyze") && frame.n % 30 === 0) renderPlots(false);
    if (document.body.classList.contains("pm-brain") && frame.n % 30 === 0 && plotsBuilt && STATSD) { logPlace(); renderOne("late"); }
    syncControlsLite();
    if (toast.until && wall > toast.until) { toast.until = 0; for (const id of ["toast", "w-toast"]) if ($(id)) $(id).textContent = ""; }
    if (CAPTURE) drawCursor(wall); else requestAnimationFrame(frame);
  }
  frame.n = 0;
  let lastPerson = null;
  function syncControlsLite() { const p = !!S.person; if (p !== lastPerson) { lastPerson = p; syncControls(); } }
  window.addEventListener("resize", () => { staticLayer = null; });
  const QP = new URLSearchParams(location.search);
  // Watch layout 2 (Fable Dec 13, professional): the 3D floor as the hero over the full width, one quiet strip of key numbers
  // above it, the fetch/pick/ship legend compact on the floor, camera choice as one select, all actions in one toolbar row.
  // QNX is named once (the header pill), the simulated world once (the strip). Same element ids: nothing else changes.
  const LAY2 = QP.get("layout") !== "1" && !CAPTURE || QP.get("layout") === "2";        // default (Fable approved Dec 13); capture keeps the old page unless &layout=2
  if (LAY2) { document.body.classList.add("lay2");
    const card = document.querySelector(".floor-card"), wrap = card.querySelector(".floor-wrap"), rail = document.querySelector(".watch-rail");
    const ks = document.createElement("div"); ks.className = "kstrip"; ks.id = "kstrip";
    for (const n of rail.querySelectorAll(".rail-num")) ks.append(n);
    const q = document.createElement("div"); q.className = "kq"; q.append($("r-qnx")); ks.append(q);
    const tr = $("truth"); tr.textContent = truthText(); tr.className = "ksim"; const tt = document.createElement("span"); tt.id = "truth-target"; tt.hidden = true; tr.append(tt); ks.append(tr);
    card.insertBefore(ks, card.querySelector(".card-head").nextSibling);
    const st = rail.querySelector(".steps"); st.classList.add("steps-mini"); wrap.append(st);
    const hc = $("help-card"); if (hc) wrap.append(hc);
    const row = card.querySelector(".presets-row"); const lab = document.createElement("label"); lab.className = "camsel"; lab.textContent = "Camera ";
    const sel = document.createElement("select"); sel.id = "cam-sel"; sel.addEventListener("change", () => presetGo(sel.value)); lab.append(sel); row.insertBefore(lab, row.firstChild);
    row.append(document.querySelector(".watch-actions"));
    rail.hidden = true;
    // "Stop a robot" is a demo of QNX catching a dead process, not an emergency stop: plain words, neutral style
    const wk = $("w-kill"); wk.classList.remove("danger"); wk.textContent = "Stop a robot in traffic"; wk.title = "QNX notices the process died and restarts it; the robot stands still meanwhile";
    const sep = document.createElement("span"); sep.className = "act-sep"; $("w-start").before(sep);
    // operator furniture (live / recorded runs / pause / speed) folds into the header pill: click it to open; the timeline shows only for a recording
    const mp = $("mode"); mp.classList.add("lv-toggle"); mp.title = "Live or a recorded run"; mp.setAttribute("role", "button"); mp.tabIndex = 0;
    const tog = () => document.body.classList.toggle("rb-open"); mp.addEventListener("click", tog); mp.addEventListener("keydown", (e) => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); tog(); } });
    setInterval(() => document.body.classList.toggle("is-replay", S.mode === "replay"), 500);
    // the status pill on the floor always says what the floor is doing now (when the story is not following one order)
    setInterval(() => { if (FO.order != null && (DIR.on || FO.mine)) return; const el = $("story-caption"); const txt = floorNow(); if (el.textContent !== txt) el.textContent = txt; }, 1000);
    // layout 3 (owner Dec 13: "how many buttons ... the visual of robots is constrained"): the floor fills the window; on it, only
    // the live caption (top left), one "View" menu (top right), the key numbers (bottom left) and one "Try it" menu (bottom right)
    if (QP.get("layout") !== "2") { document.body.classList.add("lay3");
      const hud = document.createElement("div"); hud.className = "hud-nums"; hud.append(ks); const sub = document.createElement("div"); sub.className = "hud-sub"; sub.append(ks.querySelector("#r-qnx"), ks.querySelector("#truth")); hud.append(sub); wrap.append(hud);
      const menu = (cls, label, items) => { const box = document.createElement("div"); box.className = "hud-menu " + cls; const b = document.createElement("button"); b.type = "button"; b.className = "hud-btn"; b.textContent = label;
        const pnl = document.createElement("div"); pnl.className = "hud-panel"; for (const it of items) if (it) pnl.append(it);
        b.addEventListener("click", (e) => { e.stopPropagation(); const open = !box.classList.contains("open"); for (const m of document.querySelectorAll(".hud-menu.open")) m.classList.remove("open"); box.classList.toggle("open", open); });
        pnl.addEventListener("click", (e) => { if (e.target.tagName === "BUTTON" && !e.target.closest(".seg")) box.classList.remove("open"); });
        box.append(b, pnl); wrap.append(box); return box; };
      document.addEventListener("click", (e) => { if (!e.target.closest(".hud-menu")) for (const m of document.querySelectorAll(".hud-menu.open")) m.classList.remove("open"); });
      const vrow = (t, el) => { const d = document.createElement("div"); d.className = "hud-row"; const s2 = document.createElement("span"); s2.textContent = t; d.append(s2, el); return d; };
      const glq = document.querySelector(".glq select"); const home = $("gl-home");
      menu("hud-view", "View", [vrow("Floor", $("view")), vrow("Camera", sel), vrow("Director", $("director")), glq ? vrow("Picture", glq) : null, home ? vrow("Whole floor", home) : null]);
      const acts = document.querySelector(".watch-actions"); menu("hud-try", "Send command", [acts]);   /* owner Dec 14: "instead of Try it. Send command" */
      for (const id of ["gl-fps", "gl-qfps"]) { const e2 = $(id); if (e2 && !INTERNAL) e2.hidden = true; }
    } }
  const SHIFT_PUBLIC = false;                         // no shift is being recorded (owner Dec 13): the shift chip stays off the visitor page
  setInterval(() => { if (!LAY2 || CAPTURE || !SHIFT_PUBLIC) { const e2 = $("k-shift"); if (e2) e2.remove(); return; } const ks = $("kstrip"); if (!ks) return; let el = $("k-shift");
    const st = S.brainStartRx || S.t0rx, sec = st && S.rx ? (S.rx - st) / 1e9 : 0;
    if (S.mode !== "live" || sec < 600) { if (el) el.remove(); return; }
    if (!el) { el = document.createElement("div"); el.id = "k-shift"; el.className = "rail-num kshift"; ks.insertBefore(el, ks.querySelector(".kq")); }
    const mins = 6 * 60 + Math.floor(sec / 60), hour = Math.min(8, Math.floor(sec / 3600) + 1);     // the film's shift: starts 06:00, 8 hours (Fable)
    const txt = "Shift · " + String(Math.floor(mins / 60) % 24).padStart(2, "0") + ":" + String(mins % 60).padStart(2, "0") + " · hour " + hour + " of 8";
    if (el.textContent !== txt) el.textContent = txt; }, 5000);
  function floorNow() {                 // "47 orders in work · 8 arms picking · 31 robots moving", all from telemetry
    const ow = [...ORD.values()].filter((o) => o.state === "new" || o.state === "done").length, now = S.rx || 0;
    let arms = 0; for (const t of (S.pickAt || new Map()).values()) if (now - t < 20e9) arms++;
    let mv = 0; for (const r of S.robots.values()) if (r.st === 1 || r.st === 2) mv++;
    if (!ow && !arms && !mv) return S.map ? "Waiting for the next order" : "Waiting for the floor";
    return [ow ? ow + (ow === 1 ? " order" : " orders") + " in work" : "", arms ? arms + (arms === 1 ? " arm" : " arms") + " picking" : "", mv ? mv + (mv === 1 ? " robot" : " robots") + " driving" : ""].filter(Boolean).join(" · ");
  }
  const WAIT_TXT = "Starting the warehouse";
  { const v = QP.get("view"); S.view = ["2d", "iso", "3d"].includes(v) ? v : "3d"; }   // owner Dec 14: Watch opens in 3D, always
  let gl3d = null, gl3dLoading = false, slowSecs = 0, statN = 0, overlapSaid = false, lastAttach = null; let drawCursor = () => {};
  const api3d = {
    noGuard: () => noGuard(),
    S, ARM, STATE_COL, CM, kindNum, zonesOf, simple: () => SIMPLE(), vnow, autoCam: () => DIR.on, capture: CAPTURE, cinema: CINEMA, v2: V2MODELS, pip: QP.get("pip") === "1", look: QP.get("look") || "film",
    quality: QP.get("quality") || (CAPTURE ? "high" : localStorage.getItem("verra.quality") || "auto"),
    onQuality(q) { const sel = $("gl-q"); if (!sel) return; sel.value = q.want; const o = sel.querySelector('option[value="auto"]'); if (o) o.textContent = "Auto (" + q.level + ")";
      setTxt("gl-qfps", q.fps ? Math.round(q.fps) + " fps" + (q.fps < 30 && q.level === "low" ? " - slow machine" : "") : ""); }, itemColor: (k) => skuColor(k),
    debugGeom: QP.get("debug") === "geom",
    geomBad(rec) { console.warn("Verra geom: drawn tip not over the tote", rec);
      fetch("api/client_stat", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ renderer: "GEOM " + JSON.stringify(rec).slice(0, 110), fps: 0, view: "geom" }) }).catch(() => {}); },
    select(id) { S.sel = id; updateSel(); setFocus(id != null ? "r" : null, id); },
    focusCell(id) { S.sel = null; updateSel(); setFocus("c", id); },
    focusTote(id) { openTote(id); },
    toteFocus() { return TC.id; },
    procTag: (id) => procTag(id),
    killRoutes() { const K = S.kill; if (!K) return null; const out = [];        // re-planned routes around the robot that went down (killShot)
      for (const [id, r] of S.routes) { if (id === K.robot || !r || !r.path || r.rx < K.rx || r.rx > K.rx + (K.win || 30) * 1e9) continue;
        if ((r.detour && r.around === K.robot) || r.path.some((p) => Math.hypot(p[0] - K.x, p[1] - K.y) < (K.near || 4))) out.push({ robot: id, rx: r.rx, path: r.path, detour: !!(r.detour && (r.around == null || r.around === K.robot)) }); }
      return out.sort((a, b) => a.robot - b.robot); },
    route() { if (S.focus && S.focus.k === "r") return S.routes.get(S.focus.id); return SIMPLE() && FO.robot != null ? S.routes.get(FO.robot) : null; },
    skuName,
    overlap(what, ex) { if (!overlapSaid) { overlapSaid = true; console.warn("Verra: " + what, ex); } },
    pipCell() {                                        // which arm the corner close-up shows (WATCH): the followed order's arm, else the latest pick
      if (!SIMPLE()) return null;
      if (FO.pip != null && vnow() < FO.pipUntil) return FO.pip;
      if (lastAttach && vnow() - lastAttach.t < 12000) return lastAttach.cell;
      return null;
    },
    focusInset() { const fc2 = $("focus-card"); if (!fc2 || fc2.hidden || !S.focus) return 0; const w = $("gl-wrap").getBoundingClientRect(), r = fc2.getBoundingClientRect();   // px of the 3D view the focus panel covers
      return r.left < w.right && r.right > w.left && r.width > 0 ? Math.max(0, w.right - r.left) : 0; },
    shapeOf(kind) { return shapeOfKind(kind); },
    toolRack(cell) { return S.toolRack && S.toolRack.get(cell) || null; },      // cell tool "rack":[x,y,z] (contract v2.1/v2.2)
    toolOf(cell) { return S.tool.get(cell) || "suction"; },   // drawing only: the film's arm carries the cup unless fingers are reported
    onStat(st) {                                       // automatic fallback to the canvas view when the frame rate is poor
      $("gl-fps").textContent = st.fps + " fps";
      statN = (statN || 0) + 1;
      if (statN === 6 && S.mode !== "offline") {       // once per page: renderer + fps bucket so real visitors tell us the hardware rate
        fetch("api/client_stat", { method: "POST", headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ renderer: st.gpu, fps: st.fps, robots: st.robots, view: "3d", mobile: window.innerWidth < 640 }) }).catch(() => {});
      }
      if (statN === 36 && S.mode !== "offline" && !CAPTURE) {      // once: 30 s of real frame times (rAF gaps) and long tasks, no identity
        const g = FT.gaps.slice().sort((x, y) => x - y), q = (p) => g.length ? Math.round(g[Math.min(g.length - 1, Math.floor(p * g.length))] * 10) / 10 : null;
        fetch("api/client_stat", { method: "POST", headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ renderer: st.gpu, fps: st.fps, robots: st.robots, view: "3d", mobile: window.innerWidth < 640, ft_n: g.length, ft_p50: q(0.5), ft_p95: q(0.95), ft_p99: q(0.99),
            ft_max: g.length ? Math.round(g[g.length - 1]) : null, ft_over33: g.filter((x) => x > 33.4).length, long_n: FT.longN, long_ms: Math.round(FT.longMs) }) }).catch(() => {});
      }
      if (QP.get("nofallback") || CAPTURE) return;
      slowSecs = st.fps < 20 ? slowSecs + 1 : 0;
      if (slowSecs >= 4) slowSecs = 0;     // owner Dec 14: stay in 3D when slow (the picture quality setting lowers itself instead)
    },
  };
  function stop3d() { if (gl3d) { gl3d.stop(); gl3d = null; } }
  function start3d() {
    if (gl3d || gl3dLoading) return;
    const probe = document.createElement("canvas");
    if (!(probe.getContext("webgl2") || probe.getContext("webgl"))) { toast("Switched to the lighter view"); S.view = "iso"; syncView(); return; }
    gl3dLoading = true; $("floor-empty").hidden = false; $("floor-empty").textContent = "Loading the 3D view...";
    // a busy server can drop a fetch: retry the module (a failed module import is cached by URL, so retries use a new one)
    const imp = (n) => import("./view3d.js" + (n ? "?r=" + n : "")).catch((e) => n < 4 ? new Promise((r) => setTimeout(r, 800 * (n + 1))).then(() => imp(n + 1)) : Promise.reject(e));
    imp(0).then((mod) => mod.start($("gl-wrap"), api3d)).then((v) => {
      gl3dLoading = false; $("floor-empty").hidden = !!S.map; $("floor-empty").textContent = WAIT_TXT;
      if (!v.ok || S.view !== "3d") { if (v.ok) v.stop(); if (!v.ok) { toast("Switched to the lighter view"); S.view = "iso"; syncView(); } return; }
      gl3d = v; window.VERRA3D_VIEW = v;
      if (QP.get("focus")) startFocusParam();
    }).catch((e) => { gl3dLoading = false; toast("Switched to the lighter view"); S.view = "iso"; syncView(); console.error(e); });
  }
  function syncView() { for (const b of document.querySelectorAll("#view button")) b.classList.toggle("sel", b.dataset.v === S.view); staticLayer = null; ISO.layer = null; fc.width = 0;
    $("iso-tools").hidden = S.view !== "iso"; $("gl-tools").hidden = S.view !== "3d"; fc.hidden = S.view === "3d"; $("gl-wrap").hidden = S.view !== "3d";
    if (S.view === "3d") start3d(); else stop3d(); }
  $("gl-q").addEventListener("change", (e) => { localStorage.setItem("verra.quality", e.target.value); if (gl3d && gl3d.setQuality) gl3d.setQuality(e.target.value); });
  $("gl-home").addEventListener("click", () => { if (gl3d) gl3d.home(); S.sel = null; updateSel(); });
  // camera presets: Floor / Cell N / Outbound / Exceptions. 3D flies; 2.5D zooms; 2D switches to 2.5D to zoom.
  // ?focus=cell0 | outbound | exceptions | robot7 : open already framed there, Director off (for recording one arm)
  function startFocusParam() {
    const f = QP.get("focus"); DIR.on = false; $("director").classList.remove("sel"); $("director").textContent = "Director: off";
    const go = () => { if (!S.map) return setTimeout(go, 500);
      if (/^robot\d+$/.test(f)) { const id = +f.slice(5); S.sel = id; updateSel(); if (gl3d) gl3d.followRobot(null, id); setFocus("r", id); }
      else { presetGo(f); if (/^cell\d+$/.test(f)) setFocus("c", +f.slice(4)); } };
    setTimeout(go, 300);
  }
  function presetGo(p) {
    const m = S.map; if (!m) return;
    DIR.lastUser = vnow() + 50000;          // a chosen view holds for a minute before any automatic camera moves again
    if (p === "floor") { if (gl3d) gl3d.home(); else if (S.view === "iso") isoSet(ISO.rot, 1, 0, 0); return; }
    let pt = null, dist = 6;
    if (p.startsWith("cell")) { const cl = (m.cells || []).find((c) => "cell" + c.id === p); if (cl) pt = cl.base; dist = 4.5;
      if (cl && S.view === "3d" && gl3d && gl3d.flyArm && gl3d.flyArm(cl.id)) return; }
    if (p === "outbound") pt = m.outbound; if (p === "exceptions") pt = m.manual;
    if (!pt) return;
    if (S.view === "2d") { S.view = "iso"; syncView(); }
    if (S.view === "3d") { if (gl3d) gl3d.fly(pt[0], pt[1], dist); return; }
    isoFocus(pt[0], pt[1], 3);
  }
  function isoFocus(x, y, zoom) {
    isoSet(ISO.rot, zoom, 0, 0); if (!S.map) return; sizeIso();
    const q = IP(x, y, 0.5); const w = fc.clientWidth, h = parseFloat(fc.style.height) || fc.clientHeight;
    isoSet(ISO.rot, zoom, w / 2 - q[0], h / 2 - q[1]);
  }
  function renderPresets() {
    const box = $("presets"); const cells = (S.map && S.map.cells) || [];
    const want = ["floor", ...cells.map((c) => "cell" + c.id), "outbound", "exceptions"].join(",");
    if (box.dataset.k === want) return; box.dataset.k = want; box.textContent = "";
    const camSel = $("cam-sel"); if (camSel) { camSel.textContent = ""; for (const p of want.split(",")) camSel.append(new Option(p === "floor" ? "Whole floor" : p === "outbound" ? "Shipping" : p === "exceptions" ? "Problem shelf" : "Picking arm " + (+p.slice(4) + 1), p)); }
    for (const p of want.split(",")) { const b = document.createElement("button"); b.type = "button"; b.dataset.p = p;
      b.textContent = p === "floor" ? "Whole floor" : p === "outbound" ? "Shipping" : p === "exceptions" ? "Problem shelf" : "Picking arm " + (+p.slice(4) + 1);
      b.addEventListener("click", () => presetGo(p)); box.append(b); }
  }
  function isoSet(rot, zoom, px, py) { ISO.rot = ((rot % 4) + 4) % 4; ISO.zoom = Math.max(1, Math.min(4, zoom)); const lim = (ISO.zoom - 1) * (fc.clientWidth || 600) / 2;
    ISO.panX = ISO.zoom === 1 ? 0 : Math.max(-lim, Math.min(lim, px)); ISO.panY = ISO.zoom === 1 ? 0 : Math.max(-lim, Math.min(lim, py)); }
  $("rot-l").addEventListener("click", () => isoSet(ISO.rot + 1, ISO.zoom, ISO.panX, ISO.panY));
  $("rot-r").addEventListener("click", () => isoSet(ISO.rot - 1, ISO.zoom, ISO.panX, ISO.panY));
  $("zoom-in").addEventListener("click", () => isoSet(ISO.rot, ISO.zoom * 1.4, ISO.panX * 1.4, ISO.panY * 1.4));
  $("zoom-out").addEventListener("click", () => isoSet(ISO.rot, ISO.zoom / 1.4, ISO.panX / 1.4, ISO.panY / 1.4));
  fc.addEventListener("wheel", (e) => {                 // trackpad pinch and ctrl+wheel zoom; plain wheel scrolls the page
    if (S.view !== "iso" || !e.ctrlKey) return; e.preventDefault();
    const f = Math.exp(-e.deltaY * 0.01); isoSet(ISO.rot, ISO.zoom * f, ISO.panX * f, ISO.panY * f);
  }, { passive: false });
  { const pts = new Map(); let start = null, dragged = false;
    fc.addEventListener("pointerdown", (e) => { if (S.view !== "iso") return; pts.set(e.pointerId, [e.clientX, e.clientY]);
      start = { x: e.clientX, y: e.clientY, panX: ISO.panX, panY: ISO.panY, zoom: ISO.zoom, d: pts.size === 2 ? pinchD() : 0 }; dragged = false; });
    function pinchD() { const a = [...pts.values()]; return Math.hypot(a[0][0] - a[1][0], a[0][1] - a[1][1]); }
    fc.addEventListener("pointermove", (e) => { if (S.view !== "iso" || !pts.has(e.pointerId) || !start) return; pts.set(e.pointerId, [e.clientX, e.clientY]);
      if (pts.size === 2 && start.d) { const f = pinchD() / start.d; isoSet(ISO.rot, start.zoom * f, start.panX * f, start.panY * f); dragged = true; return; }
      const dx = e.clientX - start.x, dy = e.clientY - start.y;
      if (ISO.zoom > 1) { if (Math.hypot(dx, dy) > 6) { dragged = true; isoSet(ISO.rot, ISO.zoom, start.panX + dx, start.panY + dy); } }
      else if (Math.abs(dx) > 70 && Math.abs(dx) > 2 * Math.abs(dy)) { dragged = true; isoSet(ISO.rot + (dx > 0 ? 1 : -1), 1, 0, 0); start = null; }
    });
    const up = (e) => { pts.delete(e.pointerId); if (pts.size === 0) start = null; };
    fc.addEventListener("pointerup", up); fc.addEventListener("pointercancel", up);
    fc.addEventListener("click", (e) => { if (dragged) { e.stopImmediatePropagation(); dragged = false; } }, true);
  }
  for (const b of document.querySelectorAll("#view button")) b.addEventListener("click", () => { S.view = b.dataset.v; syncView(); });
  syncView();

  // ------------------------------------------------------------------ start: ?replay=<run>&t=<s> or live
  const qp = new URLSearchParams(location.search);
  renderBasket();
  if (!CAPTURE) loadRuns().then(() => {
    if (qp.get("replay")) { $("runs").value = qp.get("replay"); goReplay(qp.get("replay"), parseFloat(qp.get("t") || "0") || 0); }
    else goLive();
    // a visitor always lands in LIVE (owner, Dec 13); with no brain yet the floor says so. Recordings are one click away.
  });

  // ------------------------------------------------------------------ capture mode: the run's log played on a virtual clock (film frames)
  // The page loads the raw log once (capture server api/runlog), builds the same state the hub would (map parts, robots, totes,
  // bins, helps, agent, stats) line by line up to the virtual time, and draws exactly one frame per verra.advance(ms).
  if (CAPTURE) (function () {
    const run = QP.get("replay"); let LINES = [], rx0 = 0, idx = 0;
    document.body.classList.add("capture");
    // --- hub-equivalent accumulators
    let mapParts = {}, helps = new Map(), personRx = 0, personXY = null, skusMap = new Map(), binAcc = new Map(), toteSize = null, zfloor = null;
    const EVK = new Set(["order", "pick", "robot_down", "robot_up", "help", "attach", "release", "cmd", "vision", "loop", "help_answer", "miss", "adapt", "start", "gate", "deploy", "rollback", "load", "nudge", "error", "tool", "skill", "contact", "collision", "stress", "reset", "visit", "preloaded", "retry", "shift_base", "restock", "case", "say"]);
    const NOTABLE = new Set(["down", "restart", "exception", "load", "unload", "stop", "person", "collision"]);
    let agent = { adapts: [], jobs: {}, versions: {}, rollbacks: [], kstats: {}, kind_sku: {}, kpick: {} };
    const ST = { t0: null, minute: {}, orders: {}, cycle: [], util: {}, last_r: {}, heat: {}, heat_wait: {}, grid: 0.5, w: 0, h: 0, prod: {}, ladder: [0, 0, 0, 0, 0],
      vision: [], pick: [], HB: [0, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 1e12], late: new Array(10).fill(0), late_n: 0, min_sep: [], stops: 0, react: [], restarts: [], kill_rx: {},
      stock: {}, target: null, ipc: null, procs: null, deaths: 0, sawExc: false };
    const UT = ["carrying", "driving_empty", "waiting", "loading", "idle", "charging", "down", "stopped_for_person"];
    function stat(m, k, src, rx) {
      if (ST.t0 == null) ST.t0 = rx;
      if (k === "map" && m.w) { ST.w = m.w; ST.h = m.h; if (m.fixed && +m.fixed.grid_m) ST.grid = +m.fixed.grid_m; if (m.target) ST.target = m.target; }
      else if (k === "order") { const ev = m.ev;
        if (ev === "new" && m.order != null && !(m.order in ST.orders)) ST.orders[m.order] = rx;
        else if (ev === "line_done") { const mi = Math.floor((rx - ST.t0) / 60e9); ST.minute[mi] = (ST.minute[mi] || 0) + 1; }
        else if ((ev === "shipped" || ev === "done") && m.order in ST.orders) { ST.cycle.push(+((rx - ST.orders[m.order]) / 1e9).toFixed(2)); delete ST.orders[m.order]; }
        if (ev === "line_exception" || (ev === "line_manual" && !ST.sawExc)) ST.ladder[4]++; if (ev === "line_exception") ST.sawExc = true; }
      else if (k === "robots" && Array.isArray(m.r)) { const g = ST.grid || 0.5;
        for (const r of m.r) { const p = ST.last_r[r[0]]; if (p) { const dt = (rx - p[0]) / 1e9; if (dt > 0 && dt < 2) { const cat = { 1: p[2] ? "carrying" : "driving_empty", 2: "loading", 3: "waiting", 0: "idle", 4: "charging", 5: "down", 6: "stopped_for_person" }[p[1]] || "idle";
            const u = ST.util[r[0]] || (ST.util[r[0]] = new Array(8).fill(0)); u[UT.indexOf(cat)] += dt; const key = Math.floor(p[3] / g) + "," + Math.floor(p[4] / g); ST.heat[key] = (ST.heat[key] || 0) + dt; if (p[1] === 3 || p[1] === 6) ST.heat_wait[key] = (ST.heat_wait[key] || 0) + dt; } }
          ST.last_r[r[0]] = [rx, r[4] | 0, r[5] | 0, +r[1], +r[2]]; } }
      else if (k === "pick" && src === "cell") { let sku = m.sku; if (sku == null && m.tote >= 1000 && m.tote < 5000) sku = (m.tote - 1000) % 24;
        if (sku != null) { const p = ST.prod[sku] || (ST.prod[sku] = [0, 0, 0, 0]); p[0]++; const tries = m.tries != null ? m.tries : (m.layer || 1); p[2] += tries; if (m.ok) p[3]++; if (m.ok && m.layer === 1 && (tries === 1 || m.tries == null)) p[1]++; }
        if (m.ok && m.layer >= 1 && m.layer <= 4) ST.ladder[m.layer - 1]++; if (m.ms != null) ST.pick.push(+(m.ms / 1000).toFixed(2)); }
      else if (k === "vision" && m.ms != null) ST.vision.push(+(+m.ms).toFixed(1));
      else if (k === "loop") { const v = m.late_us_max != null ? m.late_us_max : m.late_max_us; if (v != null) { let i = 0; while (i < 9 && v >= ST.HB[i + 1]) i++; ST.late[i]++; ST.late_n++; } }
      else if (k === "metric" && m.min_sep_m != null && m.min_sep_m >= 0) ST.min_sep.push([+((rx - ST.t0) / 1e9).toFixed(1), m.min_sep_m]);
      else if (k === "ipc") { ST.ipc = Object.fromEntries(Object.entries(m).filter(([kk]) => !["t", "src", "k"].includes(kk))); if (m.stop_events) { ST.stops = m.stop_events; if (m.stop_react_ms_max > 0) ST.react.push(m.stop_react_ms_max); } }
      else if (k === "procs") { const P = ST.procs || { robots: null, cells: [], skills: [] }; if (m.part === "robots") P.robots = { cols: m.cols, rows: m.robots }; else for (const kk of ["totals", "brain", "cells", "skills", "ipc"]) if (kk in m) P[kk] = m[kk]; ST.procs = P; }
      else if (k === "cmd" && m.sent && m.sent.cmd === "kill") ST.kill_rx[m.sent.robot] = rx;
      else if (k === "bin" && m.tote >= 1000 && m.tote < 5000) ST.stock[m.tote] = [m.sku != null ? m.sku : (m.tote - 1000) % 24, (m.items || []).length];
      if (k === "robot_down") { ST.deaths++; if (m.robot in ST.kill_rx) { ST.restarts.push(+((rx - ST.kill_rx[m.robot]) / 1e6).toFixed(1)); delete ST.kill_rx[m.robot]; } }
    }
    function statsOut() {
      const mins = Object.entries(ST.minute).map(([k2, v]) => [+k2, v * 60]).sort((a, b) => a[0] - b[0]);
      const stock = {}; for (const [sku, n] of Object.values(ST.stock)) stock[sku] = (stock[sku] || 0) + n;
      const cells = (o) => Object.entries(o).map(([k2, v]) => { const [x, y] = k2.split(",").map(Number); return [x, y, +v.toFixed(1)]; });
      return { target: ST.target, throughput: mins, cycle_s: ST.cycle, open_orders: Object.keys(ST.orders).length, util_cats: UT, util: ST.util, prod: ST.prod, ladder: ST.ladder,
        vision_ms: ST.vision.slice(-2000), pick_s: ST.pick.slice(-2000), late_edges: ST.HB.slice(0, -1), late_hist: ST.late, late_n: ST.late_n, min_sep: ST.min_sep.slice(-1800), stops: ST.stops,
        react_ms: ST.react, restart_ms: ST.restarts, ipc: ST.ipc, procs: ST.procs, deaths: ST.deaths, stock, grid: ST.grid, w: ST.w, h: ST.h, heat: cells(ST.heat), heat_wait: cells(ST.heat_wait) };
    }
    function agentLine(m, k, rx) {     // same aggregation as the hub's Floor._agent
      const keep = Object.fromEntries(Object.entries(m).filter(([kk]) => kk !== "src" && kk !== "t"));
      if (k === "adapt" && m.src === "brain") { agent.adapts = agent.adapts.concat([keep]).slice(-10); if (typeof m.kind === "string" && m.sku != null) agent.kind_sku[m.kind] = m.sku; return true; }
      if (m.src === "agent" && (k === "start" || k === "gate" || k === "deploy")) { const job = String(m.job || "?"); const j = agent.jobs[job] || (agent.jobs[job] = { job, start: null, gates: [], deploy: null });
        if (k === "start") j.start = keep; else if (k === "gate") j.gates = j.gates.concat([keep]).slice(-12);
        else { let name = String(m.name || m.skill || ""); if (!name.includes("_v") && m.version != null) name = name + "_v" + m.version; keep.skill = name; j.deploy = keep;
          const kind = String(m.kind || name.split("_v")[0]); agent.versions[kind] = { skill: name, version: m.version, sha256: m.sha256, rx }; } return true; }
      if (k === "skill" && m.src === "brain" && typeof m.kind === "string") { agent.versions[m.kind] = { skill: m.name || "builtin", version: m.version, rx, from: "brain", rollback: !!m.rollback }; if (Array.isArray(m.skus)) agent.kind_sku[m.kind] = m.skus; return true; }
      if (k === "pick" && m.src === "cell" && m.sku != null) { const sk = skusMap.get(m.sku); const kind = (sk && sk.kind) || "SKU " + m.sku;
        const kp = agent.kpick[kind] || (agent.kpick[kind] = {}); const c = kp[m.skill || "builtin"] || (kp[m.skill || "builtin"] = [0, 0, 0, 0]);
        c[0] += m.ok ? 1 : 0; c[1] += m.exception ? 1 : 0; c[2] += +m.tries || 0; c[3]++; return true; }
      if (m.src === "agent" && k === "rollback") { agent.rollbacks = agent.rollbacks.concat([keep]).slice(-10); const kind = String(m.skill || "").split("_v")[0]; agent.versions[kind] = { skill: m.version ? kind + "_v" + m.version : "builtin", version: m.version, rx, after_rollback: true }; return true; }
      if (k === "order" && ["line_done", "line_exception", "line_manual"].includes(m.ev) && m.sku != null) { const kind = Object.keys(agent.kind_sku).find((kk) => agent.kind_sku[kk] === m.sku);
        const ver = kind && agent.versions[kind] ? agent.versions[kind].skill : "builtin"; const st = (agent.kstats[m.sku] || (agent.kstats[m.sku] = {}));
        const c = st[ver] || (st[ver] = [0, 0]); c[m.ev === "line_done" ? 0 : 1]++; return true; }
      return false;
    }
    // --- one raw line -> a batch shaped like the hub's
    function batchOf(m) {
      const k = m.k, src = m.src, rx = m.rx; const b = { rx, now: rx }; stat(m, k, src, rx); if (agentLine(m, k, rx)) b.agent = agent;
      if (k === "map") { const parts = m.parts || 1, part = m.part || 0; if (mapParts._t !== m.t || mapParts._parts !== parts) mapParts = { _t: m.t, _parts: parts };
        mapParts[part] = m; let ok = true; for (let i = 0; i < parts; i++) if (!mapParts[i]) ok = false;
        if (ok) { const full = { rows: [] }; for (let i = 0; i < parts; i++) { const p2 = mapParts[i]; for (const [kk, vv] of Object.entries(p2)) if (kk === "cells" && Array.isArray(vv)) full.cells = (full.cells || []).concat(vv); else if (!["t", "src", "k", "rows", "part", "parts", "rx"].includes(kk)) full[kk] = vv; full.rows.push(...(p2.rows || [])); }
          if (full.cells) full.cells.sort((a, c) => a.id - c.id); b.map = full; mapParts = {}; } }   // cells may come four per part (brain map v2.1)
      else if (k === "robots" && Array.isArray(m.r)) { b.rp = []; b.rs = []; for (const r of m.r) { b.rp.push(r[0], Math.round(r[1] * 100), Math.round(r[2] * 100), Math.round(r[3] * 100)); b.rs.push([r[0], r[4] | 0, r[5] | 0]); } }
      else if (k === "totes") b.totes = (m.totes || (Array.isArray(m.t) ? m.t : [])).map((t) => [t[0], t[1], t[2], t[3] | 0, t.length > 4 ? t[4] : -1]);
      else if (k === "joints") b.joints = { [m.cell]: { q: m.q, grip: m.grip, tool: m.tool, eff: m.eff, arm: m.arm, rx } };
      else if (k === "metric") b.metric = Object.fromEntries(Object.entries(m).filter(([kk]) => !["t", "src", "k"].includes(kk)));
      else if (k === "person" && m.x != null) { personXY = [m.x, m.y]; personRx = rx; if (m.stop_at_m > 0) S.personStopAt = +m.stop_at_m; }
      else if (k === "skus" && Array.isArray(m.skus)) { for (const x of m.skus) if (x && x.sku != null) skusMap.set(x.sku, x); b.skus = [...skusMap.values()].sort((a, c) => a.sku - c.sku); if (m.tote) b.tote_size = m.tote; if (m.zfloor != null) b.skus_meta = { zfloor: m.zfloor }; }
      else if (k === "bin" && m.tote != null) { const its = Array.isArray(m.items) ? m.items : [];   // a bin over 10 items comes in parts: part 0 starts the list
        const pa = m.parts > 1 ? (m.part || 0) : 0; const all = pa > 0 && binAcc.get(m.tote) ? binAcc.get(m.tote).concat(its) : its; binAcc.set(m.tote, all); b.bins = { [m.tote]: all }; }
      if (k === "help" && m.req != null) { if ("resolved" in m) helps.delete(m.req); else helps.set(m.req, Object.fromEntries(Object.entries(m).filter(([kk]) => kk !== "src" && kk !== "k"))); b.helps = [...helps.values()]; }
      if (k === "vision" && m.cell != null) b.vision = { [m.cell]: m };
      if (k === "loop" && m.cell != null) b.loop = { [m.cell]: m };
      if (k === "route" && m.robot != null && Array.isArray(m.path)) b.routes = { [m.robot]: { path: m.path, rx, detour: !!m.detour, around: m.around != null ? m.around : null } };
      if (k === "trace") b.tr = [m];
      if (k === "watch") b.wl = [m];
      if (EVK.has(k) || (k === "trace" && (src === "cell" || NOTABLE.has(m.ev)))) b.ev = [m];
      b.person = personXY && rx - personRx < 1e9 ? [personXY[0], personXY[1], personRx] : null;
      return b;
    }
    function feedTo(rxEnd, quiet) { let stN = 0; while (idx < LINES.length && LINES[idx].rx <= rxEnd) { const m = LINES[idx]; apply(batchOf(m), !!quiet); if (quiet && m.k === "order") orderEvent(m); idx++; stN++; } S.now = rxEnd; S.rx = Math.max(S.rx || 0, Math.min(rxEnd, LINES.length ? LINES[Math.max(0, idx - 1)].rx : rxEnd)); }
    let lastStats = -1e9;
    function refreshStats() { if (VCLOCK - lastStats >= 1000) { STATSD = statsOut(); window.__VERRA_STATS = STATSD; lastStats = VCLOCK; } }
    function seek(t) {
      reset(); mapParts = {}; helps = new Map(); personXY = null; skusMap = new Map(); agent = { adapts: [], jobs: {}, versions: {}, rollbacks: [], kstats: {}, kind_sku: {}, kpick: {} };
      for (const kk of Object.keys(ST)) if (typeof ST[kk] === "object" && ST[kk] !== null && !Array.isArray(ST[kk]) && kk !== "HB") ST[kk] = {};
      Object.assign(ST, { t0: null, cycle: [], ladder: [0, 0, 0, 0, 0], vision: [], pick: [], late: new Array(10).fill(0), late_n: 0, min_sep: [], stops: 0, react: [], restarts: [], target: null, ipc: null, procs: null, deaths: 0, sawExc: false, grid: 0.5, w: 0, h: 0 });
      STORY.fetched = 0; STORY.lastWhere = new Map(); STORY.lit = [0, 0, 0];
      idx = 0; VCLOCK = Math.max(0, t * 1000); S.t0rx = rx0; feedTo(rx0 + VCLOCK * 1e6, true); lastStats = -1e9; refreshStats();
      if (!S.map) $("floor-empty").textContent = "No floor map in this recording.";   // e.g. the brain dropped map part 0
    }
    function setChip(label, value) { const box = $("cin-chips"); let el = [...box.children].find((c) => c.dataset.l === label); if (!el) { el = document.createElement("div"); el.dataset.l = label; box.append(el); }
      if (el.dataset.v === value) return; el.dataset.v = value; el.textContent = ""; const b = document.createElement("b"); b.textContent = value; el.append(b, document.createTextNode(" " + label)); }
    const SHIFT = { on: false, start: "06:00", hours: 8 };
    function shiftTick() {                // "Shift · 09:42 · hour 4 of 8": run time since the brain's first start, mapped 1:1 onto the shift
      const box = $("cin-chips"); let el = $("cin-shift"); if (!SHIFT.on) { if (el) el.remove(); return; }
      if (!el) { el = document.createElement("div"); el.id = "cin-shift"; box.prepend(el); }
      const st = S.brainStartRx || rx0, sec = Math.max(0, (rx0 + VCLOCK * 1e6 - st) / 1e9), [h0, m0] = String(SHIFT.start).split(":").map(Number);
      const mins = Math.floor((h0 * 60 + (m0 || 0)) + sec / 60), hh = String(Math.floor(mins / 60) % 24).padStart(2, "0"), mm = String(mins % 60).padStart(2, "0");
      const hour = Math.min(SHIFT.hours, Math.floor(sec / 3600) + 1), txt = hh + ":" + mm;
      if (el.dataset.v !== txt + hour) { el.dataset.v = txt + hour; el.textContent = ""; const b = document.createElement("b"); b.textContent = txt; el.append(document.createTextNode("Shift · "), b, document.createTextNode(" · hour " + hour + " of " + SHIFT.hours)); }
    }
    function killTag() {                // "down for N s" counts down to the robot's robot_up in the recording (qnx2's held kill)
      const K = S.kill; if (!K || !K.tagOn || !gl3d) return; const now = VCLOCK / 1000;
      const left = K.upT != null && now >= K.downT && now < K.upT ? Math.ceil(K.upT - now) : null;
      gl3d.tag("kill", K.robot, K.tag + (left != null && K.upT - K.downT > 3 ? " · down for " + left + " s" : now >= (K.upT || 1e12) ? " · back" : ""), "", 0.75); }
    async function drawOne() { killTag(); shiftTick(); if (CINAV.cell != null) drawArmView($("cin-armview"), CINAV.cell, vnow()); if (CINU.k) drawCinUnit(); if (CINP.cell != null) drawCinCap(); if (CAPC.on) { setChip("safety distance broken", String(S.contactN || 0)); setChip("touching", String(S.touchN || 0)); }
      if (CAPC.load) { const L = S.loadLine; setChip("background load", !L ? "-" : L.warmup ? "none (warm-up)" : (L.workers_per_vcpu + " workers per vCPU")); }
      frame(); if (gl3d && gl3d.renderOnce) gl3d.renderOnce(); if (document.body.classList.contains("pm-analyze")) renderPlots(true); if (document.body.classList.contains("pm-brain") && plotsBuilt && STATSD) renderOne("late"); await new Promise((r) => requestAnimationFrame(() => r())); }
    async function advance(ms) { const steps = Math.max(1, Math.round(ms / 33.334)); const dt = ms / steps;
      for (let i = 0; i < steps; i++) { VCLOCK += dt; feedTo(rx0 + VCLOCK * 1e6, false); refreshStats(); } await drawOne(); }
    // cursor + click (pressed state shown for 300 ms of virtual time)
    const cur = document.createElement("div"); cur.className = "cap-cursor"; cur.hidden = true; document.body.append(cur);
    let curFrom = [960, 540], curTo = [960, 540], curT0 = 0, curT1 = 0;
    drawCursor = (now) => { const k = curT1 > curT0 ? Math.min(1, (now - curT0) / (curT1 - curT0)) : 1, e = k * k * (3 - 2 * k);
      cur.style.transform = "translate(" + (curFrom[0] + (curTo[0] - curFrom[0]) * e) + "px," + (curFrom[1] + (curTo[1] - curFrom[1]) * e) + "px)";
      for (const el of document.querySelectorAll(".cap-pressed")) if (now > +el.dataset.pressedUntil) el.classList.remove("cap-pressed"); };
    async function click(sel) {
      const el = typeof sel === "string" ? document.querySelector(sel) : sel; if (!el) throw new Error("no element " + sel);
      const r = el.getBoundingClientRect(); cur.hidden = false; curFrom = [...curTo]; curTo = [r.left + r.width / 2, r.top + r.height / 2]; curT0 = VCLOCK; curT1 = VCLOCK + 400;
      for (let i = 0; i < 12; i++) await advance(33.334);
      el.classList.add("cap-pressed"); el.dataset.pressedUntil = VCLOCK + 300; el.click(); await advance(33.334);
    }
    const CAPC = { on: false };
    function chartName(e) { return e.id === "si" ? "chart-selfimprove" : e.id === "si-learn" ? "chart-si-learn" : e.id === "si-rounds" ? "chart-si-rounds" : e.id === "si-timeline" ? "chart-si-timeline" : e.id.startsWith("st-") ? "chart-stress-" + e.id.slice(3) : "chart-" + e.id.slice(3); }
    function chartEl(id) { const n = String(id).replace(/^chart-/, ""); if (n === "selfimprove") return $("si"); if (n === "si-rounds" || n === "si-timeline" || n === "si-learn") return $(n); if (n.startsWith("stress-")) return $("st-" + n.slice(7)); return $("pl-" + n); }
    async function need3d() { if (S.view !== "3d") { S.view = "3d"; syncView(); } for (let i = 0; i < 2400 && !(gl3d && gl3d.cinema); i++) await new Promise((r) => setTimeout(r, 50)); if (!gl3d) throw new Error("3D view did not start"); }
    const api = {
      ready: null, advance, seek: async (t) => { seek(t); await drawOne(); }, now: () => VCLOCK / 1000,
      mode: async (m) => { setPageMode(m); await drawOne(); },
      view: async (v) => { S.view = v === "2.5d" ? "iso" : v; syncView(); for (let i = 0; i < 200 && S.view === "3d" && !gl3d; i++) await new Promise((r) => setTimeout(r, 50)); await drawOne(); },
      focus: async (f) => { if (!f) setFocus(null); else if (/^robot\d+$/.test(f)) { S.sel = +f.slice(5); updateSel(); setFocus("r", +f.slice(5)); } else if (/^cell\d+$/.test(f)) setFocus("c", +f.slice(4)); await drawOne(); },
      preset: async (p) => { presetGo(p); await drawOne(); },
      engineerTab: async (t) => { setPageMode("engineer"); showEn(t === "selfimprove" ? "selfimprove" : "programs"); for (let i = 0; i < 100 && t === "selfimprove" && !SI; i++) await new Promise((r) => setTimeout(r, 50)); await drawOne(); },
      analyzeTab: async (t) => { showAn(t === "stress" || t === "stress-compact" ? t : "run"); for (let i = 0; i < 100 && String(t).startsWith("stress") && !STR; i++) await new Promise((r) => setTimeout(r, 50)); await drawOne(); },
      director: async (d) => { DIR.on = d !== "off" && d !== false; DIR.lastUser = -1e9; $("director").classList.toggle("sel", DIR.on); await drawOne(); },
      click,
      // cinema (?cinema=1): camera on the virtual clock, presets, captions and live chips (the film; Fable Dec 13)
      cam: async (c, ms, ez) => { await need3d(); gl3d.cinema.cam(c, ms, ez); await drawOne(); },
      follow: async (id, o) => { await need3d(); gl3d.cinema.follow(id, o); await drawOne(); },
      orbit: async (t, r, h, deg) => { await need3d(); gl3d.cinema.orbit(t, r, h, deg); await drawOne(); },
      armClose: async (n) => { await need3d(); const ok = gl3d.cinema.armClose(n); await drawOne(); return ok; },
      // rackPickup(id): the robot's next pickup from a rack slot after the current time; the camera holds on that slot for the
      // whole lift (plate up, 2 cm, tabs in, lower). Returns {t, x, y, tote} so the shot can be cut on it (null: no pickup ahead).
      rackPickup: async (id) => { await need3d(); const rid = +String(id).replace(/\D/g, ""); const now = VCLOCK / 1000; const cm = CM;
        const isRack = (x, y) => ((S.map.rows || [])[Math.floor(y / cm)] || "")[Math.floor(x / cm)] === "#";
        const ev = api.events("load", now, now + 900).find((e) => e.robot === rid && e.dir === "on" && e.src === "brain" && isRack(e.x, e.y));
        if (!ev) { gl3d.cinema.rackPickup(id); await drawOne(); return null; }
        gl3d.cinema.slotShot(ev.x, ev.y); await drawOne(); return { t: ev.t, x: ev.x, y: ev.y, tote: ev.tote, ms: ev.ms }; },
      shippingDock: async (n) => { await need3d(); const ok = gl3d.cinema.shippingDock(n); await drawOne(); return ok; },
      personWalk: async () => { await need3d(); gl3d.cinema.personWalk(); await drawOne(); },
      tag: async (key, track, text, cls) => { await need3d(); gl3d.tag(key, track, text, cls, /^arm/.test(String(track)) ? 0.5 : null); await drawOne(); return gl3d.tagKeys(); },
      parkingShot: async (o) => { await need3d(); const r = gl3d.cinema.parkingShot(o || {}); await drawOne(); return r; },
      wideFloor: async (o) => { await need3d(); gl3d.cinema.wideFloor(o); await drawOne(); },
      dof: async (v) => { await need3d(); gl3d.cinema.dof(v); await drawOne(); },
      dim: async (ids) => { await need3d(); gl3d.cinema.dim(ids); await drawOne(); },
      camPose: () => gl3d.cinema.pose(),
      lowerThird: async (text) => { const el = $("cin-lower"); el.hidden = !text; el.textContent = text || ""; await drawOne(); },
      chip: async (label, value) => { const box = $("cin-chips"); if (label == null) { box.textContent = ""; await drawOne(); return; }
        let el = [...box.children].find((c) => c.dataset.l === label); if (!el) { if (box.children.length >= 4) box.firstChild.remove(); el = document.createElement("div"); el.dataset.l = label; box.append(el); }
        el.textContent = ""; const b = document.createElement("b"); b.textContent = value; el.append(b, document.createTextNode(" " + label)); await drawOne(); },
      overlaps: () => (window.__verraOverlap || []).slice(),
      caseView: async (id, v, o) => { setPageMode("agents"); AG.sel = id != null ? String(id) : AG.sel; AG.view = v || null; AG.viewDone = false; AG.line = null; AG.zoom = o && o.zoom ? +o.zoom : 0; renderAgents();
        const c = (S.cases || {})[AG.sel]; const pg = c && progOf(c); if (v === "program" && pg) for (let i = 0; i < 100 && !AG.src.get(pg + ".c"); i++) await new Promise((r) => setTimeout(r, 50));
        renderAgents(); zoomBox(); await drawOne(); return { case: AG.sel, program: pg || null, found: !!c, zoom: AG.zoom || 0 }; },
      codeScroll: async (line) => { AG.line = +line || null; AG.lineDone = false; renderAgents(); zoomBox(); await drawOne(); const pre = document.querySelector(".ag-code"); return { lines: pre ? pre.children.length : 0 }; },
      skillsOff: () => [...SKOFF.values()].map((o) => ({ cell: o.cell, skill: o.skill, why: o.why, text: skillOffText(o), t: Math.round((o.rx - rx0) / 1e6) / 1000 })),
      cases: () => Object.keys(S.cases || {}).map((k) => { const c = S.cases[k], cs = caseState(c); return { id: k, kind: cs.opened && cs.opened.kind, open: cs.open, program: progOf(c), retries: c.events.filter((e) => e.stage === "retry").length }; }),
      retries: () => [...RT.values()],
      // pickDetail(n, on): the arm close with stock tote, order tote and tool rack in frame, and the cell's own latest lines in a
      // caption strip (the prod line, ev "nudge", marked). (n, false) removes the strip.
      pickDetail: async (n, on, o) => { await need3d(); if (on === false) { CINP.cell = null; $("cin-cap").hidden = true; await drawOne(); return { ok: true, off: true }; }
        const ok = gl3d.cinema.pickDetail(+n, o); CINP.cell = +n; $("cin-cap").hidden = !CINEMA; $("cin-cap").dataset.sig = ""; await drawOne();
        const lg = S.ulog.get("c" + n) || [], j = S.joints.get(+n); return { ok, cell: +n, tool: j && j.eff || S.tool.get(+n) || null, last: lg.length ? lg[lg.length - 1][2] : null }; },
      toolSwaps: (n, t0, t1) => api.events("tool", t0, t1).filter((e) => n == null || e.cell === n).map((e) => ({ t: e.t, cell: e.cell, tool: e.tool, rack: e.rack || null, swap_s: e.swap_s || null })),
      clickTote: async (id, on) => { openTote(on === false ? null : +String(id).replace(/^tote/, "")); await drawOne(); const t = S.totes.get(TC.id); return { ok: TC.id != null, items: (S.bins.get(TC.id) || []).length, where: toteWhere(t) }; },
      clickUnit: async (u, on) => { const m = /^(cell|arm|robot)(\d+)$/.exec(String(u)); if (!m) return { ok: false, err: "use cell<N> or robot<N>" };
        const k = m[1] === "robot" ? "r" : "c", id = +m[2];
        if (on === false) { CINU.k = null; $("cin-unit").hidden = true; if (!CINEMA) setFocus(null); await drawOne(); return { ok: true, off: true }; }
        if (CINEMA) { CINU.k = k; CINU.id = id; $("cin-unit").hidden = false; }
        else { if (S.pageMode !== "watch") setPageMode("watch"); setFocus(k, id); }
        await drawOne(); const lg = S.ulog.get(k + id) || [];
        return { ok: true, unit: k + id, lines: lg.length, last: lg.length ? lg[lg.length - 1][2] : null, panel: CINEMA ? "cinema" : "focus" }; },
      armView: async (n, on) => { CINAV.cell = on === false ? null : n; $("cin-armview").hidden = CINAV.cell == null; await drawOne(); },
      drawnPose: (id) => { const r = S.robots.get(+String(id).replace(/\D/g, "")); if (!r || !r.d) return null; return { x: r.d.x, y: r.d.y, h: r.d.h, rx: r.x, ry: r.y, rh: r.h, tote: r.tote, st: r.st }; },
      toteDims: () => S.toteSize || null,
      // charts for the zoom in the edit: every chart card answers to "chart-<name>" (Analyze: chart-thr, chart-cyc, ...; stress:
      // chart-stress-lines, chart-stress-age, ...; chart-selfimprove), box in CSS px of the current page
      charts: () => [...document.querySelectorAll(".plot[id^='pl-'], .plot[id^='st-'], #si, #si-rounds, #si-timeline, #si-learn")].filter((e) => e.offsetParent).map((e) => chartName(e)),
      chartBox: (id) => { const el = chartEl(id); if (!el || !el.offsetParent) return null; const r = el.getBoundingClientRect(); return { x: Math.round(r.left), y: Math.round(r.top), w: Math.round(r.width), h: Math.round(r.height) }; },
      runMeta: async () => { try { const r = await fetch("api/runmeta?run=" + encodeURIComponent(run)); return r.ok ? await r.json() : null; } catch (e) { return null; } },
      // live chips from telemetry: "safety distance broken N", "touching N" (collision events) and the background load (ramp stress line)
      contactChip: async (on) => { CAPC.on = on !== false; if (!CAPC.on) { await api.chip(null); return; } await api.chip("safety distance broken", String(S.contactN || 0)); await api.chip("touching", String(S.touchN || 0)); },
      loadChip: async (on) => { CAPC.load = on !== false; await drawOne(); },
      // killShot(robot, t): the moment a robot's process is killed (brain robot_down for that robot, first at or after t s), framed
      // from high up, with the routes the other robots re-plan around it drawn on the floor as they arrive. (robot, false) clears.
      killShot: async (robot, t, o) => { await need3d(); o = o || {};
        if (t === false) { S.kill = null; gl3d.tag("kill", null, null); await drawOne(); return { ok: true, off: true }; }
        const D = api.events("robot_down", t || 0, 1e9).filter((e) => robot == null || e.robot === robot)[0]; if (!D) return { ok: false, err: "no robot_down for robot " + robot };
        const t0 = Math.max(0, D.t - (o.before != null ? o.before : 3)); seek(D.t); await advance(50);
        const w = gl3d.cinema.where(D.robot) || {}; const x = w.x, y = w.y; seek(t0); await advance(50);      // where it stands when it goes down
        S.kill = { robot: D.robot, rx: rx0 + D.t * 1e9, x, y, near: o.near || 6, win: o.win || 30 };
        const U = api.events("robot_up", D.t, 1e9).filter((e) => e.robot === D.robot)[0];
        const base = "Robot " + D.robot + ": process killed · QNX told the brain";
        S.kill.tag = base; S.kill.upT = U ? U.t : null; S.kill.downT = D.t; S.kill.held = D.down_s || D.hold_s || null;
        if (o.tag !== false) { S.kill.tagOn = true; killTag(); }
        const d = o.dist || 9; gl3d.cinema.cam({ pos: [x - d * 0.45, y - d * 0.6, d * 0.85], target: [x, y, 0.2], fov: o.fov || 42 }); await drawOne();
        return { ok: true, robot: D.robot, down_at: D.t, start: t0, detect_ms: D.detect_ms, via: D.via, pos: [x, y] }; },
      killTag: () => killTag(),
      restocks: () => SHB.restocks.map((r) => ({ epoch: r.epoch, t: Math.round((r.rx - rx0) / 1e6) / 1000, shift_min: S.brainStartRx ? Math.round((r.rx - S.brainStartRx) / 6e9) / 10 : null, length_s: r.end ? Math.round((r.end - r.rx) / 1e8) / 10 : null })),
      shiftTotals: () => ({ base: Object.assign({}, SHB.base), now: shiftM(), restocks: SHB.restocks.length }),
      shiftClock: async (on, o) => { SHIFT.on = on !== false; if (o && o.start) SHIFT.start = o.start; if (o && o.hours) SHIFT.hours = +o.hours;
        if (o && o.fromRx) S.brainStartRx = +o.fromRx;            // override: the shift's first start, as a raw rx (ns) of the recording
        await drawOne();
        const st = S.brainStartRx || rx0; return { on: SHIFT.on, brain_start_t: Math.round((st - rx0) / 1e6) / 1000, shift_start_rx: st, start: SHIFT.start, hours: SHIFT.hours }; },
      killRoutes: () => (api3d.killRoutes() || []).map((r) => ({ robot: r.robot, t: Math.round((r.rx - rx0) / 1e6) / 1000, points: r.path.length, detour: r.detour })),
      contactShot: async (i, o) => { await need3d(); const C2 = api.events("collision", 0, 1e9)[i || 0] || api.events("contact", 0, 1e9)[i || 0]; if (!C2) return null; const t0 = Math.max(0, C2.t - ((o && o.before) || 4));
        seek(t0); const pos = C2.xa != null ? [(C2.xa + C2.xb) / 2, (C2.ya + C2.yb) / 2] : Array.isArray(C2.pos) ? C2.pos : [C2.x, C2.y];
        gl3d.cinema.cam({ pos: [pos[0] - 4.5, pos[1] - 5.5, 5.0], target: [pos[0], pos[1], 0.3], fov: 38 }); await drawOne(); return Object.assign({ start: t0 }, C2); },
      // scan(sec, fps): step the run without rendering and count overlaps of what would be DRAWN, by pair type, plus turns under racks
      scan: async (sec, fps) => { await need3d(); fps = fps || 30; const dt = 1000 / fps, n = Math.round(sec * fps); window.__verraOverlap = [];
        const byType = {}, ex = {}, prevH = new Map(); let frames = 0, hitFrames = 0, turnFrames = 0, turnEx = null;
        for (let i = 0; i < n; i++) { VCLOCK += dt; feedTo(rx0 + VCLOCK * 1e6, false); gl3d.stepOnly(vnow()); frames++;
          const L = window.__verraOverlap; if (L.length) { hitFrames++; for (const h of L[L.length - 1].hits) { const k = h.map((x) => x.replace(/[0-9.,]+/g, "N").replace(/ +/g, " ").trim()).join(" x "); byType[k] = (byType[k] || 0) + 1; if (!ex[k]) ex[k] = { t: +(VCLOCK / 1000).toFixed(2), pair: h }; } window.__verraOverlap = []; }
          for (const r of S.robots.values()) { if (r.nopose) continue; const p = r.dx(vnow()); const ph = prevH.get(r.id); prevH.set(r.id, p.h);
            if (ph != null && gl3d.rackCellOf(p.x, p.y)) { let dh = Math.abs(p.h - ph); if (dh > Math.PI) dh = 2 * Math.PI - dh; if (dh > 0.01) { turnFrames++; if (!turnEx) turnEx = { t: +(VCLOCK / 1000).toFixed(2), robot: r.id }; } } } }
        await drawOne(); return { frames, hitFrames, byType, examples: ex, turnFramesUnderRacks: turnFrames, turnExample: turnEx, guardSnaps: window.__verraSnaps || null, guardHolds: window.__verraHolds || null, guard: !noGuard() }; },
      bench: async (n) => { n = n || 10; await drawOne(); const t0 = performance.now(); for (let i = 0; i < n; i++) await drawOne(); return Math.round(1000 * n / (performance.now() - t0) * 10) / 10; },   // frames a second of this machine at this quality
      // directing by numbers (Fable Dec 13): where a unit is on screen, where it is on the floor, and when things happen
      screenOf: (id) => gl3d && gl3d.cinema ? gl3d.cinema.screenOf(String(id)) : { visible: false, why: "3D view not running" },
      where: (id) => { const w = gl3d && gl3d.cinema ? gl3d.cinema.where(String(id) === "person" ? "person" : id) : null; return w ? Object.assign(w, { t: VCLOCK / 1000 }) : null; },
      events: (kind, t0, t1) => {   // the log's events of a kind in [t0, t1] s of run time: person, robot_down, robot_up, pick, tool, shipped, error, attach, release, trace...
        const a = rx0 + (t0 || 0) * 1e9, b = rx0 + (t1 == null ? 1e12 : t1) * 1e9, out = []; let lastPerson = null;
        for (const m of LINES) { if (m.rx < a) { if (m.k === "person") lastPerson = m.x != null ? m : null; continue; } if (m.rx > b) break;
          const t = Math.round((m.rx - rx0) / 1e6) / 1000;
          if (kind === "person") { if (m.k !== "person") continue;     // brain person samples (~5 a second): a gap over 2 s = off
            const on = m.x != null && m.on !== false;
            if (lastPerson && (!on || m.rx - lastPerson.rx > 2e9)) out.push({ t: Math.round((lastPerson.rx - rx0) / 1e6) / 1000, ev: "off", x: lastPerson.x, y: lastPerson.y });
            if (on && (!lastPerson || m.rx - lastPerson.rx > 2e9)) out.push({ t, ev: "on", x: m.x, y: m.y });
            lastPerson = on ? m : null; continue; }
          if (kind === "contact" && m.k === "collision") { const o = { t }; for (const [k2, v] of Object.entries(m)) if (!["t", "rx", "k"].includes(k2) && (typeof v !== "object" || v === null)) o[k2] = v; out.push(o); continue; }
          if (kind === "shipped") { if (m.k === "order" && m.ev === "shipped") out.push({ t, order: m.order, tote: m.tote, lines: m.lines }); continue; }
          if (m.k !== kind) continue;
          const o = { t }; for (const [k2, v] of Object.entries(m)) if (!["t", "rx", "k", "items", "rows"].includes(k2) && (typeof v !== "object" || v === null)) o[k2] = v; out.push(o);
          if (out.length >= 2000) break; }
        if (kind === "person" && lastPerson && (rx0 + VCLOCK * 1e6 > lastPerson.rx + 2e9 || b < 1e20) && lastPerson.rx + 2e9 < b) out.push({ t: Math.round((lastPerson.rx - rx0) / 1e6) / 1000, ev: "off", x: lastPerson.x, y: lastPerson.y });
        return out; },
      item: (iid) => { const out = []; for (const [t, l] of S.bins) if ((l || []).some((x) => x[0] === iid)) out.push([t, S.totes.get(t) || null]); return out; },   // debugging: which tote holds an item
    };
    api.ready = (async () => {
      const txt = await (await fetch("api/runlog?run=" + encodeURIComponent(run) + (QP.get("watch") === "1" ? "&watch=1" : ""))).text();   // watch lines only when asked (&watch=1)
      LINES = txt.split("\n").filter(Boolean).map((l) => { try { return JSON.parse(l); } catch (e) { return null; } }).filter((m) => m && typeof m.rx === "number").sort((a, c) => a.rx - c.rx);
      rx0 = LINES.length ? LINES[0].rx : 0; S.run = run; S.replay = null; S.mode = "replay"; setMode("replay"); $("mode").textContent = "recorded run";
      await document.fonts.ready; seek(parseFloat(QP.get("t") || "0") || 0); DIR.lastUser = -1e9;
      if (S.view === "3d") for (let i = 0; i < 2400 && !(gl3d && gl3d.cinema); i++) await new Promise((r) => setTimeout(r, 50));   // a cold browser builds the 3D view slowly: wait up to 2 min
      await drawOne(); return { lines: LINES.length, dur_s: LINES.length ? (LINES[LINES.length - 1].rx - rx0) / 1e9 : 0 };
    })();
    window.verra = api;
  })();
  if (!CAPTURE) requestAnimationFrame(frame);
})();
/* ---- Agents tab: what the agents fixed on the QNX floor (Fable, from recording 20261213-173702-int1) ---- */
(function () {
  const SETS = [{"run": "20261214-004733-ecommerce", "label": "Eight-hour shift, online store", "start_iso": "2026-12-14T00:47:33", "end_m": 478.5, "lead": "One eight-hour shift of our software on QNX 8.0 (virtual machine), 7 h 58 min, 60 robots, 8 arms; warehouse, items and physics simulated. Leaning cartons kept failing, so the engineer agent wrote new pick programs and designed new grippers for them; a reviewer agent checked each, and each went live on QNX.", "items": [{"kind": "box_lean", "name": "Carton leaning in the tote", "live_m": 58.8, "program": "box_lean_v1", "bins": [{"m": 15, "n": 95, "ft": 45.3, "ci": [35.6, 55.3], "after": false}, {"m": 45, "n": 88, "ft": 42.0, "ci": [32.3, 52.5], "after": false}, {"m": 75, "n": 82, "ft": 51.2, "ci": [40.6, 61.7], "after": true}, {"m": 105, "n": 96, "ft": 61.5, "ci": [51.5, 70.6], "after": true}, {"m": 135, "n": 99, "ft": 64.6, "ci": [54.8, 73.4], "after": true}, {"m": 165, "n": 118, "ft": 78.8, "ci": [70.6, 85.2], "after": true}, {"m": 195, "n": 79, "ft": 64.6, "ci": [53.6, 74.2], "after": true}, {"m": 225, "n": 99, "ft": 61.6, "ci": [51.8, 70.6], "after": true}, {"m": 255, "n": 96, "ft": 50.0, "ci": [40.2, 59.8], "after": true}, {"m": 285, "n": 85, "ft": 57.6, "ci": [47.0, 67.6], "after": true}, {"m": 315, "n": 84, "ft": 39.3, "ci": [29.5, 50.0], "after": true}, {"m": 345, "n": 88, "ft": 42.0, "ci": [32.3, 52.5], "after": true}, {"m": 375, "n": 76, "ft": 47.4, "ci": [36.5, 58.4], "after": true}, {"m": 405, "n": 83, "ft": 45.8, "ci": [35.5, 56.5], "after": true}, {"m": 435, "n": 111, "ft": 77.5, "ci": [68.9, 84.3], "after": true}, {"m": 465, "n": 76, "ft": 73.7, "ci": [62.8, 82.3], "after": true}], "before": {"n": 177, "ft": 42.9, "ci": [35.9, 50.3], "picked": 73.4}, "after": {"n": 231, "ft": 72.3, "ci": [66.2, 77.7], "picked": 88.3}, "earlier": [{"m": 106.1, "name": "v2"}, {"m": 142.8, "name": "v3"}, {"m": 400.4, "name": "v4"}, {"m": 431.2, "name": "v5"}], "before_note": "Before: the built-in picker (first hour). After: versions 4 and 5 (from 07:27). Each version came with a gripper the agents designed for it. Version 3 picked well (86% first try on its own picks) but sometimes answered later than the arm's 50 ms limit on QNX, so the arms switched it off one by one and fell back to the built-in picker until version 4.", "after_label": "last hour"}, {"kind": "box_large", "name": "Large carton", "live_m": null, "program": null, "bins": [{"m": 15, "n": 110, "ft": 51.8, "ci": [42.6, 60.9], "after": false}, {"m": 45, "n": 50, "ft": 58.0, "ci": [44.2, 70.6], "after": false}, {"m": 75, "n": 98, "ft": 57.1, "ci": [47.3, 66.5], "after": false}, {"m": 105, "n": 86, "ft": 51.2, "ci": [40.8, 61.4], "after": false}, {"m": 135, "n": 97, "ft": 59.8, "ci": [49.8, 69.0], "after": false}, {"m": 165, "n": 71, "ft": 66.2, "ci": [54.6, 76.1], "after": false}, {"m": 195, "n": 79, "ft": 55.7, "ci": [44.7, 66.1], "after": false}, {"m": 225, "n": 98, "ft": 56.1, "ci": [46.3, 65.5], "after": false}, {"m": 255, "n": 74, "ft": 60.8, "ci": [49.4, 71.1], "after": false}, {"m": 285, "n": 74, "ft": 51.4, "ci": [40.2, 62.4], "after": false}, {"m": 315, "n": 97, "ft": 58.8, "ci": [48.8, 68.0], "after": false}, {"m": 345, "n": 94, "ft": 55.3, "ci": [45.3, 65.0], "after": false}, {"m": 375, "n": 74, "ft": 68.9, "ci": [57.7, 78.3], "after": false}, {"m": 405, "n": 110, "ft": 59.1, "ci": [49.7, 67.8], "after": false}, {"m": 435, "n": 86, "ft": 59.3, "ci": [48.7, 69.1], "after": false}, {"m": 465, "n": 71, "ft": 62.0, "ci": [50.3, 72.4], "after": false}], "before": {"n": 689, "ft": 56.6, "ci": [52.9, 60.3], "picked": 81.3}, "after": {"n": 680, "ft": 59.3, "ci": [55.5, 62.9], "picked": 82.5}, "earlier": [], "before_note": "The agents tried three times and did not get a program through their own test and review, so the built-in picker stayed: shown as the floor's own drift.", "ctl_short": "agents tried, no fix passed their tests"}, {"kind": "polybag", "name": "Crumpled polybag", "live_m": null, "program": null, "bins": [{"m": 15, "n": 88, "ft": 37.5, "ci": [28.1, 47.9], "after": false}, {"m": 45, "n": 52, "ft": 30.8, "ci": [19.9, 44.3], "after": false}, {"m": 75, "n": 86, "ft": 29.1, "ci": [20.5, 39.4], "after": false}, {"m": 105, "n": 84, "ft": 36.9, "ci": [27.4, 47.6], "after": false}, {"m": 135, "n": 86, "ft": 34.9, "ci": [25.7, 45.4], "after": false}, {"m": 165, "n": 62, "ft": 37.1, "ci": [26.2, 49.5], "after": false}, {"m": 195, "n": 69, "ft": 50.7, "ci": [39.2, 62.2], "after": false}, {"m": 225, "n": 98, "ft": 31.6, "ci": [23.3, 41.4], "after": false}, {"m": 255, "n": 79, "ft": 41.8, "ci": [31.5, 52.8], "after": false}, {"m": 285, "n": 81, "ft": 42.0, "ci": [31.8, 52.8], "after": false}, {"m": 315, "n": 84, "ft": 29.8, "ci": [21.0, 40.2], "after": false}, {"m": 345, "n": 77, "ft": 31.2, "ci": [21.9, 42.2], "after": false}, {"m": 375, "n": 65, "ft": 27.7, "ci": [18.3, 39.6], "after": false}, {"m": 405, "n": 73, "ft": 32.9, "ci": [23.2, 44.3], "after": false}, {"m": 435, "n": 91, "ft": 39.6, "ci": [30.1, 49.8], "after": false}, {"m": 465, "n": 62, "ft": 37.1, "ci": [26.2, 49.5], "after": false}], "before": {"n": 625, "ft": 35.8, "ci": [32.2, 39.7], "picked": 89.3}, "after": {"n": 612, "ft": 35.5, "ci": [31.8, 39.3], "picked": 88.9}, "earlier": [], "before_note": "No case opened for it this shift: shown as the floor's own drift.", "ctl_short": "no agent program: the floor on its own"}], "v12": null, "foot": "Recording 20261214-004733-ecommerce; clock times are the QNX host's (Pacific). Every pick of the item in the window counts, whichever program the arm used. Simulated world: results of our control software, not of real robots.", "short": "Eight hours on QNX, nobody stepping in: first-try picks of each item, every 30 minutes.", "footshort": "Our software on QNX 8.0 (virtual machine); warehouse and physics simulated."}, {"run": "20261213-173702-int1", "start": "17:37", "start_iso": "2026-12-13T17:37:02", "end_m": 365.7, "items": [{"kind": "lean_panel", "name": "Steel panel leaning on its edge", "live_m": 121.4, "program": "lean_panel_v11", "bins": [{"m": 15, "n": 119, "ft": 30.3, "ci": [22.7, 39.0], "after": false}, {"m": 45, "n": 77, "ft": 26.0, "ci": [17.5, 36.7], "after": false}, {"m": 75, "n": 156, "ft": 25.0, "ci": [18.9, 32.3], "after": false}, {"m": 105, "n": 128, "ft": 28.1, "ci": [21.1, 36.5], "after": false}, {"m": 135, "n": 154, "ft": 72.7, "ci": [65.2, 79.1], "after": true}, {"m": 165, "n": 153, "ft": 60.1, "ci": [52.2, 67.5], "after": true}, {"m": 195, "n": 143, "ft": 49.7, "ci": [41.6, 57.7], "after": true}, {"m": 225, "n": 159, "ft": 61.0, "ci": [53.3, 68.2], "after": true}, {"m": 255, "n": 143, "ft": 65.0, "ci": [56.9, 72.4], "after": true}, {"m": 285, "n": 130, "ft": 61.5, "ci": [53.0, 69.5], "after": true}, {"m": 315, "n": 146, "ft": 64.4, "ci": [56.3, 71.7], "after": true}, {"m": 345, "n": 162, "ft": 53.1, "ci": [45.4, 60.6], "after": true}, {"m": 375, "n": 30, "ft": 60.0, "ci": [42.3, 75.4], "after": true}], "before": {"n": 480, "ft": 27.3, "ci": [23.5, 31.4], "picked": 89.2}, "after": {"n": 1220, "ft": 60.9, "ci": [58.1, 63.6], "picked": 94.0}, "earlier": [], "before_note": "Before: the built-in picker."}, {"kind": "shaft", "name": "Gear shaft", "live_m": 108.5, "program": "shaft_v9", "bins": [{"m": 15, "n": 31, "ft": 22.6, "ci": [11.4, 39.8], "after": false}, {"m": 45, "n": 23, "ft": 65.2, "ci": [44.9, 81.2], "after": false}, {"m": 75, "n": 51, "ft": 31.4, "ci": [20.3, 45.0], "after": false}, {"m": 105, "n": 47, "ft": 40.4, "ci": [27.6, 54.7], "after": false}, {"m": 135, "n": 30, "ft": 66.7, "ci": [48.8, 80.8], "after": true}, {"m": 165, "n": 43, "ft": 65.1, "ci": [50.2, 77.6], "after": true}, {"m": 195, "n": 29, "ft": 69.0, "ci": [50.8, 82.7], "after": true}, {"m": 225, "n": 43, "ft": 60.5, "ci": [45.6, 73.6], "after": true}, {"m": 255, "n": 50, "ft": 64.0, "ci": [50.1, 75.9], "after": true}, {"m": 285, "n": 34, "ft": 61.8, "ci": [45.0, 76.1], "after": true}, {"m": 315, "n": 27, "ft": 55.6, "ci": [37.3, 72.4], "after": true}, {"m": 345, "n": 47, "ft": 63.8, "ci": [49.5, 76.0], "after": true}, {"m": 375, "n": 12, "ft": 66.7, "ci": [39.1, 86.2], "after": true}], "before": {"n": 124, "ft": 31.5, "ci": [23.9, 40.1], "picked": 84.7}, "after": {"n": 343, "ft": 63.6, "ci": [58.3, 68.5], "picked": 98.3}, "earlier": [{"m": 34.0, "name": "v8"}], "before_note": "Before: the built-in picker, and the agents' first try shaft_v8 at 18:11 (16 picks)."}, {"kind": "parts_bag", "name": "Bag of loose parts", "live_m": 250.4, "program": "parts_bag_v8", "bins": [{"m": 15, "n": 44, "ft": 13.6, "ci": [6.4, 26.7], "after": false}, {"m": 45, "n": 22, "ft": 4.5, "ci": [0.8, 21.8], "after": false}, {"m": 75, "n": 29, "ft": 17.2, "ci": [7.6, 34.5], "after": false}, {"m": 105, "n": 29, "ft": 3.4, "ci": [0.6, 17.2], "after": false}, {"m": 135, "n": 43, "ft": 2.3, "ci": [0.4, 12.1], "after": false}, {"m": 165, "n": 36, "ft": 5.6, "ci": [1.5, 18.1], "after": false}, {"m": 195, "n": 37, "ft": 2.7, "ci": [0.5, 13.8], "after": false}, {"m": 225, "n": 39, "ft": 7.7, "ci": [2.7, 20.3], "after": false}, {"m": 255, "n": 32, "ft": 25.0, "ci": [13.3, 42.1], "after": true}, {"m": 285, "n": 39, "ft": 41.0, "ci": [27.1, 56.6], "after": true}, {"m": 315, "n": 36, "ft": 38.9, "ci": [24.8, 55.1], "after": true}, {"m": 345, "n": 36, "ft": 25.0, "ci": [13.8, 41.1], "after": true}, {"m": 375, "n": 11, "ft": 36.4, "ci": [15.2, 64.6], "after": true}], "before": {"n": 287, "ft": 7.0, "ci": [4.6, 10.5], "picked": 63.4}, "after": {"n": 146, "ft": 34.9, "ci": [27.7, 43.0], "picked": 63.7}, "earlier": [{"m": 14.2, "name": "v5"}, {"m": 55.2, "name": "v6"}, {"m": 98.4, "name": "v7"}], "before_note": "Before: the agents' earlier programs v5, v6 and v7 (18:51, 19:32, 21:15), which did not fix it; v8 did."}, {"kind": "wiring_harness", "name": "Wiring harness in a bag", "live_m": null, "program": null, "bins": [{"m": 15, "n": 87, "ft": 10.3, "ci": [5.5, 18.5], "after": false}, {"m": 45, "n": 71, "ft": 21.1, "ci": [13.2, 32.0], "after": false}, {"m": 75, "n": 94, "ft": 9.6, "ci": [5.1, 17.2], "after": false}, {"m": 105, "n": 111, "ft": 10.8, "ci": [6.3, 18.0], "after": false}, {"m": 135, "n": 94, "ft": 19.1, "ci": [12.5, 28.3], "after": false}, {"m": 165, "n": 95, "ft": 10.5, "ci": [5.8, 18.3], "after": false}, {"m": 195, "n": 92, "ft": 21.7, "ci": [14.5, 31.2], "after": false}, {"m": 225, "n": 123, "ft": 18.7, "ci": [12.8, 26.5], "after": false}, {"m": 255, "n": 97, "ft": 15.5, "ci": [9.6, 24.0], "after": false}, {"m": 285, "n": 92, "ft": 8.7, "ci": [4.5, 16.2], "after": false}, {"m": 315, "n": 116, "ft": 19.0, "ci": [12.9, 27.0], "after": false}, {"m": 345, "n": 72, "ft": 16.7, "ci": [9.8, 26.9], "after": false}, {"m": 375, "n": 26, "ft": 26.9, "ci": [13.7, 46.1], "after": false}], "before": {"n": 552, "ft": 13.2, "ci": [10.7, 16.3], "picked": 100.0}, "after": {"n": 618, "ft": 17.3, "ci": [14.5, 20.5], "picked": 99.8}, "earlier": [], "before_note": "", "ctl_short": "no agent program: the floor on its own"}], "v12": {"m": 347.1, "note": "lean_panel_v12 replaced v11 at 23:24; on the floor it did worse (52% first try on 98 picks vs 78% for v11's own picks)"}, "label": "Earlier run, car-parts floor", "lead": "One recorded run of our software on QNX 8.0 (virtual machine), 6 h 6 min, 60 robots, 8 arms; warehouse, items and physics simulated. When an arm kept failing an item, an engineer agent wrote a new pick program, a reviewer agent checked it, and it went live on QNX.", "foot": "Recording 20261213-173702-int1; clock times are the QNX host's (Pacific). Every pick of the item in the window counts, whichever program the arm used: after a program goes live, some picks still fall back to the built-in picker when the program answers late. lean_panel_v12 replaced v11 at 23:24; on the floor it did worse (52% first try on 98 picks vs 78% for v11's own picks). Simulated world: results of our control software, not of real robots.", "short": "An earlier run on QNX, car-parts floor: first-try picks of each item, every 30 minutes.", "footshort": "Our software on QNX 8.0 (virtual machine); warehouse and physics simulated."}]; let D = SETS[0];
  const box = document.getElementById('ag-results'); if (!box) return;
  const W=560,H=200,L=40,R=12,T=14,B=26, X=m=>L+(W-L-R)*m/D.end_m, Y=v=>T+(H-T-B)*(1-v/100);
  const clock=m=>{const t=new Date(new Date(D.start_iso).getTime()+m*60000);return String(t.getHours()).padStart(2,'0')+':'+String(t.getMinutes()).padStart(2,'0')};
  const tip=document.createElement('div'); tip.className='res-tip'; document.body.appendChild(tip);
  const show=(e,h)=>{tip.innerHTML=h;tip.style.opacity=1;tip.style.left=(e.clientX+12)+'px';tip.style.top=(e.clientY+12)+'px'}, hide=()=>{tip.style.opacity=0};
  const draw=()=>{ let html=`<div class="res-head"><h2>What the AI agents fixed on the QNX floor</h2><div class="res-tabs">${SETS.map((s,k)=>`<button data-s="${k}" class="${s===D?'sel':''}">${s.label}</button>`).join('')}</div><p>${D.short}</p>
  <div class="res-legend"><span><i class="res-k-b"></i>built-in picker or earlier attempts</span><span><i class="res-k-a"></i>with the agents' programs</span><span><i class="res-k-l"></i>program live on QNX</span></div></div><div class="res-grid n${D.items.length}">`;
  for(const it of D.items){
    const ctl=it.live_m==null;
    html+=`<div class="res-card"><h3>${it.name}</h3>`+(ctl? `<div class="res-big"><span class="res-n">${Math.round(it.before.ft)}% → ${Math.round(it.after.ft)}%</span></div><div class="res-lbl">${it.ctl_short||'no agent program: the floor on its own'}</div>`
      : `<div class="res-big"><span class="res-a">${Math.round(it.before.ft)}%</span><span class="res-arr">→</span><span class="res-b">${Math.round(it.after.ft)}%</span><span class="res-lbl">first try${it.after_label?' · before → '+it.after_label:''}</span></div><details class="res-more"><summary>details</summary>${it.before.n} picks before, ${it.after.n} after · 95% ranges ${it.before.ci[0]}–${it.before.ci[1]}% and ${it.after.ci[0]}–${it.after.ci[1]}% · picked in the end ${it.before.picked}% → ${it.after.picked}%<br>${it.before_note||''}</details>`);
    let s=`<svg viewBox="0 0 ${W} ${H}" role="img" aria-label="${it.name}: first try every 30 minutes"><g class="res-ax">`;
    for(const v of [0,25,50,75,100]) s+=`<line x1="${L}" x2="${W-R}" y1="${Y(v)}" y2="${Y(v)}"/><text x="${L-6}" y="${Y(v)+4}" text-anchor="end">${v}%</text>`;
    for(let m=0;m<=D.end_m;m+=60) s+=`<text x="${X(m)}" y="${H-7}" text-anchor="middle">${clock(m)}</text>`;
    s+=`</g>`;
    if(!ctl){ s+=`<line class="res-live" x1="${X(it.live_m)}" x2="${X(it.live_m)}" y1="${T-4}" y2="${H-B}"/><text class="res-livet" x="${X(it.live_m)+5}" y="${T+6}">${it.program} live ${clock(it.live_m)}</text>`;
      for(const e of it.earlier) s+=`<line class="res-early" x1="${X(e.m)}" x2="${X(e.m)}" y1="${H-B-34}" y2="${H-B}"/><text class="res-earlyt" x="${X(e.m)}" y="${H-B-38}" text-anchor="middle">${e.name}</text>`;
      if(it.kind==='lean_panel' && D.v12) s+=`<line class="res-v12" x1="${X(D.v12.m)}" x2="${X(D.v12.m)}" y1="${T+16}" y2="${H-B}"/><text class="res-v12t" x="${X(D.v12.m)-5}" y="${T+26}" text-anchor="end">v12 ${clock(D.v12.m)}</text>`; }
    const p=it.bins.map(b=>[X(b.m),Y(b.ft),b]);
    for(let i=1;i<p.length;i++) s+=`<line class="${(p[i][2].after&&!ctl)?'res-la':'res-lb'}" x1="${p[i-1][0]}" y1="${p[i-1][1]}" x2="${p[i][0]}" y2="${p[i][1]}"/>`;
    p.forEach(([x,y,b],i)=>{ s+=`<circle class="${(b.after&&!ctl)?'res-da':'res-db'}" cx="${x}" cy="${y}" r="4.5"/><rect data-k="${it.kind}" data-i="${i}" x="${x-14}" y="${T}" width="28" height="${H-T-B}" fill="transparent"/>`; });
    s+=`</svg>`;
    const rows=it.bins.map(b=>`<tr><td>${clock(b.m-15)}–${clock(b.m+15)}</td><td>${b.n}</td><td>${b.ft}%</td><td>${b.ci[0]}–${b.ci[1]}%</td></tr>`).join('');
    html+=s+`<details><summary>Table</summary><table class="res-t"><tr><th>window</th><th>picks</th><th>first try</th><th>95% range</th></tr>${rows}</table></details></div>`;
  }
  html+=`</div><p class="res-foot">${D.footshort}</p>`;
  box.innerHTML=html;
  box.querySelectorAll('.res-tabs button').forEach(b=>b.addEventListener('click',()=>{D=SETS[+b.dataset.s];draw();}));
  box.querySelectorAll('rect[data-i]').forEach(r=>{const it=D.items.find(x=>x.kind===r.dataset.k), b=it.bins[+r.dataset.i];
    r.addEventListener('mousemove',e=>show(e,`<b>${it.name}</b><br>${clock(b.m-15)}–${clock(b.m+15)}: ${b.ft}% first try<br>${b.n} picks · 95% range ${b.ci[0]}–${b.ci[1]}%`)); r.addEventListener('mouseleave',hide);}); };
  const want=new URLSearchParams(location.search).get('replay')||''; D=SETS.find(s=>want.startsWith(s.run))||SETS[0]; draw();
})();
/* Analyze (Fable, owner "you fix the damn analyze"): the development rounds (#si) fold to one line; open on click */
(function () {
  const fix = () => { const si = document.getElementById('si'); if (!si || si.dataset.fold) return; si.dataset.fold = '1';
    const h = si.querySelector('#si-title'); if (!h) return; h.classList.add('si-fold-h'); h.title = 'show or hide';
    const sm = document.createElement('small'); sm.className = 'si-fold-note'; sm.textContent = ' development simulation, round by round (not the QNX floor) · show'; h.append(sm);
    h.addEventListener('click', () => { si.classList.toggle('open'); sm.textContent = ' development simulation, round by round (not the QNX floor) · ' + (si.classList.contains('open') ? 'hide' : 'show'); }); };
  fix(); setInterval(fix, 2000);
})();
/* ---- end Agents results (Fable) */


// ===== qnx2 Dec 14 (owner): agent threads on the Agents page + tote card link to the thread. Self-contained; reads window.__VERRA_S only. =====
// SPDX-License-Identifier: MIT
// Verra agent threads (owner Dec 14): one thread per problem, every agent's work on it in time order -
// the watcher that opened it, the engineer's words, actions, code and tests, the reviewer's review, going live, the retry.
// Reads the cases app.js already holds (window.__VERRA_S.cases); writes nothing back. Click a thread: it opens here and
// the case card below shows the same case (window.verra.caseView).
(function () {
  const ROLE = {
    watcher: { name: "Watcher", ch: "W" }, analyst: { name: "Analyst agent", ch: "A" },
    engineer: { name: "Engineer agent", ch: "E" }, reviewer: { name: "Reviewer agent", ch: "R" }, floor: { name: "QNX floor", ch: "Q" }, test: { name: "Test run (simulation)", ch: "T" },
  };
  const VT = { open: null, sig: "", built: false, stick: true };
  const S = () => window.__VERRA_S || {};
  const scrub = (s) => String(s == null ? "" : s).replace(/\S*(claude-\d+|awsmsp|\/home\/|\/tmp\/)\S*/g, "…");
  const esc = (s) => scrub(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" })[c]);
  const cap = (s) => s ? s.charAt(0).toUpperCase() + s.slice(1) : s;
  const kindName = (k) => String(k || "").replace(/_/g, " ");

  function fmtT(sec) { sec = Math.max(0, Math.round(sec)); const m = Math.floor(sec / 60), s = sec % 60; return m + ":" + String(s).padStart(2, "0"); }
  function clockOf(rx) {                // same rule as app.js clockOf: wall clock when the run start is known, else run time
    const st = S(); if (!rx || !st.t0rx) return "";
    return st.runStartMs ? new Date(st.runStartMs + (rx - st.t0rx) / 1e6).toTimeString().slice(0, 8) : fmtT((rx - st.t0rx) / 1e9);
  }
  function dur(sec) { return !(sec >= 0) ? "" : sec >= 3600 ? Math.floor(sec / 3600) + " h " + Math.round(sec % 3600 / 60) + " min" : sec >= 60 ? Math.round(sec / 60) + " min" : Math.round(sec) + " s"; }
  function asList(v) {
    if (Array.isArray(v)) return v; if (v == null) return [];
    try { const j = JSON.parse(String(v).replace(/'/g, '"')); if (Array.isArray(j)) return j; } catch (e) { /* plain text */ }
    return [String(v)];
  }

  // ---------- small markdown: code fences, tables, headings, bullets, bold, inline code (text is escaped first)
  function md(t) {
    const out = []; const L = String(t || "").split("\n"); let i = 0;
    const inl = (s) => esc(s).replace(/`([^`]+)`/g, "<code>$1</code>").replace(/\*\*([^*]+)\*\*/g, "<b>$1</b>");
    while (i < L.length) {
      const l = L[i];
      if (/^```/.test(l)) { const b = []; i++; while (i < L.length && !/^```/.test(L[i])) b.push(L[i++]); i++; out.push("<pre>" + esc(b.join("\n")) + "</pre>"); continue; }
      if (/^\s*\|/.test(l)) { const rows = []; while (i < L.length && /^\s*\|/.test(L[i])) rows.push(L[i++]);
        const cells = (r) => r.trim().replace(/^\||\|$/g, "").split("|").map((c) => c.trim());
        const body = rows.filter((r) => !/^\s*\|[\s:|-]+\|\s*$/.test(r));
        out.push("<table>" + body.map((r, k) => "<tr>" + cells(r).map((c) => (k ? "<td>" : "<th>") + inl(c) + (k ? "</td>" : "</th>")).join("") + "</tr>").join("") + "</table>"); continue; }
      if (/^#{1,4}\s/.test(l)) { out.push("<h4>" + inl(l.replace(/^#+\s*/, "")) + "</h4>"); i++; continue; }
      if (/^\s*([-*]|\d+\.)\s/.test(l)) { const b = []; while (i < L.length && /^\s*([-*]|\d+\.)\s/.test(L[i])) b.push(L[i++].replace(/^\s*([-*]|\d+\.)\s/, ""));
        out.push("<ul>" + b.map((x) => "<li>" + inl(x) + "</li>").join("") + "</ul>"); continue; }
      if (!l.trim()) { i++; continue; }
      const p = []; while (i < L.length && L[i].trim() && !/^(```|\s*\||#{1,4}\s|\s*([-*]|\d+\.)\s)/.test(L[i])) p.push(L[i++]);
      out.push("<p>" + inl(p.join(" ")) + "</p>");
    }
    return out.join("");
  }

  // ---------- one case -> thread items {rx, who, type, html}
  function joinParts(evs, stage, keyOf) {   // multi-part texts (draft, analysis, review_text): part 1 starts a new text, later parts join it
    const out = [], cur = new Map();
    for (const e of evs) { if (e.stage !== stage) continue; const k = keyOf(e), pt = +e.part || 1; let x = cur.get(k);
      if (!x || pt === 1 || x.parts[pt - 1] != null) { x = { rx: e.rx, e, parts: [] }; cur.set(k, x); out.push(x); }
      x.parts[pt - 1] = e.text || ""; }
    return out.map((x) => Object.assign(x, { text: x.parts.join(""), have: x.parts.filter((p) => p != null).length, need: +x.e.parts || 1 }));
  }
  function testWhy(w) {                  // owner Dec 14: numbers only, "done X% vs Y%"
    const m = /finished (\d+)% of lines, the control finishes (\d+)%/.exec(String(w || ""));
    return m ? " · done " + m[1] + "% vs " + m[2] + "% for the program in use" : /too slow|late|budget/.test(String(w || "")) ? " · answered too slowly" : "";
  }
  function threadItems(c) {
    const ev = c.events || [], it = [], o = ev.find((e) => e.stage === "opened") || {};
    const evd = ev.find((e) => e.stage === "evidence") || {}; if (o.cell == null && evd.cell != null) o.cell = evd.cell;
    const add = (rx, who, type, html) => it.push({ rx: rx || 0, who, type, html });
    const arm = (n) => n != null && n !== "" ? "arm " + (+n + 1) : "an arm";
    for (const e of ev) {
      switch (e.stage) {
        case "on_duty": add(e.rx, "watcher", "msg", md(cap(e.text || "on duty"))); break;
        case "report": add(e.rx, "analyst", "msg", md(e.text)); break;
        case "evidence": { const cs = asList(e.causes);
          add(e.rx, "watcher", "msg", "<p>Evidence from " + esc(arm(e.cell)) + (e.lines != null ? " (" + esc(e.lines) + " log lines)" : "") + ":</p>" + (cs.length ? "<ul>" + cs.slice(0, 6).map((x) => "<li>" + esc(x) + "</li>").join("") + "</ul>" : "")); break; }
        case "opened": if (e.cell == null && evd.cell != null) e = Object.assign({}, e, { cell: evd.cell });
          add(e.rx, "watcher", "msg", "<p><b>" + esc(cap(arm(e.cell))) + " could not pick " + esc(kindName(e.kind)) + "</b> with the " + esc(e.skill === "builtin" ? "built-in program" : (e.skill || "program")) +
          (e.shelved != null ? "; " + esc(e.shelved) + " tote" + (+e.shelved === 1 ? "" : "s") + " put on the problem shelf" : "") + ". Case opened, engineer called.</p>"); break;
        case "writing": add(e.rx, "engineer", "mark", "starts writing a fix" + (e.attempt ? " · attempt " + esc(e.attempt) : "")); break;
        case "gate": { const ok = e.pass === true || e.pass === "True";
          add(e.rx, "test", ok ? "pass" : "fail", "<b>Test " + (e.try ? esc(e.try) : "") + ": " + (ok ? "better" : "not better") + "</b>" + testWhy(e.why)); break; }
        case "tool": { let t = e.tool; try { t = typeof t === "string" ? JSON.parse(t.replace(/'/g, '"')) : t; } catch (x) { /* text */ }
          add(e.rx, "engineer", "mark", "designed a tool: <b>" + esc(t && t.name || "tool") + "</b>" + (t && typeof t === "object" ? " · " + esc(Object.entries(t).filter(([k]) => k !== "name").map(([k, v]) => k.replace(/_/g, " ") + " " + v).join(", ")) : "")); break; }
        case "facts": add(e.rx, "engineer", "msg", (e.cause ? "<p><b>Cause.</b> " + esc(e.cause) + "</p>" : "") + (e.fix ? "<p><b>Fix.</b> " + esc(e.fix) + "</p>" : "")); break;
        case "review": if (e.state === "reading") add(e.rx, "reviewer", "mark", "reading the program" + (e.attempt ? " · attempt " + esc(e.attempt) : ""));
          else add(e.rx, "reviewer", e.state === "approve" ? "pass" : "fail", "<b>" + (e.state === "approve" ? "Approved" : e.state === "veto" ? "Sent back" : esc(e.state)) + "</b>" + (e.why ? " · " + esc(e.why) : "")); break;
        case "deploy": add(e.rx, "floor", "pass", "<b>Live on QNX: " + esc(e.name) + "</b>" + (e.lines ? " · " + esc(e.lines) + " lines of C" : "") + (e.built_qnx === true || e.built_qnx === "True" ? ", built for QNX" : "") + (e.replaces ? " · replaces " + esc(e.replaces === "builtin" ? "the built-in program" : e.replaces) : "")); break;
        case "verify": add(e.rx, "watcher", "msg", "<p>" + esc(cap(e.state || "sent the shelved totes back")) + "</p>"); break;
        case "retry": { const ok = e.ok === true || e.ok === "True", no = e.ok === false || e.ok === "False";
          add(e.rx, "floor", ok ? "pass" : no ? "fail" : "mark", "<b>Tote " + esc(e.tote) + " back at " + esc(arm(e.arm)) + ": " + (ok ? "picked" : no ? "not picked" : "on its way") + "</b>" + (e.tries != null ? " · " + esc(e.tries) + " tr" + (+e.tries === 1 ? "y" : "ies") : "") + (e.tool ? " · tool " + esc(e.tool) : "") + (e.program ? " · " + esc(e.program) : "")); break; }
        case "closed": add(e.rx, "floor", "pass", "<b>Case closed: fixed" + (e.seconds ? " in " + dur(+e.seconds) : "") + "</b>" + (e.why ? " · " + esc(e.why) : "")); break;
        case "failed": add(e.rx, "floor", "fail", "<b>Case ended: not fixed</b>" + (e.why ? " · " + esc(e.why) : "")); break;
      }
    }
    for (const d of joinParts(ev, "draft", (e) => e.file || "")) {
      const first = (d.text.match(/^\/\*\s*([^\n]*)/) || [])[1] || "";
      add(d.rx, "engineer", "code", "<details><summary>wrote <b>" + esc(d.e.file || "code") + "</b>" + (d.e.lines ? " · " + esc(d.e.lines) + " lines" : "") + (first ? " · " + esc(first.replace(/\*\/\s*$/, "")) : "") + (d.have < d.need ? " · " + d.have + " of " + d.need + " parts so far" : "") + "</summary><pre>" + esc(d.text) + "</pre></details>");
    }
    for (const a of joinParts(ev, "analysis", () => "")) add(a.rx, "engineer", "msg", md(a.text));
    for (const r of joinParts(ev, "review_text", () => "")) add(r.rx, "reviewer", "msg", md(r.text));
    for (const s of c.say || []) {
      const t = String(s.text || ""), who = ROLE[s.role] ? s.role : "engineer";
      if (/^\s*\[/.test(t)) add(s.rx, who, "act", esc(t.trim().replace(/^\[|\]$/g, "").replace(/(?:\/[\w.@-]+)+\/([\w.@-]+)/g, "$1")));
      else add(s.rx, who, "msg", md(t));
    }
    it.sort((a, b) => a.rx - b.rx);
    return it;
  }

  function failWord(why) {               // owner Dec 14: short, no test-run talk
    const w = String(why || "");
    return /veto/.test(w) ? "reviewer said no" : /shelved totes picked|not retried/.test(w) ? "live, did not pick the totes" : "no better program found";
  }
  function caseMeta(id, c) {
    const ev = c.events || [], o = Object.assign({}, ev.find((e) => e.stage === "opened") || {});
    const evd = ev.find((e) => e.stage === "evidence"); if (o.cell == null && evd && evd.cell != null) o.cell = evd.cell;
    const end = ev.find((e) => e.stage === "closed" || e.stage === "failed"), last = ev[ev.length - 1] || {};
    const says = (c.say || []), lastRx = Math.max(last.rx || 0, ...(says.length ? [says[says.length - 1].rx || 0] : [0]));
    const who = new Set(); if (ev.some((e) => ["opened", "evidence", "verify", "on_duty"].includes(e.stage))) who.add("watcher");
    for (const s of says) if (ROLE[s.role]) who.add(s.role);
    if (ev.some((e) => ["writing", "draft", "analysis", "facts", "tool"].includes(e.stage))) who.add("engineer");
    if (ev.some((e) => e.stage === "review" || e.stage === "review_text")) who.add("reviewer");
    if (ev.some((e) => e.stage === "report")) who.add("analyst");
    if (ev.some((e) => e.stage === "gate")) who.add("test");
    const tests = ev.filter((e) => e.stage === "gate").length, words = says.filter((s) => !/^\s*\[/.test(s.text || "")).length;
    const floorWatch = id === "analyst" || id === "watch";
    const title = floorWatch ? (id === "analyst" ? "Floor reports" : "Floor watch") : cap(kindName(o.kind || String(id).replace(/^\d+-/, ""))) + (o.cell != null ? " · arm " + (+o.cell + 1) : "");
    const stageWord = { opened: "case opened", evidence: "case opened", writing: "engineer writing", draft: "engineer writing code", gate: "testing", tool: "engineer building a tool", analysis: "engineer explaining", facts: "engineer explaining",
      review: "reviewer checking", review_text: "reviewer writing", deploy: "going live on QNX", verify: "tote back at the arm", retry: "tote back at the arm" };
    const state = floorWatch ? "watch" : !end ? "live" : end.stage === "closed" ? "fixed" : "failed";
    const sub = state === "live" ? "now: " + (stageWord[last.stage] || last.stage || "working") : state === "fixed" ? "fixed" + (end.seconds ? " in " + dur(+end.seconds) : "") : state === "failed" ? failWord(end.why) : "";
    return { id, title, state, sub, who: [...who], tests, words, lastRx, t0: (o.rx || (ev[0] || {}).rx || 0) };
  }

  // ---------- DOM
  function css() {

  }
  function build() {
    const host = document.getElementById("m-engineer"); if (!host) return false;   // owner Dec 14: threads under Engineer
    const pb = probBuild();
    css(); const box = document.createElement("section"); box.className = "card"; box.id = "vt";
    box.innerHTML = '<div class="vt-h"><h3>Agent threads</h3><span class="note">Click a problem to see every agent\'s work on it.</span></div><ul class="vt-list" id="vt-list"></ul>';
    pb ? pb.after(box) : host.prepend(box);
    VT.built = true; return true;
  }
  function avatar(who) { const r = ROLE[who] || ROLE.engineer; const s = document.createElement("span"); s.className = "vt-av " + who; s.textContent = r.ch; s.title = r.name; return s; }

  function lastLine(c) {
    const says = (c.say || []).filter((s) => !/^\s*\[/.test(s.text || "")); const s = says[says.length - 1];
    if (s) return (ROLE[s.role] || {}).name.replace(" agent", "") + ": " + String(s.text).replace(/[#*`|]/g, "").replace(/\s+/g, " ").slice(0, 160);
    const e = (c.events || []).slice(-1)[0]; return e ? String(e.text || e.why || e.state || e.stage || "").replace(/\s+/g, " ").slice(0, 160) : "";
  }

  function renderThread(c, el, was) {
    const items = threadItems(c); const keepOpen = was ? was.open : new Set(); let prev = null;
    if (!items.length) { el.innerHTML = '<div class="vt-empty">No agent has written in this thread yet.</div>'; return; }
    items.forEach((x, n) => {
      const row = document.createElement("div"); const cont = prev && prev.who === x.who && x.rx - prev.rx < 120e9 && x.type !== "mark" && prev.type !== "mark";
      row.className = "vt-i" + (cont ? " cont" : "") + (x.type === "pass" ? " vt-pass" : x.type === "fail" ? " vt-fail" : "");
      const b = document.createElement("div"); b.className = "vt-b";
      if (!cont) b.insertAdjacentHTML("beforeend", '<div class="vt-by">' + esc((ROLE[x.who] || ROLE.engineer).name) + "<span>" + esc(clockOf(x.rx)) + "</span></div>");
      if (x.type === "act") b.insertAdjacentHTML("beforeend", '<div class="vt-act">→ ' + x.html + "</div>");
      else if (x.type === "mark" || x.type === "pass" || x.type === "fail") b.insertAdjacentHTML("beforeend", '<div class="vt-mark">' + x.html + "</div>");
      else b.insertAdjacentHTML("beforeend", x.html);
      for (const d of b.querySelectorAll("details")) { d.dataset.k = "d" + n; if (keepOpen.has(d.dataset.k)) d.open = true; }
      row.append(avatar(x.who), b); el.append(row); prev = x;
    });
    if (!was || was.bottom || VT.stick) el.scrollTop = el.scrollHeight; else el.scrollTop = was.top; VT.stick = false;
  }

  function render() {
    const st = S(), cases = st.cases || {}, list = document.getElementById("vt-list"); if (!list) return;
    const sig = Object.entries(cases).map(([k, c]) => k + ":" + (c.events || []).length + "/" + (c.say || []).length).join("|") + "#" + VT.open + "#" + (st.runStartMs ? 1 : 0);
    if (sig === VT.sig) return; VT.sig = sig;
    const metas = Object.entries(cases).filter(([, c]) => (c.events || []).length || (c.say || []).length).map(([k, c]) => caseMeta(k, c));
    const rank = { live: 0, watch: 2, fixed: 1, failed: 1 };
    metas.sort((a, b) => (rank[a.state] - rank[b.state]) || (b.lastRx - a.lastRx));
    const sc = {}; for (const t of list.querySelectorAll(".vt-thread")) sc[t.dataset.id] = { top: t.scrollTop, bottom: t.scrollHeight - t.scrollTop - t.clientHeight < 40, open: new Set([...t.querySelectorAll("details[open]")].map((d) => d.dataset.k)) };
    list.textContent = "";
    if (!metas.length) { list.innerHTML = '<li class="vt-empty">No agent thread yet. Threads appear when an agent starts work on a problem.</li>'; return; }
    const shown = metas.filter((m) => m.state === "live" || m.state === "fixed" || m.id === VT.open), rest = metas.length - shown.length;
    for (const m of (VT.more ? metas : shown)) {
      const li = document.createElement("li"); li.className = "vt-row vt-s-" + m.state + (VT.open === m.id ? " open" : "");
      const dot = document.createElement("span"); dot.className = "vt-dot";
      const t = document.createElement("div"); t.className = "vt-t"; t.textContent = m.title; const sm = document.createElement("small"); sm.textContent = m.sub; t.append(sm);
      const who = document.createElement("div"); who.className = "vt-who"; for (const w of m.who) who.append(avatar(w));
      const n = document.createElement("div"); n.className = "vt-n"; n.textContent = (m.words ? m.words + " messages" : "") + (m.tests ? " · " + m.tests + " test" + (m.tests === 1 ? "" : "s") : "") + (m.lastRx ? " · " + clockOf(m.lastRx).slice(0, 5) : "");
      li.append(dot, t, who, n);
      li.addEventListener("click", () => {
        VT.open = VT.open === m.id ? null : m.id; VT.stick = true; VT.sig = ""; render();
        if (VT.open && m.state !== "watch" && window.verra && window.verra.caseView) { try { window.verra.caseView(m.id); } catch (e) { /* case card is optional */ } }
      });
      list.append(li);
      if (VT.open === m.id) {
        const th = document.createElement("li"); th.className = "vt-thread"; th.dataset.id = m.id; list.append(th);
        renderThread(cases[m.id], th, sc[m.id]);
      }
    }
    if (rest > 0) { const mo = document.createElement("li"); mo.className = "vt-more"; mo.textContent = VT.more ? "Show less" : rest + " more";
      mo.addEventListener("click", () => { VT.more = !VT.more; VT.sig = ""; render(); }); list.append(mo); }
  }


  // ---------- a clicked tote -> the agent thread working on it, with the solve status (owner Dec 14)
  const toteIds = (e) => [].concat(asList(e.totes), e.tote != null ? [e.tote] : []).map((x) => +x).filter((x) => x > 0);
  function caseForTote(id) {
    const st = S(), cases = st.cases || {}, t = st.totes && st.totes.get ? st.totes.get(id) : null;
    let best = null;
    for (const [k, c] of Object.entries(cases)) { if (k === "analyst" || k === "watch") continue;
      for (const e of c.events || []) if (toteIds(e).includes(id) || (e.stage === "opened" && typeof e.why === "string" && e.why.includes('"tote": ' + id + ","))) { const r = (e.rx || 0); if (!best || r > best.rx) best = { id: k, rx: r, exact: true }; } }
    if (best) return best;
    const sk = t && st.skus ? st.skus.find((x) => x.sku === t[4]) : null; if (!sk) return null;
    for (const [k, c] of Object.entries(cases)) { if (k === "analyst" || k === "watch" || caseKind(k, c) !== sk.kind) continue;
      const m = caseMeta(k, c); const score = (m.state === "live" ? 1e30 : 0) + m.lastRx; if (!best || score > best.score) best = { id: k, score, exact: false, kind: sk.kind }; }
    return best;
  }
  function solveStatus(id, c, tote) {
    const m = caseMeta(id, c), ev = c.events || [];
    const gates = ev.filter((e) => e.stage === "gate"), lastG = gates[gates.length - 1], dep = [...ev].reverse().find((e) => e.stage === "deploy");
    const rt = [...ev].reverse().find((e) => e.stage === "retry" && +e.tote === tote);
    const parts = [];
    if (m.state === "live") { parts.push(m.sub.replace(/^now: /, "Now: "));
      if (gates.length) parts.push("test " + gates.length + " of 6 " + ((lastG.pass === true || lastG.pass === "True") ? "better" : "not better yet"));
      if (dep) parts.push(esc(dep.name) + " live on QNX"); }
    else if (m.state === "fixed") parts.push("Fixed" + (dep ? ": " + dep.name + " live on QNX" : ""));
    else parts.push(cap(failWord((ev.find((e) => e.stage === "failed") || {}).why)));
    if (rt) parts.push("this tote back at the arm: " + ((rt.ok === true || rt.ok === "True") ? "picked" : (rt.ok === false || rt.ok === "False") ? "not picked" : "on its way"));
    return { m, text: parts.join(" · ") };
  }
  function toteLink() {
    const card = document.getElementById("tote-card"); if (!card) return;
    let box = document.getElementById("vt-tc");
    if (card.hidden) { if (box) box.hidden = true; return; }
    const mt = /(\d+)/.exec((document.getElementById("tc-title") || {}).textContent || ""); const id = mt ? +mt[1] : null;
    const st = S(), t = id && st.totes && st.totes.get ? st.totes.get(id) : null;
    if (!box) { box = document.createElement("div"); box.id = "vt-tc"; const sub = document.getElementById("tc-sub"); sub ? sub.after(box) : card.append(box); }
    const hit = id != null && id < 5000 ? caseForTote(id) : null; const onShelf = t && (t[3] === 4 || t[3] === 6);
    const key = id + "|" + (hit ? hit.id + (st.cases[hit.id].events || []).length : "-") + "|" + (onShelf ? 1 : 0);
    box.hidden = !hit && !onShelf; if (box.hidden || box.dataset.k === key) return; box.dataset.k = key;
    box.textContent = "";
    if (!hit) { box.className = "none"; box.textContent = "On the problem shelf. No agent thread on this item yet."; return; }
    const c = st.cases[hit.id], ss = solveStatus(hit.id, c, id); box.className = "";
    const h = document.createElement("b"); h.textContent = (hit.exact ? "Agents on this tote: " : "Agents on this item (" + kindName(hit.kind) + "): ") + ss.m.title;
    const p = document.createElement("span"); p.textContent = ss.text;
    const btn = document.createElement("button"); btn.type = "button"; btn.textContent = "Open the agents' thread →";
    btn.addEventListener("click", (ev) => { ev.stopPropagation(); const mb = document.querySelector('#modes button[data-m="engineer"]'); if (mb) mb.click();
      VT.open = hit.id; VT.stick = true; VT.sig = ""; setTimeout(() => { tick(); const v = document.getElementById("vt"); if (v) v.scrollIntoView({ block: "start" });
        if (window.verra && window.verra.caseView) { try { window.verra.caseView(hit.id); } catch (e) { /* optional */ } } }, 60); });
    box.append(h, p, btn);
  }

  // ---------- Engineer: the problem shelf now - each tote drawn from above, and the agents working on it (owner Dec 14)
  const KCOL = ["#c8873a", "#3a6ea5", "#8a5a9e", "#2e8b57", "#b5523b", "#5f7f86", "#a07a2c", "#7a6a58"];
  const kcol = (k) => { let h = 0; for (const ch of String(k)) h = (h * 31 + ch.charCodeAt(0)) >>> 0; return KCOL[h % KCOL.length]; };
  function footprint(it) {                // the item's outline seen from above, tote frame (m): 8 box corners projected, convex hull
    const [, , ix, iy, , rz, sx, sy, sz] = it; const hx = (sx || 0.08) / 2, hy = (sy || 0.08) / 2, hz = sz || 0.05;
    let R;
    if (it.length >= 14 && it[10] != null) { const [qw, qx, qy, qz] = [it[10], it[11], it[12], it[13]];
      R = [1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw), 2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw)]; }
    else { const c = Math.cos(rz || 0), sn = Math.sin(rz || 0); R = [c, -sn, 0, sn, c, 0]; }
    const pts = []; for (const a of [-hx, hx]) for (const b of [-hy, hy]) for (const z of [0, hz]) pts.push([ix + R[0] * a + R[1] * b + R[2] * z, iy + R[3] * a + R[4] * b + R[5] * z]);
    pts.sort((p, q) => p[0] - q[0] || p[1] - q[1]); const cr = (o, a, b) => (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
    const lo = [], up = []; for (const pt of pts) { while (lo.length >= 2 && cr(lo[lo.length - 2], lo[lo.length - 1], pt) <= 0) lo.pop(); lo.push(pt); }
    for (const pt of pts.slice().reverse()) { while (up.length >= 2 && cr(up[up.length - 2], up[up.length - 1], pt) <= 0) up.pop(); up.push(pt); }
    return lo.slice(0, -1).concat(up.slice(0, -1));
  }
  function drawTote(cv, items) {
    const r = Math.min(2, window.devicePixelRatio || 1), w = cv.clientWidth || 200, h = cv.clientHeight || 134;
    cv.width = w * r; cv.height = h * r; const g = cv.getContext("2d"); g.setTransform(r, 0, 0, r, 0, 0);
    const pad = 6, k = Math.min((w - 2 * pad) / 0.6, (h - 2 * pad) / 0.4), ox = w / 2, oy = h / 2;
    g.fillStyle = "#2b3533"; g.fillRect(ox - 0.3 * k - 4, oy - 0.2 * k - 4, 0.6 * k + 8, 0.4 * k + 8);
    g.fillStyle = "#3d4a47"; g.fillRect(ox - 0.3 * k, oy - 0.2 * k, 0.6 * k, 0.4 * k);
    const its = items.slice().sort((a, b) => ((a[4] || 0) + (a[8] || 0)) - ((b[4] || 0) + (b[8] || 0)));   // lower items first
    for (const it of its) { const fp = footprint(it); if (fp.length < 3) continue; const top = (it[4] || 0) + (it[8] || 0);
      g.beginPath(); fp.forEach(([x, y], i) => { const X = ox + x * k, Y = oy - y * k; i ? g.lineTo(X, Y) : g.moveTo(X, Y); }); g.closePath();
      g.globalAlpha = Math.min(1, 0.55 + top * 2); g.fillStyle = kcol(it[1]); g.fill(); g.globalAlpha = 1; g.strokeStyle = "rgba(255,255,255,.75)"; g.lineWidth = 1; g.stroke(); }
    if (!items.length) { g.fillStyle = "#cfd8d6"; g.font = "12px sans-serif"; g.textAlign = "center"; g.fillText("contents not reported yet", ox, oy + 4); }
  }
  const PS = { sig: "", built: false };
  function probBuild() {
    const en = document.getElementById("m-engineer"); if (!en) return null; let box = document.getElementById("vt-prob"); if (box) return box;
    box = document.createElement("section"); box.className = "card"; box.id = "vt-prob";
    box.innerHTML = '<div class="vt-h"><h3>Problem shelf now</h3><span class="note" id="vt-prob-n"></span></div><div class="vt-pgrid" id="vt-pgrid"></div>';
    const arms = document.getElementById("cells-card"), head = en.querySelector(".an-head");   // owner: arms stay on top
    arms ? arms.after(box) : head ? head.after(box) : en.prepend(box); return box;
  }
  function caseKind(k, c) {               // the hub keeps the last 60 steps of a case: "opened" can fall out; the case id ends in the kind
    const o = (c.events || []).find((e) => e.stage === "opened"); return o && o.kind ? o.kind : String(k).replace(/^\d+-/, ""); }
  function kindStatus(kind) {              // the truth for one item kind, across all its cases (owner Dec 14)
    const st = S(), all = Object.entries(st.cases || {}).filter(([k, c]) => caseKind(k, c) === kind)
      .map(([k, c]) => ({ k, c, m: caseMeta(k, c) })).sort((a, b) => b.m.lastRx - a.m.lastRx);
    if (!all.length) return { text: "No agent on it yet", cls: "none" };
    const open = all.find((x) => x.m.state === "live");
    let dep = null; for (const x of all) for (const e of x.c.events || []) if (e.stage === "deploy" && (!dep || e.rx > dep.e.rx)) dep = { e, x };
    if (open) { const g = (open.c.events || []).filter((e) => e.stage === "gate").length;
      return { text: "Agents working on it now: " + open.m.sub.replace(/^now: /, "") + (g ? " (test " + g + ")" : ""), cls: "live", x: open }; }
    if (dep) return { text: "Agents' program " + dep.e.name + " is live on QNX; these totes wait for another try", cls: "fixed", x: dep.x };
    return { text: "Agents tried " + all.length + " time" + (all.length === 1 ? "" : "s") + "; no program beat the built-in one yet", cls: "failed", x: all[0] };
  }
  const SEEN = new Map();                  // tote -> when this page first saw it on the shelf (ms); 0 = already there at load
  function shelfTime(t) {                  // newest first: seen arriving live, else the latest agent event naming it, else tote number
    if (SEEN.get(t[0])) return 1e15 + SEEN.get(t[0]);
    let rx = 0; for (const c of Object.values(S().cases || {})) for (const e of c.events || []) if (toteIds(e).includes(t[0]) && e.rx > rx) rx = e.rx;
    return rx ? rx / 1e6 : t[0] / 1e6;
  }
  function probRender() {
    const box = probBuild(); if (!box) return; const st = S(); if (!st.totes || !st.totes.values) return;
    const sh = [...st.totes.values()].filter((t) => t[3] === 4), man = [...st.totes.values()].filter((t) => t[3] === 6).length;
    const first = !PS.init; PS.init = true; const now = Date.now();
    for (const t of sh) if (!SEEN.has(t[0])) SEEN.set(t[0], first ? 0 : now);
    for (const k of [...SEEN.keys()]) if (!sh.some((t) => t[0] === k)) SEEN.delete(k);
    const sig = sh.map((t) => t[0] + ":" + ((st.bins.get(t[0]) || []).length)).join(",") + "|" + man + "|" + PS.all + "|" + Object.values(st.cases || {}).map((c) => (c.events || []).length).join(",");
    if (sig === PS.sig) return; PS.sig = sig;
    sh.sort((a, b) => shelfTime(b) - shelfTime(a));
    document.getElementById("vt-prob-n").textContent = sh.length ? sh.length + " tote" + (sh.length === 1 ? "" : "s") + " no arm could pick" + (man ? " · " + man + " more sent to people" : "") : "Empty: every tote was picked.";
    const grid = document.getElementById("vt-pgrid"); grid.textContent = "";
    const shortTx = { live: "Agents working on it now", fixed: "Agents' program live; waiting for another try", none: "No agent on it yet" };
    for (const t of (PS.all ? sh : sh.slice(0, 4))) {
      const sk = (st.skus || []).find((x) => x.sku === t[4]), kind = sk ? sk.kind : "item", items = st.bins.get(t[0]) || [];
      let ks = kindStatus(kind); const ex = caseForTote(t[0]);              // a case naming this very tote wins (Pi: world and brain name kinds differently)
      if (ex && ex.exact) { const c = st.cases[ex.id], m = caseMeta(ex.id, c);
        ks = { x: { k: ex.id, c, m }, cls: m.state === "live" ? "live" : m.state === "fixed" ? "fixed" : "failed",
               text: m.state === "live" ? "Agents working on this tote now" : m.state === "fixed" ? "Agents' program live; waiting for another try" : "Agents tried; no fix yet" }; }
      const tile = document.createElement("div"); tile.className = "vt-ptile vt-s-" + ks.cls; tile.dataset.tote = t[0]; tile.dataset.kind = kind; const cv = document.createElement("canvas");
      const h = document.createElement("b"); h.textContent = cap(kindName(sk ? sk.name : kind)).replace(/\s+B$/, "");
      const sub = document.createElement("small"); sub.textContent = "Tote " + t[0] + " · " + (items.length || t[5] || 0) + " inside";
      const ag = document.createElement("div"); ag.className = "vt-pag";
      if (ks.x) { const who = document.createElement("span"); who.className = "vt-who"; for (const w of ks.x.m.who) who.append(avatar(w)); ag.append(who); }
      const tx = document.createElement("span"); tx.textContent = (ex && ex.exact ? ks.text : shortTx[ks.cls]) || ks.text.replace(/; no program beat the built-in one yet/, "; no fix yet"); ag.append(tx);
      tile.append(cv, h, sub, ag);
      if (ks.x) { tile.classList.add("vt-click"); tile.title = "Open the agents' thread";
        tile.addEventListener("click", () => { VT.open = ks.x.k; VT.stick = true; VT.sig = ""; tick(); const v = document.getElementById("vt"); if (v) v.scrollIntoView({ block: "start", behavior: "smooth" }); }); }
      grid.append(tile); requestAnimationFrame(() => drawTote(cv, items));
    }
    if (sh.length > 4) { const mo = document.createElement("button"); mo.type = "button"; mo.className = "vt-pmore"; mo.textContent = PS.all ? "Show the newest 4" : "Show all " + sh.length;
      mo.addEventListener("click", () => { PS.all = !PS.all; PS.sig = ""; probRender(); }); grid.append(mo); }
    document.dispatchEvent(new CustomEvent("vt-prob-render"));   // the tiles were rebuilt: others may attach to .vt-ptile[data-tote] now
  }

  // ---------- Try it: more controls, and where each command goes (owner Dec 14: "try it controls to all work and add more",
  // "with clarification its sent to qnx brain rasberry pi5"). Same hub route as the built-in buttons (api/cmd, checked and
  // rate limited by the hub); the agents' fix goes through the gate (api/gate/fix).
  function brainWhere() { const t = ((S().map || {}).target || ""); return /pi5/.test(t) ? "the QNX brain on the Raspberry Pi 5" : /qnx/.test(t) ? "the QNX brain" : "the brain"; }
  function tryMsg(t, bad) { const m = document.getElementById("vt-try-msg"); if (m) { m.textContent = t; m.className = "vt-try-msg" + (bad ? " bad" : ""); } }
  function post(url, body, okText) {
    return fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
      .then((r) => r.json().then((j) => ({ ok: r.ok, j })))
      .then(({ ok, j }) => { tryMsg(ok ? okText : "Not sent: " + (j.err || j.reason || "refused").replace(/_/g, " "), !ok); return ok; })
      .catch(() => { tryMsg("Not sent: the hub did not answer.", true); return false; });
  }
  // owner Dec 14: "ask agent to fix problem take use to engineer tab and opens the agent thread focus on picture"
  function agentsOnTote(t) {
    const mb = document.querySelector('#modes button[data-m="engineer"]'); if (mb) mb.click();
    let n = 0, opened = null, lastEl = null;
    const pic = () => { const ev = opened && document.querySelector("#m-engineer .evidence canvas, .evidence canvas");
      return (ev && ev.offsetParent ? ev.closest(".evidence") : null) || document.querySelector('.vt-ptile[data-tote="' + t + '"]') || document.getElementById("vt"); };
    const step = () => {                  // the thread opens when the agents take the tote (a few seconds): look for it for up to 90 s
      const hit = caseForTote(t);
      if (hit && hit.exact && opened !== hit.id) { opened = hit.id; VT.open = hit.id; VT.stick = true; VT.sig = ""; tick();
        if (window.verra && window.verra.caseView) { try { window.verra.caseView(hit.id); } catch (e) { /* optional */ } } }
      const el = pic(); if (el && el !== lastEl) { lastEl = el; el.scrollIntoView({ block: "center", behavior: "smooth" }); }   // moves only when there is a better picture
      if ((!opened || !document.querySelector(".evidence canvas")) && ++n < 45) setTimeout(step, 2000);
    };
    setTimeout(step, 80);
  }
  function randomCell() { const n = ((S().map || {}).cells || []).length || 8; return Math.floor(Math.random() * n); }
  function tryExtras() {
    const acts = document.querySelector(".watch-actions"); if (!acts || document.getElementById("vt-try")) return;
    const box = document.createElement("div"); box.id = "vt-try";
    const mk = (label, title, fn) => { const b = document.createElement("button"); b.type = "button"; b.className = "btn"; b.textContent = label; b.title = title; b.addEventListener("click", fn); box.append(b); return b; };
    // owner Dec 14: "pause an arm" and "switch arm tool" removed
    mk("Ask the agents to fix a problem tote", "The newest tote no arm could pick goes to the AI agents", () => {
      fetch("api/gate/status").then((r) => r.json()).then((j) => {
        const t = (j.shelf || [])[(j.shelf || []).length - 1];
        if (!t) { tryMsg(j.agents && j.agents.state === "working" ? "The agents are already working on tote " + j.agents.tote + "." : "No tote on the problem shelf right now.", true); return; }
        post("api/gate/fix", { tote: t }, "Tote " + t + " goes to the AI agents. Opening their thread on the Engineer tab.")
          .then((ok) => { if (ok) agentsOnTote(+t); });   // owner Dec 14: Engineer tab, the agent thread open, focus on its picture
      }).catch(() => tryMsg("The agents' gate is not open on this floor.", true));
    });
    const note = document.createElement("p"); note.className = "vt-try-note"; note.id = "vt-try-note";
    const msg = document.createElement("p"); msg.id = "vt-try-msg"; msg.className = "vt-try-msg";
    acts.append(box, note, msg);
  }
  setInterval(() => { try { tryExtras(); const n = document.getElementById("vt-try-note"), nt = "Each button sends one command to " + brainWhere() + "."; if (n && n.textContent !== nt) n.textContent = nt; } catch (e) { /* optional */ } }, 1000);

  // ---------- Welcome popup, guided tour, map controls, loading bar (owner Dec 14: "when the page loads the judges dont know
  // what they are looking at": a popup with the film, how to use it, and a tour that flies over the live floor)
  const V3 = () => window.VERRA3D_VIEW;
  const CMm = 0.75;
  function rackCentre() { const m = S().map; if (!m || !m.rows) return null; let sx = 0, sy = 0, n = 0;
    m.rows.forEach((row, j) => { for (let i = 0; i < row.length; i++) if (row[i] === "#") { sx += i; sy += j; n++; } });
    return n ? [(sx / n + 0.5) * CMm, (sy / n + 0.5) * CMm] : null; }
  function busyArm() { const st = S(), now = st.rx || 0; let best = null, bt = 0;
    for (const [c, t] of (st.pickAt || new Map())) if (t > bt) { bt = t; best = +c; } return best != null ? best : 0; }
  function movingRobot() { const st = S(); const rs = [...(st.robots || new Map()).values()].filter((r) => r.st === 1 || r.st === 2);
    const withTote = rs.filter((r) => r.tote); return (withTote[0] || rs[0] || null); }
  function goPage(m) { const b = document.querySelector('#modes button[data-m="' + m + '"]'); if (b) b.click(); }
  const TOUR = [
    { t: "The whole warehouse", d: () => "Everything you see runs live on " + brainWhere() + ": 60 robots and 8 robot arms, one QNX brain. Real on QNX: the brain, every robot\u2019s control process, the arms and their vision. Simulated: robot bodies, camera pictures, items and physics.",
      go: () => { goPage("watch"); window.scrollTo({ top: 0 }); V3() && V3().home(); } },
    { t: "Storage", d: () => "Totes full of items wait on the racks. When an order comes in, the brain sends a robot to fetch the right tote.",
      go: () => { goPage("watch"); const c = rackCentre(); if (c && V3()) V3().fly(c[0], c[1], 16); } },
    { t: "A robot at work", d: () => { const r = movingRobot(); return r ? "Robot " + r.id + " is driving now" + (r.tote ? " with tote " + r.tote : "") + ". The brain plans every route so robots never meet head-on." : "Robots drive totes between racks, arms and shipping."; },
      go: () => { goPage("watch"); const r = movingRobot(); if (r && V3()) { V3().fly(r.x, r.y, 7); V3().followRobot(r.id, r.id, true); } } },
    { t: "A robot arm picking", d: () => "Arm " + (busyArm() + 1) + " picks items out of the tote into the order box. Each arm is its own QNX process; when a pick keeps failing, the tote goes to the problem shelf.",
      go: () => { goPage("watch"); V3() && (V3().followRobot(null, null, false), V3().flyArm(busyArm())); } },
    { t: "Shipping", d: () => "Finished orders leave through the shipping docks, onto the belt and the truck.",
      go: () => { goPage("watch"); V3() && V3().followRobot(null, null, false); const o = ((S().map || {}).outbounds || [])[0]; if (o && V3()) V3().fly(o[0], o[1], 9); } },
    { t: "The problem shelf", d: () => "Totes no arm could pick wait here. AI agents read the arm's records, write a new pick program, test it in simulation, a second agent reviews it, and it goes live on QNX.",
      go: () => { goPage("watch"); const m = (S().map || {}).manual; if (m && V3()) V3().fly(m[0], m[1], 9); } },
    { t: "Engineer: the arms", d: () => "Each card is one robot arm: its joints, its camera view of the tote, and the QNX process that drives it at 1,000 cycles a second.",
      go: () => { goPage("engineer"); const e = document.getElementById("cells-card"); if (e) e.scrollIntoView({ behavior: "smooth", block: "start" }); } },
    { t: "Engineer: the problem shelf", d: () => { const n = [...(S().totes || new Map()).values()].filter((t) => t[3] === 4).length; return (n ? n + " totes" : "No tote") + " on the problem shelf right now. Each picture is the tote seen from above, with the AI agents working on that item."; },
      go: () => { goPage("engineer"); const e = document.getElementById("vt-prob"); if (e) e.scrollIntoView({ behavior: "smooth", block: "start" }); } },
    { t: "Engineer: the AI agents at work", d: () => "Every problem gets a thread: the watcher's evidence, the engineer agent's code and tests, the reviewer's verdict, going live on QNX and the retry.",
      go: () => { goPage("engineer"); const th = Object.entries(S().cases || {}).filter(([k]) => k !== "analyst" && k !== "watch").map(([k, c]) => [k, caseMeta(k, c)]).sort((a, b) => b[1].lastRx - a[1].lastRx)[0];
        if (th) { VT.open = th[0]; VT.stick = true; VT.sig = ""; tick(); } const e = document.getElementById("vt"); if (e) e.scrollIntoView({ behavior: "smooth", block: "start" }); } },
    { t: "Analyze: the charts", d: () => "Analyze shows the floor's numbers live, and at the bottom what the agents' programs changed: first-try picks before and after each fix went live on QNX.",
      go: () => { goPage("analyze"); setTimeout(() => { const e = document.getElementById("ag-results") || document.getElementById("m-analyze"); if (e) e.scrollIntoView({ behavior: "smooth", block: "start" }); }, 400); } },
    { t: "Try it yourself", d: () => "Open Send command to send an order and watch it go from the shelf to an arm to shipping, stop a robot in traffic, or ask the agents to fix a problem tote. Use the pad on the left (or the arrow keys) to move around. The Engineer tab shows the agents' work.",
      go: () => { goPage("watch"); window.scrollTo({ top: 0 }); V3() && V3().home(); const b = document.querySelector(".hud-try>.hud-btn"); if (b) { b.classList.add("vt-pulse"); setTimeout(() => b.classList.remove("vt-pulse"), 6000); } } },
  ];
  let tourAt = -1;
  function tourShow(i) {
    tourAt = i; let card = document.getElementById("vt-tour");
    if (i < 0 || i >= TOUR.length) { if (card) card.remove(); tourAt = -1; return; }
    if (!card) { card = document.createElement("div"); card.id = "vt-tour"; document.body.append(card); }
    const st = TOUR[i]; card.innerHTML = "";
    const h = document.createElement("b"); h.textContent = (i + 1) + " / " + TOUR.length + " · " + st.t;
    const p = document.createElement("p"); p.textContent = st.d();
    const row = document.createElement("div"); row.className = "vt-tour-row";
    const mk = (t, f, cls) => { const b = document.createElement("button"); b.type = "button"; b.className = "btn" + (cls ? " " + cls : ""); b.textContent = t; b.addEventListener("click", f); row.append(b); };
    if (i > 0) mk("Back", () => tourShow(i - 1));
    mk(i === TOUR.length - 1 ? "Finish" : "Next", () => tourShow(i + 1), "primary");
    mk("End tour", () => tourShow(-1));
    card.append(h, p, row);
    try { st.go(); } catch (e) { /* the floor may not be ready */ }
  }
  function welcome(force) {
    if (!force && (sessionStorage.getItem("verra.welcomed") || new URLSearchParams(location.search).get("capture") === "1")) return;
    sessionStorage.setItem("verra.welcomed", "1");
    let ov = document.getElementById("vt-welcome"); if (ov) ov.remove();
    ov = document.createElement("div"); ov.id = "vt-welcome";
    ov.innerHTML = '<div class="vt-w-box" role="dialog" aria-modal="true" aria-labelledby="vt-w-title">' +
      '<button type="button" class="vt-w-x" aria-label="Close">×</button>' +
      '<h2 id="vt-w-title">A whole warehouse, run by one QNX brain</h2>' +
      '<p class="vt-w-sub">What you see is live: 60 robots and 8 arms controlled by our software on QNX 8.0, now on <b class="vt-w-where"></b>. Real on QNX: the brain, every robot\u2019s control process, the arms and their vision. Simulated: robot bodies, camera pictures, items and physics.</p>' +
      '<div class="vt-w-main"><div class="vt-w-film"><div class="vt-w-filmph">The 2-minute film plays here. It is being finished.</div></div>' +
      '<div class="vt-w-side"><h3>New here?</h3><p>A 2-minute guided tour flies over the live floor, then shows the arms, the problem shelf, the AI agents and the charts.</p>' +
      '<button type="button" class="btn primary vt-w-tour">Take the tour</button> <button type="button" class="btn vt-w-skip">Explore on my own</button></div></div>' +
      '<div class="vt-w-how"><h3>How to use it</h3><ul>' +
      '<li><b>Move around like a game:</b> arrow keys or W A S D to move (hold to keep going), Q / E to turn, + / - or the wheel to zoom, H for the whole floor. Mouse: drag to turn, right-drag to move. The pad on the left does the same.</li>' +
      '<li><b>Click</b> a robot, an arm or a tote to follow it and see what it is doing.</li>' +
      '<li><b>Send command</b> (bottom right): send an order (the camera follows it), stop a robot in traffic, ask the AI agents to fix a problem tote.</li>' +
      '<li><b>Analyze</b> shows the numbers; <b>Engineer</b> shows the arms, the problem shelf and every AI agent\'s work.</li></ul></div></div>';
    document.body.append(ov);
    ov.querySelector(".vt-w-where").textContent = brainWhere().replace(/^the QNX brain on /, "");
    const close = () => ov.remove();
    ov.querySelector(".vt-w-x").addEventListener("click", close); ov.querySelector(".vt-w-skip").addEventListener("click", close);
    ov.querySelector(".vt-w-tour").addEventListener("click", () => { close(); tourShow(0); });
    ov.addEventListener("click", (e) => { if (e.target === ov) close(); });
    const v = window.VERRA_FILM;                                  // set once the film is approved for the public page
    if (v) { const f = ov.querySelector(".vt-w-film"); f.innerHTML = ""; const vid = document.createElement("video"); vid.src = v; vid.controls = true; vid.playsInline = true; vid.preload = "metadata"; f.append(vid); }
  }
  function navPad() {
    const wrap = document.querySelector(".floor-wrap"); if (!wrap || document.getElementById("vt-nav")) return;
    const pad = document.createElement("div"); pad.id = "vt-nav"; pad.setAttribute("aria-label", "Move the view");
    const B = [["+", "zoom", 0.8, "Zoom in (+)"], ["↑", "pan", [0, 1], "Move forward (arrow up)"], ["−", "zoom", 1.25, "Zoom out (-)"],
               ["←", "pan", [-1, 0], "Move left (arrow left)"], ["⌂", "home", null, "Whole floor (H)"], ["→", "pan", [1, 0], "Move right (arrow right)"],
               ["⟲", "rotate", 0.3, "Turn left (Q)"], ["↓", "pan", [0, -1], "Move back (arrow down)"], ["⟳", "rotate", -0.3, "Turn right (E)"], ["?", "help", null, "Welcome and tour"]];
    for (const [t, op, a, title] of B) { const b = document.createElement("button"); b.type = "button"; b.textContent = t; b.title = title; b.className = "vt-nav-" + op;
      b.addEventListener("click", (e) => { e.stopPropagation(); doNav(op, a); }); pad.append(b); }
    wrap.append(pad);
  }
  function doNav(op, a) { const v = V3(); if (op === "help") return welcome(true); if (!v) return; if (op === "home") return v.home(); if (v.nav) v.nav(op, a); }
  const HELD = new Map();                    // owner: "arrow moves need be perfect like a video game": hold to move, forward = where you look
  const KEYS = { arrowup: ["pan", [0, 1]], w: ["pan", [0, 1]], arrowdown: ["pan", [0, -1]], s: ["pan", [0, -1]], arrowleft: ["pan", [-1, 0]], a: ["pan", [-1, 0]],
                 arrowright: ["pan", [1, 0]], d: ["pan", [1, 0]], q: ["rotate", 1.6], e: ["rotate", -1.6], "+": ["zoom", 0.35], "=": ["zoom", 0.35], "-": ["zoom", 2.8] };
  const navOK = (e) => !(e.target && /input|textarea|select/i.test(e.target.tagName)) && !(e.ctrlKey || e.metaKey || e.altKey) && !((document.getElementById("m-watch") || {}).hidden) && !document.getElementById("vt-welcome");
  window.addEventListener("keydown", (e) => {
    if (e.key === "Escape") { tourShow(-1); const ov = document.getElementById("vt-welcome"); if (ov) ov.remove(); return; }
    if (!navOK(e)) return; const k = e.key.toLowerCase();
    if (k === "h") { e.preventDefault(); doNav("home"); return; }
    if (KEYS[k]) { e.preventDefault(); if (!HELD.has(k)) HELD.set(k, performance.now()); if (!navLoop.on) { navLoop.on = true; navLoop.t = performance.now(); requestAnimationFrame(navLoop); } }
  });
  window.addEventListener("keyup", (e) => HELD.delete(e.key.toLowerCase()));
  window.addEventListener("blur", () => HELD.clear());
  function navLoop(now) {
    const v = V3(); const dt = Math.min(0.05, (now - navLoop.t) / 1000); navLoop.t = now;
    if (!HELD.size || !v || !v.nav) { navLoop.on = false; return; }
    let px = 0, py = 0;
    for (const k of HELD.keys()) { const [op, a] = KEYS[k]; if (op === "pan") { px += a[0]; py += a[1]; } else v.nav(op, a, dt); }
    if (px || py) { const n = Math.hypot(px, py); v.nav("pan", [px / n, py / n], dt * 5); }   // about 5 steps a second, steady speed
    requestAnimationFrame(navLoop);
  }
  const LOAD = { t0: Date.now() };
  function loadBar() {
    const fe = document.getElementById("floor-empty"); if (!fe) return; let bar = document.getElementById("vt-load");
    if (fe.hidden) { if (bar) bar.remove(); return; }
    const st = S(), steps = [["Connecting to the floor", !!(st.t0rx || st.rx)], ["Floor plan", !!st.map], ["Robots", st.robots && st.robots.size > 0], ["Totes", st.totes && st.totes.size > 0], ["3D view", !!V3()]];
    const done = steps.filter((x) => x[1]).length, next = steps.find((x) => !x[1]);
    if (!bar) { bar = document.createElement("div"); bar.id = "vt-load"; bar.innerHTML = '<div class="vt-load-t"><i></i></div><small></small>'; fe.after(bar); }
    bar.querySelector("i").style.width = Math.max(6, Math.round(100 * done / steps.length)) + "%";
    bar.querySelector("small").textContent = next ? next[0] + "..." + (Date.now() - LOAD.t0 > 20000 ? " (slow connection)" : "") : "Ready";
  }
  setInterval(() => { try { navPad(); loadBar(); if (tourAt >= 0) { const p = document.querySelector("#vt-tour p"); if (p) p.textContent = TOUR[tourAt].d(); } } catch (e) { /* optional */ } }, 400);
  setTimeout(() => { try { welcome(false); } catch (e) { /* optional */ } }, 900);
  function tick() {
    try { toteLink(); } catch (e) { /* the tote card is optional */ }
    try { const en = document.getElementById("m-engineer"); if (en && !en.hidden) probRender(); else if (en) probBuild(); } catch (e) { /* optional */ }
    if (!VT.built && !build()) return;
    const host = document.getElementById("m-engineer"); if (host && host.hidden) return;
    render();
  }
  setInterval(tick, 1000);
  document.addEventListener("DOMContentLoaded", tick);
  window.verraThreads = { open: (id) => { VT.open = id == null ? null : String(id); VT.stick = true; VT.sig = ""; tick(); }, items: (id) => threadItems((S().cases || {})[id] || {}) };
})();
// ===== end qnx2 threads =====

// ===== qnx4 Dec 14 (owner via Fable): visitor gate on the public Pi floor. Buttons only when GET api/gate/status answers ok,
// so the main site and replays show none. Fixed routes only, no text inputs; every answer shown in plain words. =====
(() => {
  const G = { st: null, busy: false, msg: new Map(), killMsg: "" };
  const mins = (s) => Math.max(1, Math.ceil((+s || 0) / 60));
  const WORDS = {
    not_on_shelf: () => "Refused: this tote is no longer on the problem shelf.",
    already_queued: () => "Already asked: it is in the queue.",
    queue_full: (s) => "The agents are busy. Try again in " + mins(s) + " min.",
    hour_limit: (s) => "This hour's requests are used up. Try again in " + mins(s) + " min.",
    cooldown: (s) => "One request per visitor every 10 minutes. Try again in " + mins(s) + " min.",
    bad_request: () => "Refused: the floor did not accept that request.",
  };
  const say = (j) => j && j.ok ? (j.state === "started" ? "Sent. The agents are on it now; their thread appears below." : j.state === "queued" ? "Queued: number " + j.position + " in line." : "Sent.")
    : (WORDS[j && j.reason] || (() => "Refused."))(j && j.retry_s);
  async function status() {
    try { const r = await fetch("api/gate/status", { cache: "no-store" }); const j = r.ok ? await r.json() : null; G.st = j && j.ok === true ? j : null; }
    catch (e) { G.st = null; }
    paint();
  }
  async function post(path, body) {
    const r = await fetch(path, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });
    let j = null; try { j = await r.json(); } catch (e) { j = null; } return j || { ok: false, reason: null };
  }
  function tileState(t) {
    const st = G.st; if (!st) return null;
    if (st.agents && st.agents.tote === t) return "The agents are working on this tote now.";
    const q = (st.queue || []).find((x) => x.tote === t); if (q) return "Queued: number " + q.position + " in line.";
    return null;
  }
  function paintTiles() {
    const st = G.st;
    for (const tile of document.querySelectorAll("#vt-prob .vt-ptile[data-tote]")) {
      const t = +tile.dataset.tote; let box = tile.querySelector(".gate-fix");
      const can = st && (st.shelf || []).includes(t);
      if (!st || (!can && !tileState(t))) { if (box) box.remove(); continue; }
      if (!box) { box = document.createElement("div"); box.className = "gate-fix"; const b = document.createElement("button"); b.type = "button"; b.className = "btn small"; b.textContent = "Ask the agents to fix this";
        const p = document.createElement("small"); box.append(b, p); tile.append(box);
        box.addEventListener("click", (ev) => ev.stopPropagation());
        b.addEventListener("click", async () => { if (G.busy) return; G.busy = true; b.disabled = true; p.textContent = "Asking...";
          try { const j = await post("api/gate/fix", { tote: t }); G.msg.set(t, say(j)); } catch (e) { G.msg.set(t, "No answer from the floor. Try again."); }
          G.busy = false; await status(); }); }
      const b = box.querySelector("button"), p = box.querySelector("small"), fx = st.fix || {}, ts = tileState(t);
      b.hidden = !!ts; b.disabled = G.busy || !fx.open || !can;
      p.textContent = ts || G.msg.get(t) || (!fx.open ? (WORDS[fx.reason] || (() => "Not open right now."))(fx.retry_s) : "");
    }
  }
  function paintKill() {
    { const gk = document.getElementById("gate-kill"); if (gk) gk.remove(); return; }   // owner Dec 14: one stop button only (in Send command)
    const wrap = document.querySelector(".floor-wrap"); if (!wrap) return; let box = document.getElementById("gate-kill");
    if (!G.st) { if (box) box.remove(); return; }
    if (!box) { box = document.createElement("div"); box.id = "gate-kill"; box.className = "gate-kill"; const b = document.createElement("button"); b.type = "button"; b.className = "btn"; b.textContent = "Stop a robot in traffic";
      const p = document.createElement("small"); box.append(b, p); wrap.append(box);
      b.addEventListener("click", async () => { if (G.busy) return; G.busy = true; b.disabled = true; p.textContent = "Asking...";
        try { const j = await post("api/gate/kill", {}); G.killMsg = j.ok ? "Sent: one robot stops. Watch the others drive around it." : j.reason === "cooldown" ? "A robot was stopped a moment ago. Try again in " + Math.max(1, Math.ceil(+j.retry_s || 0)) + " s." : "Refused."; }
        catch (e) { G.killMsg = "No answer from the floor. Try again."; }
        G.busy = false; await status(); }); }
    const k = G.st.kill || {}, b = box.querySelector("button"), p = box.querySelector("small");
    b.disabled = G.busy || !k.open; p.textContent = G.killMsg || (!k.open && k.retry_s ? "Next stop possible in " + Math.max(1, Math.ceil(+k.retry_s)) + " s." : "");
  }
  function paint() { try { paintTiles(); } catch (e) { /* tiles optional */ } try { paintKill(); } catch (e) { /* floor optional */ } }
  document.addEventListener("vt-prob-render", paintTiles);
  let n = 0; status(); setInterval(() => { n++; if (G.st || n % 6 === 0) status(); }, 10000);
  window.verraGate = { refresh: status };   // open gate: every 10 s; no gate: check once a minute
})();
// ===== end qnx4 gate =====

// ===== Brain tab (owner Dec 14: "add brain tab to show live stats of raspberry pi"). Self-contained: reads window.__VERRA_S and
// window.__VERRA_STATS (the stats the page already receives from the hub, about once a second); writes nothing back, sends no commands.
// The live feed carries the brain's row, every arm's row and 20 robot rows at a time; robot timing is shown for the rows that arrive.
// v2 (owner, same day): every tile shows the robot or arm picture, a click opens that process's live log, and Analyze's "Platform details"
// card (arm loop lateness) lives here: app.js logPlace() moves #pl-late into #br-plat. =====
(function () {
  const host = document.getElementById("m-brain"); if (!host) return;
  const S = () => window.__VERRA_S || {}, ST = () => window.__VERRA_STATS || null, $ = (id) => document.getElementById(id);
  const n0 = (v) => v == null || !isFinite(v) ? "-" : Math.round(v).toLocaleString("en-US");
  const PLAT = { "qnx-qemu": "QNX 8 in an emulator", "qnx-kvm": "QNX 8 in a virtual machine", "qnx-pi4": "QNX 8 on a Raspberry Pi", "qnx-pi5": "QNX 8 on a Raspberry Pi" };
  const H = { msg: [], late: [], plan: [] }, SPAN = 300000, seen = new Map(); let lastKey = null, built = "";   // SPAN: charts keep the last five minutes
  const TILES = [["proc", "QNX processes"], ["alive", "robots alive"], ["dead", "process deaths caught"], ["sep", "closest two robots came"]];
  { const box = $("br-figs"); if (box && !box.children.length) for (const [k, l] of TILES) { const d = document.createElement("div"); d.className = "fig";
      const b = document.createElement("b"); b.id = "br-t-" + k; b.textContent = "-"; const s = document.createElement("span"); s.textContent = l; const sm = document.createElement("small"); sm.id = "br-s-" + k; d.append(b, s, sm); box.append(d); } }
  const set = (k, v, sub) => { const b = $("br-t-" + k), s = $("br-s-" + k); if (b && b.textContent !== v) b.textContent = v; if (s && s.textContent !== (sub || "")) s.textContent = sub || ""; };

  function counts() { const st = ST() || {}, P = st.procs || {}, m = S().metric || {}, map = S().map || {};
    const nR = m.robots != null ? +m.robots : (map.robots != null ? +map.robots : null), cells = Array.isArray(P.cells) ? P.cells : [];
    const nC = cells.length ? cells.length : (Array.isArray(map.cells) && map.cells.length ? map.cells.length : (map.ncells != null ? +map.ncells : null));
    return { st, P, m, map, nR, nC, cells }; }

  function sample() {                       // one reading per new stats message: histories for the charts, the robot rows seen so far
    const st = ST(); if (!st) return false; const P = st.procs || {}, ipc = st.ipc || {}, tot = P.totals || {}, m = S().metric || {};
    const key = (ipc.rx || 0) + "|" + (P.rx || 0) + "|" + (ipc.msg_rx || 0); if (key === lastKey) return false; lastKey = key;
    const now = Date.now(), push = (a, v) => { if (v != null && isFinite(v)) a.push([now, +v]); while (a.length && now - a[0][0] > SPAN) a.shift(); };
    const R = P.robots; let worst = null;
    if (R && Array.isArray(R.rows)) { const c = R.cols || [], ix = (k) => c.indexOf(k);
      for (const r of R.rows) { const o = { pid: r[ix("pid")], prio: r[ix("prio")], policy: r[ix("policy")], state: r[ix("state")], msgs: r[ix("msgs_per_s")], late: r[ix("last_late_us")], up: r[ix("uptime_s")], restarts: r[ix("restarts")] };
        seen.set(+r[ix("id")], o); if (o.late != null && isFinite(o.late)) worst = Math.max(worst == null ? 0 : worst, +o.late); } }
    push(H.msg, tot.msgs_per_s != null ? tot.msgs_per_s : ipc.msgs_per_s); push(H.late, worst); push(H.plan, m.plan_ms_max);
    return true;
  }

  function tiles() {
    const { st, P, m, map, nR, nC } = counts(), ipc = st.ipc || {}, tot = P.totals || {};
    const t = st.target || map.target || "";
    $("br-where").textContent = "Our control program and every process it runs, live" + (PLAT[t] ? " from " + PLAT[t] : "") + ".";
    const b = P.brain; $("br-id").textContent = b ? (b.name || "vr_brain") + " · QNX process " + b.pid + " · " + String(b.policy || "").toUpperCase() + " scheduling · planner priority " + b.prio + " · message priority " + b.ipc_prio : "";
    const nP = tot.processes != null ? tot.processes : (nR != null && nC != null ? 1 + nR + nC : null);
    set("proc", n0(nP), nR != null && nC != null ? "1 brain · " + nR + " robots · " + nC + " arms" : "");
    set("msg", n0(tot.msgs_per_s != null ? tot.msgs_per_s : ipc.msgs_per_s), "between the processes, by QNX message passing");
    set("tot", n0(ipc.msg_rx), ipc.reply_err != null ? "reply errors: " + n0(ipc.reply_err) : "");
    set("alive", m.robots_alive != null ? m.robots_alive + " / " + (nR != null ? nR : "-") : "-", m.restarts != null ? "restarts: " + n0(m.restarts) : "");
    // the brain's own count starts again when it restarts for a restock; the hub's count covers the whole recorded run: show the larger
    const deaths = Math.max(+tot.deaths_detected || 0, +st.deaths || 0, Array.isArray(st.detect_ms) ? st.detect_ms.length : 0);
    const dm = Array.isArray(st.detect_ms) && st.detect_ms.length ? st.detect_ms[st.detect_ms.length - 1] : (tot.last_detect_ms > 0 ? tot.last_detect_ms : null);
    set("dead", n0(deaths), deaths > 0 && dm != null ? "the last one was noticed in " + (+dm).toFixed(2) + " ms" : "QNX tells the brain when a process dies");
    { const lab = $("br-t-dead") && $("br-t-dead").nextSibling; if (lab) lab.textContent = deaths === 1 ? "process death caught in this run" : "process deaths caught in this run"; }
    set("plan", m.plan_ms_max != null ? (+m.plan_ms_max).toFixed(1) + " ms" : "-", m.plan_fail != null ? "failed plans: " + n0(m.plan_fail) : "");
    const hist = st.late_hist, ed = st.late_edges; let w = null;        // each pick's worst arm-loop lateness, in buckets
    if (Array.isArray(hist) && Array.isArray(ed)) for (let i = hist.length - 1; i >= 0; i--) if (hist[i] > 0) { w = i + 1 < ed.length ? "under " + n0(ed[i + 1]) + " µs" : "over " + n0(ed[i]) + " µs"; break; }
    set("arm", w || "-", st.late_n ? n0(st.late_n) + " picks timed, at 1,000 cycles a second" : "");
    set("sep", m.min_sep_m != null ? (+m.min_sep_m).toFixed(2) + " m" : "-", m.collisions != null ? "contacts: " + n0(m.collisions) : "");
  }

  function infoOf(key, c) {                 // one process: its state, the bar (robots: how late the latest cycle ran) and the words for it
    const P = c.P, m = c.m;
    if (key === "brain") { const b = P.brain || {}; return { ok: b.state === "running", bar: null,
      text: "Brain (" + (b.name || "vr_brain") + ") · QNX process " + b.pid + " · " + b.state + " · planner priority " + b.prio + ", message priority " + b.ipc_prio }; }
    if (key.startsWith("cell")) { const i = +key.slice(4), x = c.cells[i] || {}; return { ok: x.state === "running", bar: null,
      text: "Arm " + (i + 1) + " (" + (x.name || "vr_cell " + i) + ") · QNX process " + x.pid + " · " + x.state + " · talks to the brain by QNX messages" }; }
    const id = +key.slice(5), r = seen.get(id);
    if (r) return { ok: r.state === "running", bar: null,
      text: "Robot " + id + " · QNX process " + r.pid + " · " + r.state + " · priority " + r.prio + " " + r.policy + " · up " + (r.up >= 120 ? Math.round(r.up / 60) + " min" : n0(r.up) + " s") + " · restarts: " + n0(r.restarts) };
    const all = m.robots_alive != null && c.nR != null && +m.robots_alive === c.nR;
    return { ok: all ? true : null, bar: null, text: "Robot " + id + (all ? " · running (the brain counts all " + c.nR + " alive)" : "") + " · the live feed carries timing for 20 robots at a time" };
  }

  function procMap() {
    const c = counts(), box = $("br-map"); if (!box) return; const nR = c.nR || 0;
    const sig = nR + "|" + c.cells.length + "|" + (c.P.brain ? 1 : 0);
    if (sig !== built) { built = sig; box.textContent = "";
      const grp = (title, cls) => { const g = document.createElement("div"); g.className = "br-g " + cls; const h = document.createElement("div"); h.className = "br-gh"; h.textContent = title;
        const w = document.createElement("div"); w.className = "br-gs"; g.append(h, w); box.append(g); return w; };
      const sq = (w, key, label) => { const d = document.createElement("div"); d.className = "br-p"; d.dataset.k = key; d.tabIndex = 0; d.append(document.createElement("i")); d.addEventListener("animationend", () => d.classList.remove("flash"));
        if (label) { const s = document.createElement("span"); s.textContent = label; d.append(s); } w.append(d); };
      if (c.P.brain) sq(grp("Brain · 1", "br-g-brain"), "brain", "brain");
      if (c.cells.length) { const w = grp("Arms · " + c.cells.length, "br-g-arms"); c.cells.forEach((x, i) => sq(w, "cell" + i, String(i + 1))); }
      if (nR) { const w = grp("Robots · " + nR, "br-g-robots"); for (let i = 0; i < nR; i++) sq(w, "robot" + i, String(i)); }
    }
    for (const d of box.querySelectorAll(".br-p")) { const f = infoOf(d.dataset.k, c);
      d.classList.toggle("ok", f.ok === true); d.classList.toggle("bad", f.ok === false);
      d.firstChild.style.width = f.bar != null ? Math.max(8, f.bar) + "%" : "0"; d.dataset.t = f.text; d.setAttribute("aria-label", f.text);
      // owner Dec 14: a new log line -> its box flashes green
      const LN = window.__VERRA_LOGN, ln = String(LN && LN.get ? LN.get(unitOf(d.dataset.k)) || 0 : 0);
      if (d.dataset.n != null && d.dataset.n !== ln) { d.classList.remove("flash"); void d.offsetWidth; d.classList.add("flash"); } d.dataset.n = ln;
      if (d.dataset.k === "brain") { const pi = /pi(\d)/.exec(((S().map || {}).target) || ""); d.classList.toggle("pi", !!pi);   // owner Dec 14: the brain is a Raspberry Pi
        const sp = d.querySelector("span"), lab = pi ? "Brain · Raspberry Pi " + pi[1] : "Brain"; if (sp && sp.textContent !== lab) sp.textContent = lab; } }
    const open = box.querySelector(".br-p.sel"); if (open && !hoverK) $("br-info").textContent = open.dataset.t;
  }
  // point at a tile: its process line. Click it: it stays selected and its own live log opens underneath (the hub's read-only
  // api/unitlog: every decision line of that robot or arm in this run), refreshed every 3 s while the tab is open.
  let hoverK = null, logU = null, logKey = "", logTimer = 0;
  const unitOf = (k) => k.startsWith("robot") ? "r" + k.slice(5) : k.startsWith("cell") ? "c" + k.slice(4) : k === "brain" ? "b" : null;
  const nameOf = (k) => k.startsWith("robot") ? "Robot " + k.slice(5) : k.startsWith("cell") ? "Arm " + (+k.slice(4) + 1) : "Brain";
  const clock = (sec) => { sec = Math.max(0, Math.floor(sec)); const p = (n) => String(n).padStart(2, "0"); return p(Math.floor(sec / 3600)) + ":" + p(Math.floor(sec / 60) % 60) + ":" + p(sec % 60); };
  function drawLog(lines, t0) { const box = $("br-log"), ol = $("br-log-l"); if (!box || !ol) return; box.hidden = false;
    $("br-log-h").textContent = nameOf(logKey) + ": what it is doing, live" + (lines && lines.length ? " · newest first, " + n0(lines.length) + (logKey === "brain" ? " lines since this page opened" : " lines so far") : "");
    ol.textContent = ""; const last = (lines || []).slice(-14).reverse();
    if (!last.length) { const li = document.createElement("li"); li.textContent = "No lines from it yet."; ol.append(li); return; }
    for (const x of last) { const li = document.createElement("li"), a = document.createElement("span"), b = document.createElement("span"); a.className = "br-log-t"; a.textContent = t0 ? clock((x[0] - t0) / 1e9) : "";
      b.textContent = String(x[2] != null ? x[2] : x[1] || ""); li.append(a, b); ol.append(li); } }
  function loadLog() { const u = logU; if (!u || host.hidden) return; const st = S(), local = () => drawLog(st.ulog && st.ulog.get ? st.ulog.get(u) || [] : [], st.t0rx || 0);
    if (u === "b" || new URLSearchParams(location.search).get("capture") === "1") return local();   // the brain's log: the lines this page has received
    const run = st.mode === "replay" && st.replay ? st.replay.run : "current";
    fetch("api/unitlog?run=" + encodeURIComponent(run) + "&u=" + u + (st.mode === "replay" && st.rx ? "&upto=" + st.rx : "")).then((r) => r.ok ? r.json() : null)
      .then((j) => { if (u !== logU) return; if (j && Array.isArray(j.lines)) drawLog(j.lines, j.t0 || st.t0rx || 0); else local(); }).catch(local); }
  function openLog(k) { logKey = k; logU = unitOf(k); clearInterval(logTimer); const box = $("br-log");
    if (!logU) { if (box) box.hidden = true; return; } loadLog(); logTimer = setInterval(loadLog, 3000); }
  { const box = $("br-map"); if (box) {
      const tile = (e) => e.target.closest ? e.target.closest(".br-p") : null;
      box.addEventListener("mouseover", (e) => { const d = tile(e); if (d) { hoverK = d.dataset.k; $("br-info").textContent = d.dataset.t || ""; } });
      box.addEventListener("mouseleave", () => { hoverK = null; const o = box.querySelector(".br-p.sel"); $("br-info").textContent = o ? o.dataset.t : "Point at a picture to see that process. Click it for its live log."; });
      const choose = (d) => { for (const x of box.querySelectorAll(".br-p.sel")) x.classList.remove("sel"); d.classList.add("sel"); $("br-info").textContent = d.dataset.t || ""; openLog(d.dataset.k); };
      box.addEventListener("click", (e) => { const d = tile(e); if (d) choose(d); });
      box.addEventListener("keydown", (e) => { if (e.key !== "Enter" && e.key !== " ") return; const d = tile(e); if (d) { e.preventDefault(); choose(d); } }); } }

  const INK2 = "#53625f", LINE = "#d5dcda", ACC = "#00766c", FONT = "12px 'IBM Plex Sans', system-ui, sans-serif";
  function ctx(id) { const cv = $(id); if (!cv) return null; const w = cv.clientWidth, h = cv.clientHeight; if (!w || !h) return null; const dpr = Math.min(2, window.devicePixelRatio || 1);
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(h * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
    const g = cv.getContext("2d"); g.setTransform(dpr, 0, 0, dpr, 0, 0); g.clearRect(0, 0, w, h); g.font = FONT; return [g, w, h]; }
  function line(id, a, unit, dec) {         // up to the last five minutes of one reading, scale from 0, newest on the right, the current value written large
    const c = ctx(id); if (!c) return; const [g, w, h] = c; g.fillStyle = INK2;
    if (a.length < 2) { g.fillText("collecting live readings", 8, h / 2); return; }
    const t1 = a[a.length - 1][0], span = Math.max(30000, t1 - a[0][0]), hi = Math.max(...a.map((p) => p[1]), 1e-9) * 1.15;
    const x0 = 52, x1 = w - 128, y0 = h - 22, y1 = 10, X = (t) => x1 - (t1 - t) * (x1 - x0) / span, Y = (v) => y0 - v / hi * (y0 - y1);
    const f = (v) => dec ? (+v).toFixed(dec) : n0(v);
    g.strokeStyle = LINE; g.lineWidth = 1; for (const v of [0, hi / 1.15]) { g.beginPath(); g.moveTo(x0, Y(v)); g.lineTo(x1, Y(v)); g.stroke(); }
    g.textAlign = "right"; g.fillText(f(hi / 1.15), x0 - 6, Y(hi / 1.15) + 4); g.fillText("0", x0 - 6, y0 + 4); g.textAlign = "left";
    g.fillText(span < 90000 ? "last " + Math.round(span / 1000) + " seconds" : "last " + Math.round(span / 60000) + " minutes", x0, h - 5);
    g.beginPath(); a.forEach((p, i) => { i ? g.lineTo(X(p[0]), Y(p[1])) : g.moveTo(X(p[0]), Y(p[1])); }); g.strokeStyle = ACC; g.lineWidth = 2; g.lineJoin = "round"; g.stroke();
    g.lineTo(X(t1), y0); g.lineTo(X(a[0][0]), y0); g.closePath(); g.globalAlpha = 0.1; g.fillStyle = ACC; g.fill(); g.globalAlpha = 1;
    const last = a[a.length - 1][1]; g.beginPath(); g.arc(X(t1), Y(last), 3.5, 0, 7); g.fillStyle = ACC; g.fill();
    g.fillStyle = "#152120"; g.font = "600 24px 'IBM Plex Sans', system-ui, sans-serif"; g.fillText(f(last), x1 + 14, h / 2 + 2); g.font = FONT; g.fillStyle = INK2; g.fillText(unit, x1 + 14, h / 2 + 20);
  }
  function tick() { sample(); if (host.hidden) return; try { tiles(); procMap(); line("br-c-plan", H.plan, "ms", 1); } catch (e) { /* a field the feed did not send: the next reading fills it */ } }
  setInterval(tick, 1000); tick();
  for (const b of document.querySelectorAll('#modes button[data-m="brain"]')) b.addEventListener("click", () => setTimeout(tick, 0));
  window.addEventListener("resize", () => { if (!host.hidden) tick(); });
})();

/* ---- owner Dec 14: "servo part on the arms": the six servo signals the QNX arm process sends (vr_cell --servo-out).
   The arm's process maps its joints to the QNX Baby Robot Arm's servo board (PCA9685, 50 Hz, channel 0 base .. 5 gripper)
   and reports the pulses in its joints telemetry; dry = computed and sent, no board connected. Shown in the arm's focus card. */
(function () {
  const CH = [["Base", 602, 1012], ["Shoulder", 602, 1012], ["Elbow", 602, 1012], ["Wrist pitch", 602, 1012], ["Wrist roll", 602, 1012], ["Gripper", 620, 930]];
  let box = null, rows = [];
  function build() {
    const cam = document.getElementById("fc-cam-box"); if (!cam || box) return !!box;
    box = document.createElement("div"); box.className = "fc-servo"; box.id = "fc-servo"; box.hidden = true;
    const h = document.createElement("h3"); h.textContent = "Servo board signals ";
    const n = document.createElement("span"); n.className = "note"; n.id = "fc-servo-note"; h.append(n); box.append(h);
    const g = document.createElement("div"); g.className = "fc-servo-g";
    rows = CH.map(([name]) => { const l = document.createElement("span"); l.className = "sl"; l.textContent = name;
      const t = document.createElement("span"); t.className = "st"; const f = document.createElement("i"); t.append(f);
      const v = document.createElement("span"); v.className = "sv"; g.append(l, t, v); return { f, v }; });
    const p = document.createElement("p"); p.className = "fc-servo-p"; p.id = "fc-servo-p"; box.append(g, p);
    cam.after(box); return true;
  }
  function tick() {
    if (!build()) return; const S = window.__VERRA_S || {}, f = S.focus;
    if (!f || f.k !== "c") { box.hidden = true; return; }
    const j = S.joints && S.joints.get ? S.joints.get(+f.id) : null, sv = j && Array.isArray(j.servo) ? j.servo : null;
    box.hidden = false;
    const note = document.getElementById("fc-servo-note"), p = document.getElementById("fc-servo-p");
    if (!sv) { note.textContent = "(not running on this arm)"; p.textContent = "This arm's process runs without servo output. Start it with --servo-out dry to send its servo signals.";
      rows.forEach((r) => { r.f.style.width = "0"; r.v.textContent = "-"; }); return; }
    note.textContent = "(QNX Baby Robot Arm, PCA9685 at 50 Hz" + (j.servo_mode === "dry" ? ", no board connected)" : ")");
    sv.forEach((c, i) => { const [, lo, hi] = CH[i], pct = Math.max(0, Math.min(100, (c - lo) / (hi - lo) * 100));
      rows[i].f.style.width = pct.toFixed(1) + "%"; const t = c + " (" + Math.round(pct) + "%)"; if (rows[i].v.textContent !== t) rows[i].v.textContent = t; });
    const t = "Sent live by this arm's QNX process: the pulse it would drive on each of the six servos of QNX's Baby Robot Arm. "
      + (j.servo_mode === "dry" ? "No servo board is connected; the arm and its physics are simulated." : "");
    if (p.textContent !== t) p.textContent = t;
  }
  setInterval(() => { try { tick(); } catch (e) { /* optional */ } }, 100);
})();
/* ---- end servo panel (owner Dec 14) */

/* ---- owner Dec 14: "this data huge needs to be in engineer tab next to each arm": every arm card on the Engineer tab
   (#cells) shows the six servo pulses its QNX process sends (same channels and ranges as the focus card's panel). */
(function () {
  const CH = [["Base", 602, 1012], ["Shoulder", 602, 1012], ["Elbow", 602, 1012], ["Wrist pitch", 602, 1012], ["Wrist roll", 602, 1012], ["Gripper", 620, 930]];
  const built = new WeakMap();
  function ensure(card) {
    let b = built.get(card); if (b) return b;
    const cv = card.querySelector("canvas"); if (!cv) return null;
    const box = document.createElement("div"); box.className = "cservo";
    const h = document.createElement("div"); h.className = "cservo-h"; h.textContent = "Servo signals ";
    const n = document.createElement("span"); n.className = "cservo-n"; h.append(n); box.append(h);
    const g = document.createElement("div"); g.className = "cservo-g";
    const rows = CH.map(([name]) => { const l = document.createElement("span"); l.className = "cs-l"; l.textContent = name;
      const t = document.createElement("span"); t.className = "cs-t"; const f = document.createElement("i"); t.append(f);
      const v = document.createElement("span"); v.className = "cs-v"; g.append(l, t, v); return { f, v }; });
    box.append(g); cv.after(box); b = { box, n, rows }; built.set(card, b); return b;
  }
  function tick() {
    const S = window.__VERRA_S || {}, cards = document.querySelectorAll("#cells .cell"); if (!cards.length || !S.joints) return;
    for (const card of cards) {
      const m = /cell (\d+)/i.exec(card.title || ""); if (!m) continue;
      const b = ensure(card); if (!b) continue;
      const j = S.joints.get(+m[1]), sv = j && Array.isArray(j.servo) ? j.servo : null;
      const note = sv ? (j.servo_mode === "dry" ? "PCA9685 at 50 Hz · no board connected" : "PCA9685 at 50 Hz") : "not running on this arm";
      if (b.n.textContent !== note) b.n.textContent = note;
      sv ? sv.forEach((c, i) => { const [, lo, hi] = CH[i], pct = Math.max(0, Math.min(100, (c - lo) / (hi - lo) * 100));
          b.rows[i].f.style.width = pct.toFixed(1) + "%"; const t = String(c); if (b.rows[i].v.textContent !== t) b.rows[i].v.textContent = t; })
         : b.rows.forEach((r) => { r.f.style.width = "0"; if (r.v.textContent !== "-") r.v.textContent = "-"; });
    }
  }
  setInterval(() => { try { tick(); } catch (e) { /* optional */ } }, 150);
})();
/* ---- end servo on arm cards (owner Dec 14) */
