// SPDX-License-Identifier: MIT
// Verra 3D view: three.js (WebGLRenderer) with the film's Blender models. Same telemetry as the 2D view.
// Models are Z-up (film/models/MODELS.md): everything lives in one group rotated -90 deg about X.
import * as THREE from "./vendor/three-0.170.0/three.module.min.js";
import { GLTFLoader } from "./vendor/three-0.170.0/GLTFLoader.js";
import { OrbitControls } from "./vendor/three-0.170.0/OrbitControls.js";
import { mergeGeometries } from "./vendor/three-0.170.0/BufferGeometryUtils.js";
import { RoomEnvironment } from "./vendor/three-0.170.0/RoomEnvironment.js";
import { EffectComposer } from "./vendor/three-0.170.0/EffectComposer.js";
import { RenderPass } from "./vendor/three-0.170.0/RenderPass.js";
import { GTAOPass } from "./vendor/three-0.170.0/GTAOPass.js";
import { BokehPass } from "./vendor/three-0.170.0/BokehPass.js";
import { OutputPass } from "./vendor/three-0.170.0/OutputPass.js";

const MAX_ROBOTS = 1024, MAX_ITEMS = 3000, RACK_ITEMS_M = 16;
let RACK_H = 1.0;                                     // v1 rack top; v2 (film/models_v2): tote inner floor in a bay at 0.62 -> 0.60   // rack contents drawn within 16 m of the camera

export async function start(wrap, api) {
  const { S, ARM, STATE_COL, kindNum } = api;
  const CMv = () => (S.map && S.map.fixed && +S.map.fixed.grid_m) || 0.5;          // grid size from brain map.fixed (v2.0: 0.75)
  const canvas = document.createElement("canvas"); canvas.className = "gl3d";
  let renderer;
  try {
    renderer = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: "high-performance", preserveDrawingBuffer: !!api.capture });   // capture: frames can be read back
  } catch (e) { return { ok: false, why: "WebGL is not available" }; }
  const gl = renderer.getContext();
  const dbg = gl.getExtension("WEBGL_debug_renderer_info");
  const gpu = dbg ? gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
  const CINEMA = !!api.cinema, V2 = !!api.v2;
  const FILM = CINEMA || api.look !== "flat";        // the live page shows the film's world too (owner, Dec 13); ?look=flat = the old flat look
  if (V2) RACK_H = 0.60;
  renderer.setPixelRatio(CINEMA ? 2 : Math.min(2, window.devicePixelRatio || 1));     // cinema: 2x supersampling (the page is 1920x1080)
  renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  renderer.outputColorSpace = THREE.SRGBColorSpace; renderer.toneMapping = THREE.ACESFilmicToneMapping; renderer.toneMappingExposure = 1.05;
  wrap.append(canvas);

  const scene = new THREE.Scene();
  scene.background = new THREE.Color(0xd9dee5);
  scene.fog = new THREE.Fog(0xd9dee5, 40, 90);
  const camera = new THREE.PerspectiveCamera(38, 2, 0.1, 200); camera.layers.enable(1);
  const root = new THREE.Group(); root.rotation.x = -Math.PI / 2; scene.add(root);   // Z-up world inside

  let envTex = null, poolMesh = null;
  const hemi = new THREE.HemisphereLight(0xffffff, 0xb9c2cc, FILM ? 0.35 : 1.1); scene.add(hemi);
  const sun = new THREE.DirectionalLight(0xffffff, FILM ? 2.6 : 2.2);
  sun.castShadow = true; sun.shadow.mapSize.set(CINEMA ? 4096 : 2048, CINEMA ? 4096 : 2048); sun.shadow.bias = -0.0003; sun.shadow.normalBias = 0.02;
  const tI0 = performance.now(); window.__verraInit = {};
  if (FILM) {
    // product-film look: image-based light from a procedural studio room (three's RoomEnvironment), ACES, soft 4k shadows
    const pmrem = new THREE.PMREMGenerator(renderer); envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture; scene.environment = envTex; scene.environmentIntensity = 0.55;
    scene.background = new THREE.Color(0xc9d0d8); scene.fog = new THREE.Fog(0xc9d0d8, 35, 95);
    sun.shadow.radius = 3; renderer.toneMappingExposure = 1.0;
  }
  scene.add(sun); scene.add(sun.target);
  window.__verraInit.env = Math.round(performance.now() - tI0);

  // ---------------------------------------------------------------- models
  const loader = new GLTFLoader();
  const names = ["arm_base", "arm_turret", "arm_upper", "arm_fore", "arm_wrist", "robot", "tote", "camera_rig"];
  const names2 = ["arm_base", "arm_turret", "arm_upper", "arm_fore", "arm_wrist", "robot", "tote_stock", "tote_order", "camera_rig", "rack_bay", "person", "dock_door", "truck", "tool_cup", "tool_gripper_body", "tool_finger"];
  const M = {};
  // a model fetch can fail while the server is busy (e.g. building a large run log): retry each one up to 4 times
  const loadOne = (url, n) => new Promise((ok, bad) => { let tries = 0; const go = () => loader.load(url, (g) => { M[n] = g.scene; ok(); }, undefined, (e) => { if (++tries < 4) setTimeout(go, 500 * tries); else bad(e); }); go(); });
  const tM0 = performance.now();
  if (V2) await Promise.all(names2.map((n) => loadOne("models_v2/" + n + ".glb", n)).concat(["tote"].map((n) => loadOne("models/" + n + ".glb", n))));   // v2 has its own copies; only the v1 tote is still used
  else await Promise.all(names.map((n) => loadOne("models/" + n + ".glb", n)));
  window.__verraInit.models = Math.round(performance.now() - tM0);
  const shadowAll = (o) => o.traverse((c) => { if (c.isMesh) { c.castShadow = true; c.receiveShadow = true; } });

  // bake a glb into per-material merged geometries (for InstancedMesh)
  function bake(sceneObj, dz) {
    sceneObj.updateMatrixWorld(true);
    const byMat = new Map();
    sceneObj.traverse((c) => {
      if (!c.isMesh) return;
      const g = c.geometry.clone(); g.applyMatrix4(c.matrixWorld); if (dz) g.translate(0, 0, dz);
      for (const k of Object.keys(g.attributes)) if (!["position", "normal"].includes(k)) g.deleteAttribute(k);
      const key = c.material.uuid; if (!byMat.has(key)) byMat.set(key, { mat: c.material, geos: [] }); byMat.get(key).geos.push(g.index ? g.toNonIndexed() : g);
    });
    return [...byMat.values()].map(({ mat, geos }) => ({ mat, geo: mergeGeometries(geos) }));
  }
  function instanced(parts, n) {
    return parts.map(({ mat, geo }) => { const m = new THREE.InstancedMesh(geo, mat, n); m.castShadow = true; m.receiveShadow = true; m.count = 0; m.frustumCulled = false; root.add(m); return m; });
  }

  // ---------------------------------------------------------------- the floor, racks, markings (rebuilt per map)
  let floorGroup = null, rackTotes = null, rackIndex = new Map(), mapKey = "";
  const toteParts = bake(M.tote, 0);
  const toteBlue = new THREE.MeshStandardMaterial({ color: new THREE.Color(0.05, 0.18, 0.45), roughness: 0.6 });
  const toteGeoOnRack = mergeGeometries(toteParts.map((p) => p.geo)).translate(0, 0, -0.30 + RACK_H);
  // the world's tote is larger than the film's tote.glb (interior 0.60 x 0.40 x 0.20 vs 0.40 x 0.30 x 0.20, Fable Dec 13):
  // totes on robots, at docks and on the belt are drawn at the world's size so items sit inside; rack slots (0.5 m grid)
  // keep the film's size. TODO: read "tote":[sx,sy,sz] from world skus once worldsim sends it.
  // per-type tote size (v2.0): stock 0.60 x 0.40, order 0.40 x 0.30 unless world skus "tote" says otherwise
  function toteDims(id) {
    const ts = S.toteSize; const order = id >= 5000;
    if (Array.isArray(ts)) return order ? [0.40, 0.30, 0.20] : ts;
    if (ts && typeof ts === "object") { const v = order ? (ts.order || ts.order_tote) : (ts.stock || ts.stock_tote); if (Array.isArray(v)) return v; }
    return order ? [0.40, 0.30, 0.20] : [0.60, 0.40, 0.20];
  }
  const ts3 = new THREE.Vector3();
  function toteScale(id, onRack) {
    if (onRack && CMv() < 0.7) return ts3.set(1, 1, 1);  // a 0.5 m slot cannot hold a 0.6 m tote: film size there
    const d = toteDims(id); return ts3.set(d[0] / 0.40, d[1] / 0.30, (d[2] || 0.20) / 0.20);
  }
  const toteGeoFloor = mergeGeometries(toteParts.map((p) => p.geo)).translate(0, 0, -0.30);
  // ---------------------------------------------------------------- the building (cinema): walls to height, ceiling lights,
  // light pools, painted lane lines. The map gives the outer wall cells; the walls between the camera and the floor are hidden.
  const WALL_H = 6.5, CEIL_H = 8.0; let bld = null;
  function buildBuilding(m, walls, cells, W, H) {
    if (bld) for (const g of Object.values(bld)) if (g && g.parent) g.parent.remove(g);
    bld = { n: new THREE.Group(), s: new THREE.Group(), e: new THREE.Group(), w: new THREE.Group(), top: new THREE.Group() };
    for (const g of Object.values(bld)) floorGroup.add(g);
    const wallMat = new THREE.MeshStandardMaterial({ color: 0xe4e7ea, roughness: 0.85 });
    const dadoMat = new THREE.MeshStandardMaterial({ color: 0x8fb9b4, roughness: 0.7 });
    const cm = CMv(), mtx = new THREE.Matrix4();
    const side = (i, j) => j === m.h - 1 ? "n" : j === 0 ? "s" : i === m.w - 1 ? "e" : "w";
    const groups = { n: [], s: [], e: [], w: [] };
    for (const [x, y, i, j] of walls) groups[side(i, j)].push([x, y]);
    for (const k of Object.keys(groups)) { const L = groups[k]; if (!L.length) continue;
      const im = new THREE.InstancedMesh(new THREE.BoxGeometry(cm, cm, WALL_H), wallMat, L.length); const dd = new THREE.InstancedMesh(new THREE.BoxGeometry(cm * 1.01, cm * 1.01, 0.06), dadoMat, L.length);
      L.forEach(([x, y], q) => { mtx.makeTranslation(x, y, WALL_H / 2); im.setMatrixAt(q, mtx); mtx.makeTranslation(x, y, 1.2); dd.setMatrixAt(q, mtx); });
      im.castShadow = true; im.receiveShadow = true; bld[k].add(im, dd); }
    // ceiling: dark deck with rows of linear LED fixtures every 6 m; each throws a soft light pool on the floor
    const deck = new THREE.Mesh(new THREE.PlaneGeometry(W, H), new THREE.MeshStandardMaterial({ color: 0x4a5056, roughness: 0.9, side: THREE.DoubleSide }));
    deck.position.set(W / 2, H / 2, CEIL_H); bld.top.add(deck);
    const fx = [], step = 6;
    for (let x = step / 2; x < W; x += step) for (let y = step / 2; y < H; y += step) fx.push([x, y]);
    const lamp = new THREE.InstancedMesh(new THREE.BoxGeometry(2.4, 0.22, 0.08), new THREE.MeshBasicMaterial({ color: 0xffffff, toneMapped: false }), fx.length);
    fx.forEach(([x, y], q) => { mtx.makeTranslation(x, y, CEIL_H - 0.6); lamp.setMatrixAt(q, mtx); }); bld.top.add(lamp);
    const pc = document.createElement("canvas"); pc.width = pc.height = 128; const pg = pc.getContext("2d"); const gr = pg.createRadialGradient(64, 64, 4, 64, 64, 64);
    gr.addColorStop(0, "rgba(255,250,240,0.55)"); gr.addColorStop(1, "rgba(255,250,240,0)"); pg.fillStyle = gr; pg.fillRect(0, 0, 128, 128);
    const pt = new THREE.CanvasTexture(pc); pt.colorSpace = THREE.SRGBColorSpace;
    const pool = new THREE.InstancedMesh(new THREE.PlaneGeometry(5.5, 4.2), new THREE.MeshBasicMaterial({ map: pt, transparent: true, depthWrite: false, blending: THREE.AdditiveBlending, opacity: 0.35 }), fx.length);
    fx.forEach(([x, y], q) => { mtx.makeTranslation(x, y, 0.004); pool.setMatrixAt(q, mtx); }); pool.renderOrder = 1; floorGroup.add(pool); poolMesh = pool;
    if (typeof QL !== "undefined" && QL.level === "low") pool.visible = false;
    // painted lane lines: a yellow line along every rack edge that faces an aisle, and around each picking cell's docks
    const rows = m.rows || []; const segs = [];
    const isR = (i, j) => (rows[j] || "")[i] === "#";
    for (let j = 0; j < m.h; j++) for (let i = 0; i < m.w; i++) { if (!isR(i, j)) continue; const x = (i + 0.5) * cm, y = (j + 0.5) * cm;
      if (!isR(i + 1, j)) segs.push([x + cm / 2 + 0.06, y, 0.06, cm]); if (!isR(i - 1, j)) segs.push([x - cm / 2 - 0.06, y, 0.06, cm]);
      if (!isR(i, j + 1)) segs.push([x, y + cm / 2 + 0.06, cm, 0.06]); if (!isR(i, j - 1)) segs.push([x, y - cm / 2 - 0.06, cm, 0.06]); }
    if (segs.length) { const ln = new THREE.InstancedMesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshStandardMaterial({ color: 0xe9c43b, roughness: 0.55 }), segs.length);
      segs.forEach(([x, y, sx, sy], q) => { mtx.makeScale(sx, sy, 1).setPosition(x, y, 0.003); ln.setMatrixAt(q, mtx); }); ln.receiveShadow = true; floorGroup.add(ln); }
    bld.W = W; bld.H = H;
  }
  function buildingCull() {         // hide the walls between the camera and the floor, and the roof when the camera is above it
    if (!bld) return; const cx = camera.position.x, cy = -camera.position.z, cz = camera.position.y;
    bld.s.visible = cy > 0.5; bld.n.visible = cy < bld.H - 0.5; bld.w.visible = cx > 0.5; bld.e.visible = cx < bld.W - 0.5; bld.top.visible = cz < CEIL_H - 0.3;
  }
  // level of detail (v2): the detailed models (1.5-1.8k triangles each) only near the camera; beyond LOD_M a few boxes
  let rackLOD = null, rackPosts = [], shelfPosts = [], rackCells = null, tabs = null, rackRailZ = 0.565, rackHc = 0.375, rackIndexList = [];
  const LOD_M = () => CINEMA ? 30 : ({ high: 18, medium: 12, low: 8 })[QL.level] || 12;
  const matOf = (obj, name) => { let m = null; obj.traverse((c) => { if (!m && c.isMesh && c.material && c.material.name === name) m = c.material; }); return m; };
  function boxesGeo(list) { return mergeGeometries(list.map(([sx, sy, sz, x, y, z]) => { const g = new THREE.BoxGeometry(sx, sy, sz).translate(x, y, z); g.deleteAttribute("uv"); return g; })); }
  function lowBay() {                // 4 uprights, 2 beams, a deck: the far version of rack_bay (deck top 0.594)
    const u = matOf(M.rack_bay, "rack_upright") || new THREE.MeshStandardMaterial({ color: 0x2f5f9e }), b = matOf(M.rack_bay, "rack_beam") || new THREE.MeshStandardMaterial({ color: 0xe0a030 }), d = matOf(M.rack_bay, "rack_deck") || new THREE.MeshStandardMaterial({ color: 0xc8ccd0 });
    const e = 0.34;
    return [{ mat: u, geo: boxesGeo([[0.06, 0.06, 0.95, -e, -e, 0.475], [0.06, 0.06, 0.95, e, -e, 0.475], [0.06, 0.06, 0.95, -e, e, 0.475], [0.06, 0.06, 0.95, e, e, 0.475]]) },
            { mat: b, geo: boxesGeo([[0.72, 0.05, 0.08, 0, -e, 0.55], [0.72, 0.05, 0.08, 0, e, 0.55]]) }, { mat: d, geo: boxesGeo([[0.70, 0.70, 0.03, 0, 0, 0.58]]) }];
  }
  function lowTote(obj, dm) {        // floor and four walls: the far version of a tote (origin = inner floor)
    const m = matOf(obj, "tote_blue") || new THREE.MeshStandardMaterial({ color: 0x3b78c0 }); const [L, W, H] = dm, t = 0.02;
    return [{ mat: m, geo: boxesGeo([[L + 2 * t, W + 2 * t, t, 0, 0, -t / 2], [t, W + 2 * t, H, L / 2 + t / 2, 0, H / 2], [t, W + 2 * t, H, -L / 2 - t / 2, 0, H / 2], [L, t, H, 0, W / 2 + t / 2, H / 2], [L, t, H, 0, -W / 2 - t / 2, H / 2]]) }];
  }
  function rackLodTick() {           // re-split near/far when the camera moved a metre or the quality changed
    if (!rackLOD) return; const cx = camera.position.x, cy = -camera.position.z, cz = camera.position.y, key = Math.round(cx) + "," + Math.round(cy) + "," + Math.round(cz) + "," + LOD_M();
    if (rackLOD.at === key) return; rackLOD.at = key; const R = LOD_M(), mtx = new THREE.Matrix4(); let nn = 0, nf = 0;
    for (const [x, y] of rackLOD.rk) { mtx.makeScale(rackLOD.sc, rackLOD.sc, 1).setPosition(x, y, 0); const nearOne = Math.hypot(x - cx, y - cy, cz) < R;
      for (const im of nearOne ? rackLOD.near : rackLOD.far) im.setMatrixAt(nearOne ? nn : nf, mtx); if (nearOne) nn++; else nf++; }
    for (const im of rackLOD.near) { im.count = nn; im.instanceMatrix.needsUpdate = true; } for (const im of rackLOD.far) { im.count = nf; im.instanceMatrix.needsUpdate = true; }
  }
  const stockCache = new Map();
  function stockItems(tid, n, sku) {   // n items laid out in the tote's grid (3 x 2 per layer), the product's kind for the colour
    const key = tid + ":" + n; if (stockCache.has(key)) return stockCache.get(key);
    const k = (S.skus || []).find((x) => x.sku === sku); const kind = k ? k.kind : "box"; const out = [];
    for (let i = 0; i < Math.min(n, 18); i++) { const c = i % 3, r = Math.floor(i / 3) % 2, l = Math.floor(i / 6); out.push([-(tid * 100 + i), kind, (c - 1) * 0.17, (r - 0.5) * 0.17, l * 0.07, 0, 0.14, 0.12, 0.065, 0]); }
    stockCache.set(key, out); if (stockCache.size > 4000) stockCache.delete(stockCache.keys().next().value); return out;
  }
  let concrete = null;
  function concreteTex() {           // polished concrete: soft mottling + faint saw-cut joints every 3 m, generated once
    if (concrete) return concrete;
    const c = document.createElement("canvas"); c.width = c.height = 512; const g = c.getContext("2d");
    g.fillStyle = "#dfe2e5"; g.fillRect(0, 0, 512, 512);
    let seed = 7; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
    for (let i = 0; i < 2600; i++) { const x = rnd() * 512, y = rnd() * 512, r = 4 + rnd() * 26; g.fillStyle = "rgba(" + (rnd() < 0.5 ? "255,255,255" : "120,126,132") + "," + (0.025 + rnd() * 0.035) + ")"; g.beginPath(); g.arc(x, y, r, 0, 7); g.fill(); }
    g.strokeStyle = "rgba(90,96,102,.35)"; g.lineWidth = 2; g.strokeRect(1, 1, 510, 510);
    concrete = new THREE.CanvasTexture(c); concrete.colorSpace = THREE.SRGBColorSpace; concrete.wrapS = concrete.wrapT = THREE.RepeatWrapping; concrete.anisotropy = 8;
    concrete.repeat.set(20, 20); return concrete;
  }
  function buildFloor(m) {
    const tB0 = performance.now();
    if (floorGroup) { root.remove(floorGroup); floorGroup.traverse((o) => { if (o.geometry) o.geometry.dispose(); }); }
    floorGroup = new THREE.Group(); root.add(floorGroup);
    const W = m.w * CMv(), H = m.h * CMv();
    const floor = new THREE.Mesh(new THREE.PlaneGeometry(W + 4, H + 4), FILM ? new THREE.MeshStandardMaterial({ color: 0xb9bec4, roughness: 0.38, metalness: 0.0, map: concreteTex() })
      : new THREE.MeshStandardMaterial({ color: 0xeceff2, roughness: 0.92 }));
    floor.position.set(W / 2, H / 2, 0); floor.receiveShadow = true; floorGroup.add(floor);
    const cells = { "#": [], "H": [], "C": [], "O": [], "M": [], "X": [], "K": [], "W": [] };
    const rows = m.rows || [];
    for (let j = 0; j < m.h; j++) for (let i = 0; i < m.w; i++) { const ch = (rows[j] || "")[i]; if (cells[ch]) cells[ch].push([(i + 0.5) * CMv(), (j + 0.5) * CMv(), i, j]); }
    const mtx = new THREE.Matrix4();
    const tiles = (list, color, h, sz, z) => {
      if (!list.length) return null;
      const im = new THREE.InstancedMesh(new THREE.BoxGeometry(sz, sz, h), new THREE.MeshStandardMaterial({ color, roughness: 0.8 }), list.length);
      list.forEach(([x, y], k) => { mtx.makeTranslation(x, y, z + h / 2); im.setMatrixAt(k, mtx); });
      im.receiveShadow = true; floorGroup.add(im); return im;
    };
    tiles(cells["H"], 0xf2c230, 0.004, CMv() * 0.9, 0.001);              // the human's walkway, painted yellow
    tiles(cells["C"], 0x4fd1c5, 0.004, CMv() * 0.92, 0.001); tiles(cells["O"], 0x2fa79c, 0.004, CMv() * 0.92, 0.001);
    tiles(cells["M"], 0xc98bd8, 0.004, CMv() * 0.92, 0.001); tiles(cells["X"], 0x5fcf8f, 0.004, CMv() * 0.92, 0.001);
    tiles(cells["K"], 0x9fd8b8, 0.004, CMv() * 0.8, 0.001);
    const ogs = docksOf(m).map((o) => outGeom(m, o));   // each outbound belt leaves through its own opening in the outer wall
    // the wall opens for each dock door: 1.1 m for a lone belt; neighbouring docks closer than a door share one wide opening
    const dks = docksOf(m), half = (o) => { const g = Math.min(9, ...dks.filter((q) => q !== o).map((q) => Math.hypot(q[0] - o[0], q[1] - o[1]))); return FILM && V2 ? Math.max(0.55, Math.min(1.3, g / 2 + 0.05)) : 0.55; };
    const inBelt = (x, y) => ogs.some((og) => Math.abs((x - og.o[0]) * og.dir[1] - (y - og.o[1]) * og.dir[0]) < half(og.o) && ((x - og.o[0]) * og.dir[0] + (y - og.o[1]) * og.dir[1]) > -0.3);
    const walls = cells["W"].filter(([x, y, i, j]) => (i === 0 || j === 0 || i === m.w - 1 || j === m.h - 1) && !inBelt(x, y));
    const wim = FILM ? null : tiles(walls, 0xc4cbd3, 0.5, CMv(), 0); if (wim) wim.castShadow = true;
    if (FILM) buildBuilding(m, walls, cells, W, H);
    // racks: uprights frame as one instanced box per slot (shelf top at RACK_H), stock totes instanced on top
    const rk = cells["#"];
    if (V2) {
      // drive-under rack (owner: "totes look like they go through shelves"): robots drive under every rack cell to lift the
      // stored tote, so below 0.58 m there is nothing but four corner posts. The tote's long edges rest on two side rails at
      // RACK_H - 0.02 (tote bottom 0.608 m, a loaded robot's tote top is 0.52 m); bracing only above the tote (0.86 m).
      const cm = CMv(), hc = cm / 2, mU = matOf(M.rack_bay, "rack_upright") || new THREE.MeshStandardMaterial({ color: 0x2f5f9e, roughness: 0.5, metalness: 0.4 });
      const mB = matOf(M.rack_bay, "rack_beam") || new THREE.MeshStandardMaterial({ color: 0xe0a030, roughness: 0.5, metalness: 0.3 });
      const isR = new Set(rk.map(([, , i, j]) => i + "," + j)), corners = new Map();
      for (const [x, y] of rk) for (const sx of [-1, 1]) for (const sy of [-1, 1]) { const k = Math.round((x + sx * hc) * 100) + "," + Math.round((y + sy * hc) * 100); corners.set(k, [x + sx * hc, y + sy * hc]); }   // on the grid corner, shared by neighbouring slots
      const POST_H = 0.92, RAIL_Z = RACK_H + 0.008 - 0.012 - 0.015, dz = toteDims(1000);   // rail top + tab (1.2 cm) = the stored tote's bottom
      const post = new THREE.InstancedMesh(new THREE.BoxGeometry(0.045, 0.045, POST_H), mU, corners.size); let q = 0;
      rackPosts = [];
      for (const [x, y] of corners.values()) { mtx.makeTranslation(x, y, POST_H / 2); post.setMatrixAt(q++, mtx); rackPosts.push([x, y]); }
      // rails run post to post along x on every slot's two long sides (shared by neighbours), all at one height; one top frame
      // joins the post tops; the stored tote rests on four latch tabs that reach in from the rails under its rim
      const edgesX = new Map(), edgesY = new Map();
      for (const [x, y] of rk) { for (const sy of [-1, 1]) edgesX.set(Math.round(x * 100) + "," + Math.round((y + sy * hc) * 100), [x, y + sy * hc]);
                                for (const sx of [-1, 1]) edgesY.set(Math.round((x + sx * hc) * 100) + "," + Math.round(y * 100), [x + sx * hc, y]); }
      const rail = new THREE.InstancedMesh(new THREE.BoxGeometry(cm - 0.045, 0.035, 0.03), mB, edgesX.size); q = 0;
      for (const [x, y] of edgesX.values()) { mtx.makeTranslation(x, y, RAIL_Z); rail.setMatrixAt(q++, mtx); }
      const topX = new THREE.InstancedMesh(new THREE.BoxGeometry(cm - 0.045, 0.03, 0.03), mU, edgesX.size); q = 0;
      for (const [x, y] of edgesX.values()) { mtx.makeTranslation(x, y, POST_H - 0.015); topX.setMatrixAt(q++, mtx); }
      const topY = new THREE.InstancedMesh(new THREE.BoxGeometry(0.03, cm - 0.045, 0.03), mU, edgesY.size); q = 0;
      for (const [x, y] of edgesY.values()) { mtx.makeTranslation(x, y, POST_H - 0.015); topY.setMatrixAt(q++, mtx); }
      tabs = new THREE.InstancedMesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ color: 0x3a4250, roughness: 0.4, metalness: 0.6 }), rk.length * 4);
      tabs.count = 0; tabs.frustumCulled = false; tabs.castShadow = true;
      for (const im of [post, rail, topX, topY]) { im.castShadow = true; im.receiveShadow = true; floorGroup.add(im); }
      floorGroup.add(tabs); rackRailZ = RAIL_Z; rackHc = hc; rackIndexList = rk;
      rackLOD = null; rackCells = isR;
    } else {
    const rim = new THREE.InstancedMesh(new THREE.BoxGeometry(CMv() * 0.94, CMv() * 0.94, RACK_H), new THREE.MeshStandardMaterial({ color: 0x8a96a3, roughness: 0.55, metalness: 0.3 }), Math.max(1, rk.length));
    rk.forEach(([x, y], k) => { mtx.makeTranslation(x, y, RACK_H / 2); rim.setMatrixAt(k, mtx); });
    rim.castShadow = true; rim.receiveShadow = true; floorGroup.add(rim); }
    rackTotes = new THREE.InstancedMesh(toteGeoOnRack, toteBlue, Math.max(1, rk.length)); rackTotes.castShadow = true; rackTotes.receiveShadow = true;
    rackIndex = new Map(); rk.forEach(([x, y, i, j], k) => { rackIndex.set(i + "," + j, k); mtx.makeScale(0, 0, 0); rackTotes.setMatrixAt(k, mtx); });
    rackTotes.userData.pos = rk; floorGroup.add(rackTotes);
    // lights and camera fit the floor
    sun.position.set(W * 0.3, 30, -H * 0.2 - 10); sun.target.position.set(W / 2, 0, -H / 2);
    const sc = sun.shadow.camera; const r = Math.max(W, H) * 0.62; sc.left = -r; sc.right = r; sc.top = r; sc.bottom = -r; sc.near = 1; sc.far = 90; sc.updateProjectionMatrix();
    home(W, H);
    const tB1 = performance.now(); buildArms(m); const tB2 = performance.now(); buildStations(m);
    window.__verraBuild = { floor: Math.round(tB1 - tB0), arms: Math.round(tB2 - tB1), stations: Math.round(performance.now() - tB2), firstFrame: null }; bFirst = true;
  }
  let bFirst = false;

  // ---------------------------------------------------------------- arms (one hierarchy per cell, posed from q)
  let arms = [];
  const TOOL_RACK = [0.00, 0.45, 0.45];             // common/verra.h VR_TOOL_RACK_X/Y/Z
  function buildArms(m) {
    for (const a of arms) root.remove(a.g);
    arms = [];
    for (const cl of m.cells || []) {
      if (!cl.base) continue;
      const g = new THREE.Group(); g.position.set(cl.base[0], cl.base[1], 0);
      const base = M.arm_base.clone(); g.add(base);
      const yaw = new THREE.Group(); yaw.position.set(0, 0, ARM.H0); g.add(yaw); yaw.add(M.arm_turret.clone());
      const sh = new THREE.Group(); yaw.add(sh); sh.add(M.arm_upper.clone());
      const el = new THREE.Group(); el.position.set(ARM.L1, 0, 0); sh.add(el); el.add(M.arm_fore.clone());
      const wr = new THREE.Group(); wr.position.set(ARM.L2, 0, 0); el.add(wr); const wclone = M.arm_wrist.clone(); wr.add(wclone);
      const tip = new THREE.Object3D(); tip.position.set(ARM.L3, 0, 0); wr.add(tip);
      // v1.5 tool change: the suction cup (from the film model) or a two-finger gripper (drawn here)
      const cup = []; wclone.traverse((c) => { if (c.isMesh && /^cup/.test(c.name || (c.parent && c.parent.name) || "")) cup.push(c); });
      const fingers = new THREE.Group(); fingers.position.set(ARM.L3 - 0.07, 0, 0);
      const fm = new THREE.MeshStandardMaterial({ color: 0x2b3440, roughness: 0.4, metalness: 0.5 });
      const palm = new THREE.Mesh(new THREE.BoxGeometry(0.04, 0.12, 0.05), fm); fingers.add(palm);
      for (const sgn of [-1, 1]) { const f = new THREE.Mesh(new THREE.BoxGeometry(0.1, 0.014, 0.03), fm); f.position.set(0.06, sgn * 0.045, 0); fingers.add(f); }
      fingers.visible = false; wr.add(fingers);
      let cupG = null, fingL = null, fingR = null;
      if (V2) {                                        // models_v2: tool_cup / tool_gripper_body + two tool_finger at the wrist mount (L3,0,0)
        cupG = new THREE.Group(); cupG.position.set(ARM.L3, 0, 0); cupG.add(M.tool_cup.clone()); wr.add(cupG); cup.length = 0; cup.push(cupG);
        fingers.clear(); fingers.position.set(ARM.L3, 0, 0); fingers.add(M.tool_gripper_body.clone());
        fingL = M.tool_finger.clone(); fingR = M.tool_finger.clone(); fingR.scale.y = -1; fingers.add(fingL, fingR);
      }
      // camera gantry over the bin dock: the film placed it at (0.95,-0.05) from the base; turn it onto our dock
      if (cl.bin && V2) {                               // models_v2 camera_rig: origin = the bin dock centre, post away from the arm
        const dx = cl.bin[0] - cl.base[0], dy = cl.bin[1] - cl.base[1];
        const rig = M.camera_rig.clone(); rig.position.set(dx, dy, 0); rig.rotation.z = Math.atan2(dy, dx); g.add(rig); rig.traverse((o) => o.layers.set(1));
        var postXY = [cl.bin[0] + dx * 0.6, cl.bin[1] + dy * 0.6];
      } else if (cl.bin) {
        const dx = cl.bin[0] - cl.base[0], dy = cl.bin[1] - cl.base[1];
        const rig = new THREE.Group(); rig.add(M.camera_rig.clone());
        const ang = Math.atan2(dy, dx) - Math.atan2(-0.05, 0.95); rig.rotation.z = ang;
        const fx = 0.95 * Math.cos(ang) + 0.05 * Math.sin(ang), fy = 0.95 * Math.sin(ang) - 0.05 * Math.cos(ang);
        rig.position.set(dx - fx, dy - fy, 0); g.add(rig); rig.traverse((o) => o.layers.set(1));   // gantry: main view only
        // the gantry's upright post stands at film (1.22, 0.40) from the arm base: its floor position, for the close-up camera
        var postXY = [cl.base[0] + dx - fx + 1.22 * Math.cos(ang) - 0.40 * Math.sin(ang), cl.base[1] + dy - fy + 1.22 * Math.sin(ang) + 0.40 * Math.cos(ang)];
      }
      // tool rack (CONTRACT v2.1: VR_TOOL_RACK (0, +0.45, 0.45) m in the cell frame; the cell frame is the floor's axes at the
      // arm base): a post and a cradle; the tool the arm is not wearing hangs in it, so a swap is seen as the two trading places
      const rackG = new THREE.Group(); rackG.position.set(TOOL_RACK[0], TOOL_RACK[1], 0); g.add(rackG);
      { const rm = new THREE.MeshStandardMaterial({ color: 0x59636b, roughness: 0.5, metalness: 0.6 });
        const post = new THREE.Mesh(new THREE.BoxGeometry(0.04, 0.04, 0.40), rm); post.position.set(0.11, 0.06, 0.20); rackG.add(post);
        const plate = new THREE.Mesh(new THREE.BoxGeometry(0.34, 0.12, 0.018), rm); plate.position.set(0.06, 0.03, 0.40); rackG.add(plate);
        const lip = new THREE.Mesh(new THREE.BoxGeometry(0.34, 0.012, 0.05), rm); lip.position.set(0.06, -0.03, 0.42); rackG.add(lip); }
      const spareTool = (mk) => { const h = new THREE.Group(); const o = mk(); h.add(o); h.rotation.y = Math.PI / 2;            // hangs tip down, like on the arm
        const bb = new THREE.Box3().setFromObject(o); const L = Math.max(0.02, bb.max.x); h.position.set(0.17, 0.03, 0.42 + L); rackG.add(h); return h; };
      const spareCup = spareTool(() => V2 ? M.tool_cup.clone() : new THREE.Mesh(new THREE.CylinderGeometry(0.03, 0.03, 0.08, 16).rotateZ(Math.PI / 2).translate(0.04, 0, 0), new THREE.MeshStandardMaterial({ color: 0x2b3440 })));
      const spareFing = spareTool(() => { const f = new THREE.Group(); if (V2) { f.add(M.tool_gripper_body.clone()); const a2 = M.tool_finger.clone(), b2 = M.tool_finger.clone(); b2.scale.y = -1; a2.position.y = 0.06; b2.position.y = -0.06; f.add(a2, b2); }
        else { const m2 = new THREE.MeshStandardMaterial({ color: 0x2b3440 }); f.add(new THREE.Mesh(new THREE.BoxGeometry(0.1, 0.12, 0.05).translate(0.05, 0, 0), m2)); } return f; });
      shadowAll(g); root.add(g);
      // the QNX fence on this arm (cell skill strike / rollback): a ring on the floor around the arm, red for a strike, amber for the rollback
      const alertRing = new THREE.Mesh(new THREE.RingGeometry(0.62, 0.74, 64), new THREE.MeshBasicMaterial({ color: 0xff2a1a, transparent: true, opacity: 0.9, toneMapped: false, depthWrite: false }));
      alertRing.position.set(0, 0, 0.007); alertRing.visible = false; g.add(alertRing);
      const six = babySpec(m);                            // owner Dec 13: keep OUR arm's look; six joints (the Baby Robot Arm's layout, scaled) drive it
      arms.push({ id: cl.id, g, yaw, sh, el, wr, tip, six, upperMesh: sh.children[0], foreMesh: el.children[0], oldMeshes: [base, yaw.children[0], sh.children[0], el.children[0]], rackG, base: cl.base, cup, fingers, cupG, fingL, fingR, alertRing, spareCup, spareFing, post: typeof postXY !== "undefined" ? postXY : null });
    }
  }
  // the QNX Baby Robot Arm design (open source; owner Dec 13), scaled up and built here from primitives (no files from that
  // repository): round base with the base servo, a shoulder bracket with the big servo body, two flat link plates for the upper
  // arm and the forearm, a wrist with roll and pitch servos, the two-finger servo gripper - and ours: a teal quick-change flange so
  // the suction cup can be worn instead (the other tool hangs on the rack). Six joints: base yaw, shoulder pitch, elbow pitch,
  // wrist roll, wrist pitch, gripper opening. Lengths from the brain map "arm" (qnx3, cell/BABY_ARM.md) when sent, else the contract's.
  function babySpec(m) {           // contract v2.2 draft (qnx3, the measured chain x6.25); the brain map "arm" overrides any of it
    const a = (m && m.arm) || {}, L = a.links || a, off = a.shoulder_offset || L.shoulder_offset || [-0.087, 0];
    return { H0: +(L.shoulder_h || L.base_h || L.H0 || 0.602), sx: +off[0], sy: +off[1], L1: +(L.upper || L.L1 || 0.750), L2: +(L.fore || L.L2 || 0.563), Ltool: +(L.tool || L.tool_len || 0.25),
      yaw0: +(a.yaw_zero || 0), limits: a.limits || null, order: a.joints || ["base_yaw", "shoulder_pitch", "elbow_pitch", "wrist_pitch", "wrist_roll", "gripper"] };
  }
  const BM = { plate: new THREE.MeshStandardMaterial({ color: 0xc8ced4, roughness: 0.35, metalness: 0.65 }), servo: new THREE.MeshStandardMaterial({ color: 0x1f2226, roughness: 0.55, metalness: 0.15 }),
    base: new THREE.MeshStandardMaterial({ color: 0x3b4248, roughness: 0.5, metalness: 0.3 }), horn: new THREE.MeshStandardMaterial({ color: 0xe8e8e8, roughness: 0.4 }),
    ours: new THREE.MeshStandardMaterial({ color: 0x15b5a8, roughness: 0.35, metalness: 0.3 }) };
  function buildBaby(sp) {
    const box = (x, y, z, mat, px, py, pz) => { const o = new THREE.Mesh(new THREE.BoxGeometry(x, y, z), mat); o.position.set(px || 0, py || 0, pz || 0); return o; };
    const cylZ = (r, h, mat, px, py, pz) => { const o = new THREE.Mesh(new THREE.CylinderGeometry(r, r, h, 28).rotateX(Math.PI / 2), mat); o.position.set(px || 0, py || 0, pz || 0); return o; };
    const cylY = (r, h, mat, px, py, pz) => { const o = new THREE.Mesh(new THREE.CylinderGeometry(r, r, h, 24), mat); o.position.set(px || 0, py || 0, pz || 0); return o; };
    const cylX = (r, h, mat, px, py, pz) => { const o = new THREE.Mesh(new THREE.CylinderGeometry(r, r, h, 24).rotateZ(Math.PI / 2), mat); o.position.set(px || 0, py || 0, pz || 0); return o; };
    const S2 = sp.L1 / 0.12;                              // the desktop arm's ~12 cm upper link scaled to ours: part sizes follow
    const k = Math.max(1, Math.min(8, S2)) * 0.0045;        // servo bodies scaled less than the links (adapted to our size)
    const g = new THREE.Group();
    const bh = 0.06 * sp.H0 / 0.55;
    g.add(cylZ(0.17, bh, BM.base, 0, 0, bh / 2));                                   // round base
    const yawG = new THREE.Group(); yawG.position.set(0, 0, bh); g.add(yawG);
    yawG.add(box(4.2 * k, 2.2 * k, 4 * k, BM.servo, 0, 0, 2 * k));                // base servo
    yawG.add(cylZ(0.12, 0.02, BM.plate, 0, 0, 4 * k + 0.01));                      // turntable
    const zs = sp.H0 - bh;                                                           // shoulder bracket up to the shoulder axis
    for (const sy of [-1, 1]) yawG.add(box(0.07, 0.014, zs + 0.04, BM.plate, 0, sy * 0.085, (zs + 0.04) / 2));
    yawG.add(box(5.4 * k, 2.6 * k, 4.8 * k, BM.servo, 0, -0.03, zs));               // the big shoulder servo body, visible in the bracket
    const shG = new THREE.Group(); shG.position.set(sp.sx || 0, sp.sy || 0, zs); yawG.add(shG);
    shG.add(cylY(0.03, 0.2, BM.horn, 0, 0, 0));
    for (const sy of [-1, 1]) shG.add(box(sp.L1 + 0.06, 0.012, 0.075, BM.plate, sp.L1 / 2, sy * 0.06, 0));      // upper arm: two flat link plates
    for (const fx of [0.3, 0.7]) shG.add(cylY(0.012, 0.12, BM.servo, sp.L1 * fx, 0, 0));                            // spacers
    const elG = new THREE.Group(); elG.position.set(sp.L1, 0, 0); shG.add(elG);
    elG.add(box(4.4 * k, 2.4 * k, 4.2 * k, BM.servo, 0, 0, 0)); elG.add(cylY(0.025, 0.15, BM.horn, 0, 0, 0));       // elbow servo
    for (const sy of [-1, 1]) elG.add(box(sp.L2 + 0.05, 0.010, 0.06, BM.plate, sp.L2 / 2, sy * 0.042, 0));     // forearm plates
    elG.add(cylY(0.01, 0.09, BM.servo, sp.L2 * 0.5, 0, 0));
    const wpG = new THREE.Group(); wpG.position.set(sp.L2, 0, 0); elG.add(wpG);                               // wrist pitch (q[3])
    wpG.add(box(3 * k, 1.8 * k, 3 * k, BM.servo, 0, 0, 0)); wpG.add(cylY(0.018, 0.1, BM.horn, 0, 0, 0));
    // our quick-change flange holds the tool at 90 degrees to the wrist: the tool axis is the wrist frame's -z; wrist roll (q[4]) turns about it
    const toolG = new THREE.Group(); toolG.rotation.y = Math.PI / 2; wpG.add(toolG);     // local +x of toolG = wrist -z
    const wrG = new THREE.Group(); toolG.add(wrG);
    const Lt = sp.Ltool, Lf = 0.06;                                                              // roll servo + flange, then the tool
    wrG.add(cylX(0.026, Lf, BM.servo, Lf / 2 + 0.02, 0, 0));
    const flange = cylX(0.036, 0.016, BM.ours, Lf + 0.03, 0, 0); wrG.add(flange);                                 // OUR quick-change flange
    const grip = new THREE.Group(); grip.position.set(Lf + 0.04, 0, 0); wrG.add(grip);                         // the two-finger servo gripper
    const Lg = Math.max(0.05, Lt - Lf - 0.09);
    grip.add(box(0.05, 0.075, 0.045, BM.servo, 0.025, 0, 0));
    const fL = box(Lg, 0.012, 0.03, BM.plate, 0.05 + Lg / 2, 0.03, 0), fR = box(Lg, 0.012, 0.03, BM.plate, 0.05 + Lg / 2, -0.03, 0); grip.add(fL, fR);
    const cupG = new THREE.Group(); cupG.position.set(Lf + 0.04, 0, 0); wrG.add(cupG);                         // the suction cup worn on our flange
    if (V2 && M.tool_cup) cupG.add(M.tool_cup.clone()); else { cupG.add(cylX(0.02, Lt - Lf - 0.06, BM.servo, (Lt - Lf - 0.06) / 2, 0, 0)); cupG.add(cylX(0.035, 0.02, BM.ours, Lt - Lf - 0.05, 0, 0)); }
    const tip = new THREE.Object3D(); tip.position.set(Lt, 0, 0); wrG.add(tip);                                // 0.25 m from the wrist-pitch axis
    return { g, yaw: yawG, sh: shG, el: elG, wp: wpG, wr: wrG, grip, fL, fR, cupG, tip, sp };
  }
  // v2.2 rack: it stands in the 0.15 m gap between the two docks (x = 0), so it is slim: a post on the arm side, a short arm over the
  // gap at the rack height, the spare tool hanging from it tip down - nothing wider than 0.10 m across x, so no tote touches it
  // v2.2: the old camera gantry stood over the old dock and now towers over the aisle. Six-joint cells get a compact camera instead:
  // a slim mast at the outer end of the stock tote with a camera head over the tote at 0.95 m, looking down (where the cell's frame comes from)
  function sixCamera(a, on) {
    for (const c of a.g.children) if (c.layers && c.layers.mask === 2 && c !== a.camLite) c.visible = !on;
    if (on && !a.camLite) { const cl = (S.map.cells || []).find((c) => c.id === a.id); if (!cl || !cl.bin) return;
      const bx = cl.bin[0] - cl.base[0], by = cl.bin[1] - cl.base[1], side = bx < 0 ? -1 : 1;
      const m = new THREE.MeshStandardMaterial({ color: 0x59636b, roughness: 0.5, metalness: 0.6 }), dark = new THREE.MeshStandardMaterial({ color: 0x1f2226, roughness: 0.4 });
      // owner Dec 14: the mast stood at the tote's outer end, in the lane the robots drive in on (totes went through it); it now
      // stands across the dock from the arm, on the cell edge (half a grid cell out; robots 0.51 wide clear it both sides), boom straight back over the tote
      const G = new THREE.Group(); const sy = by < 0 ? -1 : 1, my = by + sy * CMv() / 2; void side;
      const mast = new THREE.Mesh(new THREE.BoxGeometry(0.04, 0.04, 0.98), m); mast.position.set(bx, my, 0.49);
      const boom = new THREE.Mesh(new THREE.BoxGeometry(0.03, Math.abs(my - by) + 0.02, 0.03), m); boom.position.set(bx, (my + by) / 2, 0.97);
      const head = new THREE.Mesh(new THREE.BoxGeometry(0.07, 0.10, 0.05), dark); head.position.set(bx, by, 0.95);
      const lens = new THREE.Mesh(new THREE.CylinderGeometry(0.018, 0.018, 0.02, 16).rotateX(Math.PI / 2), new THREE.MeshStandardMaterial({ color: 0x15b5a8, emissive: 0x0a5a54, roughness: 0.2 })); lens.position.set(bx, by, 0.92);
      G.add(mast, boom, head, lens); shadowAll(G); a.g.add(G); a.camLite = G; }
    if (a.camLite) a.camLite.visible = on;
  }
  // v2.2 body (Fable/owner Dec 13: "goofy"): an industrial six-axis look at the real lengths instead of the old links stretched -
  // a low wide pedestal, a drum that turns with the base yaw, a shoulder housing, tapered upper arm and forearm with joint housings
  const ARMM = { body: new THREE.MeshStandardMaterial({ color: 0xeef1f3, roughness: 0.32, metalness: 0.05 }), teal: new THREE.MeshStandardMaterial({ color: 0x15b5a8, roughness: 0.35 }),
    dark: new THREE.MeshStandardMaterial({ color: 0x2b3136, roughness: 0.55, metalness: 0.3 }) };
  const cylAx = (r0, r1, len, ax, mat) => { const gm = new THREE.CylinderGeometry(r1, r0, len, 28); if (ax === "x") gm.rotateZ(-Math.PI / 2); else if (ax === "z") gm.rotateX(Math.PI / 2); return new THREE.Mesh(gm, mat); };
  function sixBody(a, on) {
    for (const o of a.oldMeshes || []) if (o) o.visible = !on;
    if (on && !a.body6) { const sp = a.six, B = []; const add = (parent, m, x, y, z) => { m.position.set(x || 0, y || 0, z || 0); parent.add(m); B.push(m); return m; };
      const H = sp.H0;
      add(a.g, new THREE.Mesh(new THREE.BoxGeometry(0.62, 0.62, 0.04), ARMM.dark), 0, 0, 0.02);                 // floor plate
      add(a.g, cylAx(0.24, 0.21, 0.16, "z", ARMM.body), 0, 0, 0.12);                                             // low wide pedestal
      add(a.g, cylAx(0.215, 0.215, 0.025, "z", ARMM.teal), 0, 0, 0.21);                                          // teal ring at the turn joint
      add(a.yaw, cylAx(0.19, 0.17, H - 0.24, "z", ARMM.body), 0, 0, -(H - 0.24) / 2 - 0.02 + 0.0);            // drum turning with the base yaw (from 0.22 m up to the shoulder)
      add(a.yaw, new THREE.Mesh(new THREE.BoxGeometry(0.30, 0.34, 0.24), ARMM.body), (sp.sx || 0) * 0.5, 0, -0.02);   // shoulder housing
      const shH = add(a.sh, cylAx(0.135, 0.135, 0.34, "y", ARMM.body), 0, 0, 0); add(a.sh, cylAx(0.137, 0.137, 0.05, "y", ARMM.teal), 0, 0.15, 0);
      add(a.sh, cylAx(0.095, 0.07, sp.L1, "x", ARMM.body), sp.L1 / 2, 0.02, 0);                                 // upper arm, tapering to the elbow
      add(a.el, cylAx(0.095, 0.095, 0.26, "y", ARMM.body), 0, 0, 0); add(a.el, cylAx(0.097, 0.097, 0.04, "y", ARMM.teal), 0, 0.12, 0);
      add(a.el, cylAx(0.07, 0.05, sp.L2, "x", ARMM.body), sp.L2 / 2, -0.02, 0);                                 // forearm
      add(a.wr, cylAx(0.06, 0.06, 0.16, "y", ARMM.body), 0, 0, 0); add(a.wr, cylAx(0.062, 0.062, 0.03, "y", ARMM.teal), 0, 0.07, 0);
      for (const m of B) { m.castShadow = true; m.receiveShadow = true; } a.body6 = B; }
    if (a.body6) for (const m of a.body6) m.visible = on;
  }
  function compactRack(a, rk) {
    const G = a.rackG; G.position.set(rk[0], rk[1], 0); G.rotation.set(0, 0, 0); G.scale.set(1, 1, 1);
    if (!a.rackSlim) { for (const c of G.children) if (c.isMesh) c.visible = false;
      const rm = new THREE.MeshStandardMaterial({ color: 0x59636b, roughness: 0.5, metalness: 0.6 }); const H = rk[2];
      const post = new THREE.Mesh(new THREE.BoxGeometry(0.035, 0.035, H + 0.03), rm); post.position.set(0, 0.07, (H + 0.03) / 2);
      const bar = new THREE.Mesh(new THREE.BoxGeometry(0.06, 0.13, 0.022), rm); bar.position.set(0, 0.015, H + 0.01);
      G.add(post, bar); a.rackSlim = [post, bar]; shadowAll(G); }
    root.updateMatrixWorld(true);
    for (const sp of [a.spareCup, a.spareFing]) { if (!sp) continue; sp.position.set(0, 0, 0); sp.updateMatrixWorld(true);
      const bb = new THREE.Box3().setFromObject(sp), cz = (bb.min.y + bb.max.y) / 2;          // three's y is our z (root is turned)
      const inv2 = new THREE.Matrix4().copy(G.matrixWorld).invert(), top = new THREE.Vector3(0, bb.max.y, 0); // tool's top in world
      const wTop = new THREE.Vector3().setFromMatrixPosition(sp.matrixWorld); wTop.y = bb.max.y;
      const local = wTop.clone().applyMatrix4(inv2);
      sp.position.set(0, -0.005, rk[2] - local.z); }
  }
  const tipW = new THREE.Vector3(), inv = new THREE.Matrix4();
  let armErr = 0, wristFixed = 0;
  function poseArms() {
    armErr = 0;
    for (const a of arms) {
      const j = S.joints.get(a.id); const qRaw = j && Array.isArray(j.q) ? j.q : [0, 1.2, -2.0, 0];
      const six = qRaw.length >= 6 || (j && /^baby/.test(j.arm || ""));
      // ease between joint samples over the sample interval (no snap): drawn angles go from where they were drawn to the new sample
      let q = qRaw, settled = true;
      if (six) { const now = api.vnow(), Q = a.qs || (a.qs = { from: qRaw.slice(), to: qRaw.slice(), t0: now, dt: 100, key: null, drawn: qRaw.slice() });
        const key = j && (j.rx || j.t) || qRaw.join(",");
        if (key !== Q.key) { if (Q.key != null) { Q.dt = Math.max(40, Math.min(300, now - Q.t0)); } Q.from = Q.drawn.slice(); Q.to = qRaw.slice(); Q.t0 = now; Q.key = key;
          if (Math.abs(Q.to[0] - Q.from[0]) > 3) Q.from = Q.to.slice(); }               // a jump of a whole turn (a re-sync): no sweep
        const u = /armease=0/.test(location.search) ? 1 : Math.min(1, (now - Q.t0) / Q.dt); settled = u >= 1;
        q = Q.to.map((v, i) => i === 5 ? v : Q.from[i] + (v - Q.from[i]) * u);
        const J = window.__armJump || (window.__armJump = { max: 0, maxDeg: 0, by: {} }); let mj = 0; for (let i = 0; i < 5; i++) mj = Math.max(mj, Math.abs(q[i] - Q.drawn[i]));
        J.by[a.id] = Math.max(J.by[a.id] || 0, mj * 57.2958); if (mj * 57.2958 > J.maxDeg) J.maxDeg = mj * 57.2958;
        Q.drawn = q.slice(); }   // six joints (contract v2.2, cell joints "arm":"baby_x6.25"): our arm, with the new chain's lengths, a wrist roll and the gripper opening
      if (six !== !!a.sixOn) { a.sixOn = six; const sp = a.six; sixCamera(a, six); sixBody(a, six);
        a.yaw.position.z = six ? sp.H0 : ARM.H0; a.sh.position.set(six ? sp.sx : 0, six ? sp.sy : 0, 0);
        a.el.position.x = six ? sp.L1 : ARM.L1; a.wr.position.x = six ? sp.L2 : ARM.L2; a.tip.position.x = six ? sp.Ltool : ARM.L3;
        if (a.upperMesh) a.upperMesh.scale.x = six ? sp.L1 / ARM.L1 : 1; if (a.foreMesh) a.foreMesh.scale.x = six ? sp.L2 / ARM.L2 : 1; }
      if (six) {   // qnx3's convention: yaw in the cell frame; shoulder = lean from vertical toward the target; elbow = fold (0..135 deg);
        // wrist pitch 0 with the forearm horizontal, the 90-degree flange carrying the tool straight down. Here rotation.y < 0 raises a link.
        a.yaw.rotation.z = q[0] + a.six.yaw0; a.sh.rotation.y = -(Math.PI / 2 - q[1]); a.el.rotation.y = q[2]; a.wr.rotation.y = Math.PI / 2 + q[3];   // relative to the forearm: tool straight down at q[3] = 0 with the forearm level
        const fing = (j && j.eff ? j.eff : api.toolOf(a.id)) === "fingers"; a.fingers.visible = fing; for (const c of a.cup) c.visible = !fing;
        a.fingers.rotation.x = q[4]; if (a.cupG) a.cupG.rotation.x = q[4];
        if (a.fingL) { const open = Math.max(0.01, Math.min(0.2, +q[5] || 0.06)); a.fingL.position.y = open / 2; a.fingR.position.y = -open / 2; }
        if (a.spareCup) { a.spareCup.visible = fing; a.spareFing.visible = !fing; }
        { const rk = (api.toolRack ? api.toolRack(a.id) : null) || [0, -0.45, 0.5];   // contract v2.2: between the docks, in front of the arm
          if (a.rackG && (a.rackG.position.x !== rk[0] || a.rackG.position.y !== rk[1])) compactRack(a, rk); }
        if (settled && j && Array.isArray(j.tool)) { root.updateMatrixWorld(true); a.tip.getWorldPosition(tipW); inv.copy(a.g.matrixWorld).invert(); tipW.applyMatrix4(inv); armErr = Math.max(armErr, Math.hypot(tipW.x - j.tool[0], tipW.y - j.tool[1], tipW.z - j.tool[2])); }
        continue; }
      a.yaw.rotation.z = q[0]; a.sh.rotation.y = -q[1]; a.el.rotation.y = -q[2];
      const w = -Math.PI / 2 - q[1] - q[2];                 // contract v1.1: the cup always hangs straight down
      if (q.length > 3 && Math.abs(q[3] - w) > 0.05) wristFixed++;
      a.wr.rotation.y = -w;
      const fing = (j && j.eff ? j.eff : api.toolOf(a.id)) === "fingers"; a.fingers.visible = fing; for (const c of a.cup) c.visible = !fing;   // joints eff: the tool on the wrist this sample
      if (a.spareCup) { a.spareCup.visible = fing; a.spareFing.visible = !fing; }
      { const al = S.armAlert && S.armAlert.get(a.id); const on = !!al && S.rx < al.until; a.alertRing.visible = on; if (on) a.alertRing.material.color.set(al.kind === "rollback" ? 0xffb000 : 0xff2a1a); }
      if (V2) {
        const h = S.held.get(a.id), now = api.vnow();
        if (h && !a.heldSince) a.heldSince = now; if (!h) a.heldSince = 0;
        const t = a.heldSince ? now - a.heldSince : 1e9;
        if (a.cupG) a.cupG.scale.x = t < 350 ? 0.7 + 0.3 * (t / 350) * 0.5 : h ? 0.85 : 1;    // bellows squash when it seals, then ease back
        if (a.fingL) { const open = h ? Math.max(0.02, Math.min(0.12, (h.sy || 0.06))) : 0.12; a.fingL.position.y = open / 2; a.fingR.position.y = -open / 2; }
      }
      if (j && Array.isArray(j.tool)) {                    // MODELS.md check: cup tip lands on the telemetry tool point
        root.updateMatrixWorld(true); a.tip.getWorldPosition(tipW);
        inv.copy(a.g.matrixWorld).invert(); tipW.applyMatrix4(inv);
        armErr = Math.max(armErr, Math.hypot(tipW.x - j.tool[0], tipW.y - j.tool[1], tipW.z - j.tool[2]));
      }
    }
  }

  // ---------------------------------------------------------------- robots, totes, items, person (instanced)
  // v1 film robot scaled to the drawn footprint 0.62 x 0.50 (Fable Dec 13); v2 robot is modelled at that size
  const robotIM = V2 ? instanced(bake(M.robot, 0), MAX_ROBOTS) : instanced(bake(M.robot, 0).map((p) => ({ mat: p.mat, geo: p.geo.scale(0.62 / 0.80, 0.50 / 0.62, 1) })), MAX_ROBOTS);
  const ROBOT_L = 0.62, ROBOT_W = 0.50;
  // v2 totes: stock and order models (origin = inner floor), drawn from toteDraw after the tote pass
  const TV2 = V2 ? { stock: instanced(bake(M.tote_stock, 0), 2000), order: instanced(bake(M.tote_order, 0), 400), farStock: instanced(lowTote(M.tote_stock, [0.60, 0.40, 0.20]), 2000) } : null;
  const ROBOT_TOP = 0.30;                               // tote inner floor 0.32 on the robot (v2.0a); world "zfloor" when it arrives
  const carried = new THREE.InstancedMesh(mergeGeometries(toteParts.map((p) => p.geo)).translate(0, 0, -0.30), toteBlue, MAX_ROBOTS); carried.castShadow = true; carried.count = 0; carried.frustumCulled = false; root.add(carried);
  const beacon = new THREE.InstancedMesh(new THREE.CylinderGeometry(0.07, 0.07, 0.06, 12).rotateX(Math.PI / 2), FILM ? new THREE.MeshBasicMaterial({ color: 0xffffff, toneMapped: false }) : new THREE.MeshStandardMaterial({ color: 0xffffff, emissive: 0x222222 }), MAX_ROBOTS);
  beacon.count = 0; beacon.frustumCulled = false; root.add(beacon);
  // stopped for a person: a red halo on the floor around the robot (reads at any distance) with the beacon above it
  // the robot's lift: plate on a column, drawn only while it is raised above the body (the model has the plate at rest)
  const liftPlate = new THREE.InstancedMesh(new THREE.BoxGeometry(0.46, 0.36, 0.016), new THREE.MeshStandardMaterial({ color: 0x8d969e, roughness: 0.35, metalness: 0.7 }), MAX_ROBOTS);
  const liftCol = new THREE.InstancedMesh(new THREE.CylinderGeometry(0.045, 0.045, 1, 16).rotateX(Math.PI / 2), new THREE.MeshStandardMaterial({ color: 0xc9ced3, roughness: 0.25, metalness: 0.9 }), MAX_ROBOTS * 2);
  for (const im of [liftPlate, liftCol]) { im.count = 0; im.frustumCulled = false; im.castShadow = true; root.add(im); }
  // a contact (stress runs): red flash disc on the floor at the contact point for 3 s, and both robots get the red ring
  const flash = new THREE.InstancedMesh(new THREE.CircleGeometry(0.7, 48), new THREE.MeshBasicMaterial({ color: 0xff1a0a, transparent: true, opacity: 0.55, toneMapped: false, depthWrite: false }), 32);
  flash.count = 0; flash.frustumCulled = false; root.add(flash);
  const halo = new THREE.InstancedMesh(new THREE.RingGeometry(0.42, 0.52, 48), new THREE.MeshBasicMaterial({ color: 0xff2a1a, transparent: true, opacity: 0.85, toneMapped: false, depthWrite: false }), MAX_ROBOTS);
  halo.count = 0; halo.frustumCulled = false; root.add(halo); let nHalo = 0;
  const nose = new THREE.InstancedMesh(new THREE.BoxGeometry(0.07, 0.40, 0.03), new THREE.MeshStandardMaterial({ color: 0x1d2327, roughness: 0.4 }), MAX_ROBOTS);
  nose.count = 0; nose.frustumCulled = false; root.add(nose);
  const floorTotes = new THREE.InstancedMesh(toteGeoFloor, toteBlue, 256); floorTotes.castShadow = true; floorTotes.count = 0; floorTotes.frustumCulled = false; root.add(floorTotes);
  const orderTote = new THREE.MeshStandardMaterial({ color: 0x2fa79c, roughness: 0.6 });
  const floorOrder = new THREE.InstancedMesh(toteGeoFloor, orderTote, 64); floorOrder.castShadow = true; floorOrder.count = 0; floorOrder.frustumCulled = false; root.add(floorOrder);
  const items = new THREE.InstancedMesh(new THREE.BoxGeometry(1, 1, 1), new THREE.MeshStandardMaterial({ roughness: 0.5 }), MAX_ITEMS);
  items.castShadow = true; items.count = 0; items.frustumCulled = false; root.add(items);
  // item solids by product shape (world skus "shape"): ring for coils, cylinder for shafts/cans/bottles, soft lozenge for pouches
  // and bags, box for the rest; each geometry spans exactly 1 x 1 x 1 so the instance scale is the item's real sx, sy, sz
  const SHAPE_MAX = 1500, itemMat = items.material;
  const mkShape = (geo) => { const m = new THREE.InstancedMesh(geo, itemMat, SHAPE_MAX); m.castShadow = true; m.count = 0; m.frustumCulled = false; root.add(m); return m; };
  const itemsRing = mkShape(new THREE.TorusGeometry(0.35, 0.15, 10, 28).scale(1, 1, 1 / 0.3));
  const itemsCyl = mkShape(new THREE.CylinderGeometry(0.5, 0.5, 1, 18).rotateX(Math.PI / 2));
  const itemsPouch = mkShape(new THREE.SphereGeometry(0.5, 18, 10));
  const qAx = new THREE.Quaternion(), qY90 = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0, 1, 0), Math.PI / 2), qXm90 = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(1, 0, 0), -Math.PI / 2);
  let nRing = 0, nCyl = 0, nPouch = 0;
  function putItem(shape, pos, q, sx, sy, sz, color, ni) {     // -> 1 if it used the box mesh slot ni
    if (shape === "ring" && nRing < SHAPE_MAX) { m4.compose(pos, q, s3.set(sx, sy, sz)); itemsRing.setMatrixAt(nRing, m4); itemsRing.setColorAt(nRing++, color); return 0; }
    if (shape === "cyl" && nCyl < SHAPE_MAX) {               // axis along the item's odd dimension: standing (z) or lying along x / y
      const d = Math.max(sx, sy, sz), round = Math.abs(sx - sy) < 0.25 * d;
      if (round) { m4.compose(pos, q, s3.set(sx, sy, sz)); }
      else if (sx >= sy) { qAx.copy(q).multiply(qY90); m4.compose(pos, qAx, s3.set(sz, sy, sx)); }
      else { qAx.copy(q).multiply(qXm90); m4.compose(pos, qAx, s3.set(sx, sz, sy)); }
      itemsCyl.setMatrixAt(nCyl, m4); itemsCyl.setColorAt(nCyl++, color); return 0; }
    if (shape === "pouch" && nPouch < SHAPE_MAX) { m4.compose(pos, q, s3.set(sx, sy, sz)); itemsPouch.setMatrixAt(nPouch, m4); itemsPouch.setColorAt(nPouch++, color); return 0; }
    m4.compose(pos, q, s3.set(sx, sy, sz)); items.setMatrixAt(ni, m4); items.setColorAt(ni, color); return 1;
  }
  const animTotes = new THREE.InstancedMesh(toteGeoFloor, toteBlue, 32); animTotes.castShadow = true; animTotes.count = 0; animTotes.frustumCulled = false; root.add(animTotes);
  const excSlot = new Map(), excZ = new Map(), EXC_LEVELS = 4;
  const toteDraw = new Map(), toteRef = new Map(), carriedNow = new Set(), liftNow = new Map(), liftSlot = new Map();   // where each tote is drawn this frame: [x, y, inner floor z, yaw, content scale, rack]
  const toteMem = new Map(), anims = new Map(), outbound = new Map(), carriedYaw = new Map(), carriedPose = new Map(), dockSeen = new Map(), dockOnRobot = new Map();
  // footprint overlap on the DRAWN boxes (Fable Dec 13): robots 0.62 x 0.50 at their drawn pose, totes at their drawn
  // pose and outer size (interior + 4 cm walls) unless they ride on a robot, arm bases as 0.22 m discs. 2D separating axes;
  // rack totes are skipped (they sit at 0.62 m, above every robot). Any hit -> window.__verraOverlap.
  function obb(x, y, h, L, W) { const c = Math.cos(h), s2 = Math.sin(h); return { x, y, ax: [[c, s2], [-s2, c]], e: [L / 2, W / 2] }; }
  function obbHit(a, b) {
    const d = [b.x - a.x, b.y - a.y];
    for (const ax of [...a.ax, ...b.ax]) {
      const pa = a.e[0] * Math.abs(ax[0] * a.ax[0][0] + ax[1] * a.ax[0][1]) + a.e[1] * Math.abs(ax[0] * a.ax[1][0] + ax[1] * a.ax[1][1]);
      const pb = b.e[0] * Math.abs(ax[0] * b.ax[0][0] + ax[1] * b.ax[0][1]) + b.e[1] * Math.abs(ax[0] * b.ax[1][0] + ax[1] * b.ax[1][1]);
      const dist = Math.abs(d[0] * ax[0] + d[1] * ax[1]); if (dist >= pa + pb - 0.005) return 0;      // 5 mm tolerance
    }
    return 1;
  }
  function overlapCheck(wall) {
    const boxes = [];
    for (const r of S.robots.values()) { if (r.st === 5 || r.nopose) continue; const p = r.dx(wall); boxes.push(["robot " + r.id, obb(p.x, p.y, p.h, ROBOT_L, ROBOT_W), r.tote]); }
    // the same robots at their REPORTED poses (the brain's numbers, no easing): tells a drawing artefact from a planning fact
    { const rb = []; for (const r of S.robots.values()) if (r.st !== 5 && !r.nopose) rb.push([r.id, obb(r.x, r.y, r.h, ROBOT_L, ROBOT_W)]);
      let n = 0; const ex = []; for (let i = 0; i < rb.length; i++) for (let j = i + 1; j < rb.length; j++) if (Math.hypot(rb[i][1].x - rb[j][1].x, rb[i][1].y - rb[j][1].y) < 1 && obbHit(rb[i][1], rb[j][1])) { n++; if (ex.length < 3) ex.push([rb[i][0], rb[j][0], +Math.hypot(rb[i][1].x - rb[j][1].x, rb[i][1].y - rb[j][1].y).toFixed(2)]); }
      if (n) { const L = window.__verraOverlapReported || (window.__verraOverlapReported = []); L.push({ t: Math.round(api.vnow()), n, ex }); if (L.length > 500) L.shift(); } }
    for (const [tid, d] of toteDraw) { if (d[5] || carriedNow.has(tid)) continue; const dm = toteDims(tid); boxes.push(["tote " + tid, obb(d[0], d[1], d[6] || 0, dm[0] + 0.04, dm[1] + 0.04), null, d[2]]); }
    const carriedB = []; for (const tid of carriedNow) { const d = toteDraw.get(tid); if (!d) continue; const dm = toteDims(tid); carriedB.push(["tote " + tid + " (on a robot)", obb(d[0], d[1], d[6] || 0, dm[0] + 0.04, dm[1] + 0.04), tid]); }
    const hits = [];
    for (let i = 0; i < boxes.length; i++) for (let j = i + 1; j < boxes.length; j++) {
      const A = boxes[i], B = boxes[j]; if (Math.hypot(A[1].x - B[1].x, A[1].y - B[1].y) > 1.0) continue;
      if (A[3] != null && B[3] != null && Math.abs(A[3] - B[3]) > 0.25) continue;               // stacked on different shelf levels
      if (A[0].startsWith("robot") && B[0].startsWith("tote") && B[3] > 0.2) continue;         // a dock tote resting on the robot under it
      if (B[0].startsWith("robot") && A[0].startsWith("tote") && A[3] > 0.2) continue;
      if (obbHit(A[1], B[1])) hits.push([A[0], B[0]]); }
    for (let i = 0; i < carriedB.length; i++) for (let j = i + 1; j < carriedB.length; j++) if (Math.hypot(carriedB[i][1].x - carriedB[j][1].x, carriedB[i][1].y - carriedB[j][1].y) < 1.0 && obbHit(carriedB[i][1], carriedB[j][1])) hits.push([carriedB[i][0], carriedB[j][0]]);
    for (const C2 of carriedB) for (const B of boxes) if (B[0].startsWith("robot") && B[2] !== C2[2] && Math.hypot(C2[1].x - B[1].x, C2[1].y - B[1].y) < 1.0 && obbHit(C2[1], B[1])) hits.push([B[0], C2[0]]);
    for (const a of arms) for (const B of boxes.concat(carriedB)) { if (!B[0].startsWith("tote")) continue; const bx = B[1]; const dx = a.base[0] - bx.x, dy = a.base[1] - bx.y;
      const lx = Math.abs(dx * bx.ax[0][0] + dy * bx.ax[0][1]) - bx.e[0], ly = Math.abs(dx * bx.ax[1][0] + dy * bx.ax[1][1]) - bx.e[1];
      if (Math.hypot(Math.max(lx, 0), Math.max(ly, 0)) < 0.22 - 0.005) hits.push(["arm " + a.id + " base", B[0]]); }
    if (rackCells) { let inR = 0; for (const r of S.robots.values()) { if (r.nopose) continue; const p = r.dx(wall); if (rackCells.has(Math.floor(p.x / CMv()) + "," + Math.floor(p.y / CMv()))) inR++; }
      const RC = window.__verraRackCells || (window.__verraRackCells = { frames: 0, framesWithRobotInRack: 0, robotFrames: 0 }); RC.frames++; if (inR) { RC.framesWithRobotInRack++; RC.robotFrames += inR; } }
    { const posts = rackPosts.concat(shelfPosts);
      for (const B of boxes.concat(carriedB)) { if (B[0].startsWith("tote") && !B[0].includes("on a robot") && !(B[3] < 0.55)) continue;
        const bx = B[1];
        for (const [px, py] of posts) { const dx = px - bx.x, dy = py - bx.y; if (dx * dx + dy * dy > 0.7) continue;
          const lx = Math.abs(dx * bx.ax[0][0] + dy * bx.ax[0][1]) - bx.e[0], ly = Math.abs(dx * bx.ax[1][0] + dy * bx.ax[1][1]) - bx.e[1];
          if (lx < 0.0225 - 0.003 && ly < 0.0225 - 0.003) { hits.push([B[0] + " @" + bx.x.toFixed(2) + "," + bx.y.toFixed(2), "rack post at " + px.toFixed(2) + "," + py.toFixed(2)]); break; } } }
      // stored totes and rails start at RACK_H - 0.05: a carried tote's top (inner floor 0.32 + its height) must stay below
      const carriedTop = 0.32 + toteDims(1000)[2]; if (carriedTop > RACK_H - 0.05) hits.push(["carried tote top " + carriedTop.toFixed(2), "rack rail " + (RACK_H - 0.05).toFixed(2)]); }
    if (hits.length) { const L = window.__verraOverlap || (window.__verraOverlap = []); L.push({ t: Math.round(api.vnow()), hits: hits.slice(0, 6) }); if (L.length > 500) L.shift(); }
  }
  function robotUnder(x, y, robotPos) { for (const p of robotPos.values()) if (Math.hypot(p.x - x, p.y - y) < 0.35) return true; return false; }
  let itemsDrawnPrev = new Map(), itemsDrawnNow = new Map(), itemsCulled = new Set();
  let dtFrame = 16, lastFrameT = api.vnow(); let animating = new Set(), heldIds = new Set();
  const OUT_MS = 7000; let outDir = [1, 0];
  function startAnim(id, kind, slot, robot, t) {
    if (!slot || robot == null) return;
    const rp0 = S.robots.get(robot); const under = rp0 && Math.hypot(rp0.x - slot[0], rp0.y - slot[1]) < 0.3;
    anims.set(id, { kind, slot, robot, t0: api.vnow(), dur: under && V2 ? 600 : 1300, under });
    const sk = t && t[4] >= 0 ? api.skuName(t[4]) : "";
    const rp = S.robots.get(robot);
    if (rp) addLabel(rp.x, rp.y, 1.1, (kind === "pick" ? "picking up tote " : "putting away tote ") + id + (sk ? ": " + sk : ""), 2500);
  }
  // brain load {robot, tote, x, y, dir, ms}: the robot stands under the slot; its lift plate takes the tote down (on) or up
  // (off) during the first 0.6 s of the load, at the event itself rather than when the tote's "where" changes ~2 s later
  const loadDone = new Map();
  // the lift (Fable Dec 13): pickup = plate rises to the tote bottom 0.6 s, lifts it 2 cm 0.2 s, the four tabs fold into the rails
  // 0.2 s, plate lowers the tote to travel height 0.8 s (1.8 s, inside the brain's 2.0 s load dwell); put-away is the reverse.
  // -> {plate: plate top z, tote: tote inner floor z, fold: 0 tabs out .. 1 tabs in}
  const LIFT_MS = 1800, PLATE_REST = 0.296;
  function liftSeq(kind, ms) {
    const zr = RACK_H + 0.02, bot = zr - 0.012, ease = (k) => k * k * (3 - 2 * k), cl = (k) => Math.max(0, Math.min(1, k));
    const t = kind === "pick" ? ms : LIFT_MS - ms;           // put-away plays the pickup backwards
    if (t < 600) { const k = ease(cl(t / 600)); return { plate: PLATE_REST + (bot - PLATE_REST) * k, tote: zr, fold: 0 }; }
    if (t < 800) { const k = ease(cl((t - 600) / 200)); return { plate: bot + 0.02 * k, tote: zr + 0.02 * k, fold: 0 }; }
    if (t < 1000) { const k = ease(cl((t - 800) / 200)); return { plate: bot + 0.02, tote: zr + 0.02, fold: k }; }
    const k = ease(cl((t - 1000) / 800)); const top = bot + 0.02, travelPlate = 0.32 - 0.012;
    return { plate: top + (travelPlate - top) * k, tote: zr + 0.02 + (0.32 - zr - 0.02) * k, fold: t >= LIFT_MS ? 0 : 1 };
  }
  function onLoad(e) {
    if (!V2 || e.robot == null || e.tote == null || e.x == null) return;
    const r = S.robots.get(e.robot); if (!r || Math.hypot(r.x - e.x, r.y - e.y) > 0.3) return;      // only a pickup from under the slot
    if (!rackIndex.has(Math.floor(e.x / CMv()) + "," + Math.floor(e.y / CMv()))) return;             // a rack slot, not a dock or the belt
    const kind = e.dir === "on" ? "pick" : "put";
    anims.set(e.tote, { kind, slot: [e.x, e.y], robot: e.robot, t0: api.vnow(), dur: LIFT_MS + 6000, under: true, lift: true, wait: true }); loadDone.set(e.tote, { kind, t0: api.vnow(), robot: e.robot, slot: [e.x, e.y] });
    if (kind === "pick") { const tm = toteMem.get(e.tote); if (tm) tm.slot = [e.x, e.y]; }
  }
  function outboundArrive(id, t) {
    const m = S.map, docks = m ? docksOf(m) : []; let o = docks[0] || null, bd = 1e9;
    if (t) for (const d of docks) { const dd = Math.hypot(d[0] - t[1], d[1] - t[2]); if (dd < bd) { bd = dd; o = d; } }
    outbound.set(id, { t0: api.vnow(), o, dir: o ? outGeom(m, o).dir : outDir });
  }
  // labels: a few DOM tags projected over the scene
  const labelBox = document.createElement("div"); labelBox.className = "gl-labels"; wrap.append(labelBox);
  const labels = [];
  function addLabel(x, y, z, text, ms, cls) {
    const el = document.createElement("div"); el.className = "gl-label " + (cls || ""); el.textContent = text; labelBox.append(el);
    const L = { x, y, z, el, until: ms ? api.vnow() + ms : Infinity }; labels.push(L); if (labels.length > 24) { const o = labels.shift(); o.el.remove(); } return L;
  }
  const qtag = document.createElement("div"); qtag.className = "gl-label qtag"; qtag.style.display = "none"; labelBox.append(qtag);
  let hoverId = null, hoverT = 0;
  canvas.addEventListener("pointermove", (e) => {
    const now = api.vnow(); if (now - hoverT < 80) return; hoverT = now;
    const rc = canvas.getBoundingClientRect(); ndc.set(((e.clientX - rc.left) / rc.width) * 2 - 1, -((e.clientY - rc.top) / rc.height) * 2 + 1);
    ray.setFromCamera(ndc, camera); const hits = ray.intersectObjects(robotIM, false);
    hoverId = hits.length && hits[0].instanceId != null ? robotOrder[hits[0].instanceId] : null;
    canvas.style.cursor = hoverId != null || armUnder(e) != null ? "pointer" : "";
  });
  canvas.addEventListener("pointerleave", () => { hoverId = null; });
  function placeQtag(wall) {
    const id = hoverId != null ? hoverId : S.sel; const r = id != null ? S.robots.get(id) : null;
    const txt = r ? api.procTag(id) : "";
    if (!r || !txt) { qtag.style.display = "none"; return; }
    const p = r.dx(wall); pv.set(p.x, 0.75, -p.y).project(camera);
    if (pv.z >= 1) { qtag.style.display = "none"; return; }
    qtag.textContent = txt; qtag.style.display = "";
    qtag.style.transform = "translate(" + ((pv.x + 1) / 2 * canvas.clientWidth).toFixed(0) + "px," + ((1 - pv.y) / 2 * canvas.clientHeight).toFixed(0) + "px) translate(-50%,-100%)";
  }
  const pv = new THREE.Vector3();
  function placeLabels() {
    const now = api.vnow(), w = canvas.clientWidth, h = canvas.clientHeight;
    for (let i = labels.length - 1; i >= 0; i--) {
      const L = labels[i];
      if (now > L.until) { L.el.remove(); labels.splice(i, 1); continue; }
      pv.set(L.x, L.z, -L.y).project(camera);          // Z-up world -> three's Y-up scene
      const vis = pv.z < 1 && Math.abs(pv.x) < 1.1 && Math.abs(pv.y) < 1.1;
      L.el.style.display = vis ? "" : "none";
      if (vis) L.el.style.transform = "translate(" + ((pv.x + 1) / 2 * w).toFixed(0) + "px," + ((1 - pv.y) / 2 * h).toFixed(0) + "px) translate(-50%,-100%)";
    }
    for (const T of tags.values()) {                    // tags that ride with a unit (shelved tote, arm badge)
      const at = cinWhere(T.track, now); if (!at) { T.el.style.display = "none"; continue; }
      pv.set(at.x, (at.z || 0) + T.dz, -at.y).project(camera);
      const vis = pv.z < 1 && Math.abs(pv.x) < 1.1 && Math.abs(pv.y) < 1.1;
      T.el.style.display = vis ? "" : "none";
      if (vis) T.el.style.transform = "translate(" + ((pv.x + 1) / 2 * w).toFixed(0) + "px," + ((1 - pv.y) / 2 * h).toFixed(0) + "px) translate(-50%,-100%)";
    }
  }
  const tags = new Map();
  function setTag(key, track, text, cls, dz) {
    let T = tags.get(key);
    if (!text) { if (T) { T.el.remove(); tags.delete(key); } return; }
    if (!T) { const el = document.createElement("div"); labelBox.append(el); T = { el }; tags.set(key, T); }
    T.track = track; T.dz = dz != null ? dz : 0.45; T.el.className = "gl-label cin tag " + (cls || ""); if (T.el.textContent !== text) T.el.textContent = text;
  }
  let emptiesG = null, outLabel = null, excLabel = null, conveyor = null, shelf = null; const zoneMeshes = [], zoneLabels = []; let followId = null, hiId = null;
  function docksOf(m) {             // shipping docks: brain map "outbounds" (up to 4, v2.1) or the single "outbound"
    const l = Array.isArray(m.outbounds) && m.outbounds.length ? m.outbounds : m.outbound ? [m.outbound] : [];
    return l.filter((o) => Array.isArray(o) && o.length >= 2).slice(0, 4);
  }
  function outGeom(m, oo) {
    const o = oo || docksOf(m)[0]; if (!o) return null; const W = m.w * CMv(), H = m.h * CMv();
    const e = [[W - o[0], [1, 0]], [o[0], [-1, 0]], [H - o[1], [0, 1]], [o[1], [0, -1]]].sort((a, b) => a[0] - b[0])[0];
    return { o, dir: e[1], wall: e[0] };            // wall: distance from the dock to the outer wall along the belt
  }
  function buildStations(m) {
    for (const o of [conveyor, shelf]) if (o) root.remove(o);
    if (outLabel) { outLabel.until = 0; } if (excLabel) { excLabel.until = 0; }
    const W = m.w * CMv(), H = m.h * CMv();
    conveyor = new THREE.Group(); root.add(conveyor);
    const docks = docksOf(m);
    docks.forEach((o, di) => {
      outDir = outGeom(m, o).dir;
      const len = 3.4;
      const belt = new THREE.Mesh(new THREE.BoxGeometry(len, 0.55, 0.36), new THREE.MeshStandardMaterial({ color: 0x3a4250, roughness: 0.7 }));
      belt.position.set(o[0] + outDir[0] * (len / 2 + 0.1), o[1] + outDir[1] * (len / 2 + 0.1), 0.18); if (outDir[1] !== 0) belt.rotation.z = Math.PI / 2;
      belt.castShadow = belt.receiveShadow = true; conveyor.add(belt);
      for (let i = 0; i < 8; i++) { const roller = new THREE.Mesh(new THREE.CylinderGeometry(0.03, 0.03, 0.56, 8), new THREE.MeshStandardMaterial({ color: 0x9aa4b2, metalness: 0.6 }));
        roller.position.set(belt.position.x + outDir[0] * (i - 3.5) * 0.42, belt.position.y + outDir[1] * (i - 3.5) * 0.42, 0.37); if (outDir[0] !== 0) roller.rotation.z = 0; else roller.rotation.z = Math.PI / 2; conveyor.add(roller); }
      const L = addLabel(o[0] + outDir[0] * 1.8, o[1] + outDir[1] * 1.8, 2.6, "SHIPPING" + (docks.length > 1 ? " " + (di + 1) : ""), 0, "station big");
      if (di === 0) outLabel = L;
      // the truck at the dock door: where shipped orders leave the building
      const tk = new THREE.Group(); const along = 3.4 + 1.9;
      const trailer = new THREE.Mesh(new THREE.BoxGeometry(3.2, 1.3, 1.5), new THREE.MeshStandardMaterial({ color: 0xe9edf2, roughness: 0.6 }));
      trailer.position.set(0, 0, 1.05); tk.add(trailer);
      const stripe = new THREE.Mesh(new THREE.BoxGeometry(3.22, 1.32, 0.18), new THREE.MeshStandardMaterial({ color: 0x2fa79c }));
      stripe.position.set(0, 0, 0.75); tk.add(stripe);
      const cab = new THREE.Mesh(new THREE.BoxGeometry(1.0, 1.3, 1.2), new THREE.MeshStandardMaterial({ color: 0x2fa79c, roughness: 0.5 }));
      cab.position.set(2.15, 0, 0.9); tk.add(cab);
      for (const [wx, wy] of [[-1.1, 0.62], [-1.1, -0.62], [0.4, 0.62], [0.4, -0.62], [2.2, 0.62], [2.2, -0.62]]) {
        const wh = new THREE.Mesh(new THREE.CylinderGeometry(0.28, 0.28, 0.2, 16), new THREE.MeshStandardMaterial({ color: 0x1b1f26 })); wh.position.set(wx, wy, 0.28); tk.add(wh); }
      tk.position.set(o[0] + outDir[0] * along, o[1] + outDir[1] * along, 0); tk.rotation.z = Math.atan2(outDir[1], outDir[0]) - Math.PI / 2 + Math.PI / 2;
      if (V2) {                                    // models_v2: dock door in the wall (opening toward the floor), box truck backed up to it
        const rz = Math.atan2(outDir[1], outDir[0]) - Math.PI / 2;
        // docks closer than a door's width (2.25 m on this floor): doors and trucks narrowed to the spacing so neighbours never touch
        const gap = Math.min(9, ...docks.filter((q) => q !== o).map((q) => Math.hypot(q[0] - o[0], q[1] - o[1])));
        const sx = Math.min(1, (gap - 0.2) / 2.6);
        const wd = Math.max(0.5, outGeom(m, o).wall);            // the door frame sits in the outer wall, the truck backed up outside it
        const dd = M.dock_door.clone(); dd.position.set(o[0] + outDir[0] * wd, o[1] + outDir[1] * wd, 0); dd.rotation.z = rz; dd.scale.x = sx; shadowAll(dd); conveyor.add(dd);
        const tr = M.truck.clone(); tr.position.set(o[0] + outDir[0] * (wd + 4.4), o[1] + outDir[1] * (wd + 4.4), 0); tr.rotation.z = rz; tr.scale.x = sx; shadowAll(tr); conveyor.add(tr);
      } else {
      shadowAll(tk); conveyor.add(tk);
      const door = new THREE.Mesh(new THREE.BoxGeometry(0.15, 1.6, 2.0), new THREE.MeshStandardMaterial({ color: 0xf2c230, roughness: 0.5 }));
      door.position.set(o[0] + outDir[0] * 3.3, o[1] + outDir[1] * 3.3, 1.0); door.rotation.z = Math.atan2(outDir[1], outDir[0]); conveyor.add(door); }
    });
    if (m.manual) {
      const o = m.manual; shelf = new THREE.Group();
      const sm = new THREE.MeshStandardMaterial({ color: 0xc98bd8, roughness: 0.6 });
      // problem shelf: 8 slots on side rails at rack height, posts only at slot corners; robots drive under it to set totes down
      shelfPosts = []; const hc2 = CMv() / 2, LV = EXC_LEVELS;
      for (const sx of [-1, 1]) for (const sy of [-1, 1]) { const u = new THREE.Mesh(new THREE.BoxGeometry(0.045, 0.045, RACK_H + LV * 0.5), sm); u.position.set(o[0] + sx * hc2, o[1] + sy * hc2, (RACK_H + LV * 0.5) / 2); shelf.add(u); shelfPosts.push([o[0] + sx * hc2, o[1] + sy * hc2]); }
      for (let lv = 0; lv < LV; lv++) for (const sy of [-1, 1]) { const r = new THREE.Mesh(new THREE.BoxGeometry(CMv() - 0.045, 0.035, 0.03), sm); r.position.set(o[0], o[1] + sy * hc2, RACK_H - 0.019 + lv * 0.5); shelf.add(r); }
      shadowAll(shelf); root.add(shelf);
      excLabel = addLabel(o[0], o[1], 1.35, "PROBLEM SHELF", 0, "station exc");
    }
    // v2.1 empties: one stack of empty order totes beside each outbound dock (map part 0 "empties" [[x,y],...]); a robot drives
    // under the stand and takes the bottom one (brain load with "stack":true). Drawn as a stand with nested empty totes on it.
    if (emptiesG) { root.remove(emptiesG); emptiesG = null; }
    if (Array.isArray(m.empties) && m.empties.length && Array.isArray(m.empties[0])) {
      emptiesG = new THREE.Group(); const em = new THREE.MeshStandardMaterial({ color: 0x8a96a0, roughness: 0.5, metalness: 0.4 }), hc = CMv() / 2 - 0.03;
      for (const e of m.empties) { if (!Array.isArray(e) || e.length < 2) continue;
        for (const sx of [-1, 1]) for (const sy of [-1, 1]) { const p2 = new THREE.Mesh(new THREE.BoxGeometry(0.04, 0.04, RACK_H), em); p2.position.set(e[0] + sx * hc, e[1] + sy * hc, RACK_H / 2); emptiesG.add(p2); }
        for (const sy of [-1, 1]) { const r2 = new THREE.Mesh(new THREE.BoxGeometry(2 * hc, 0.035, 0.03), em); r2.position.set(e[0], e[1] + sy * hc, RACK_H - 0.015); emptiesG.add(r2); }
        for (let k = 0; k < 4; k++) { const t2 = V2 ? M.tote_order.clone() : new THREE.Mesh(new THREE.BoxGeometry(0.6, 0.4, 0.2), new THREE.MeshStandardMaterial({ color: 0x45c4b0 }));
          t2.position.set(e[0], e[1], RACK_H + 0.01 + k * 0.05); if (!V2) t2.position.z += 0.1; emptiesG.add(t2); } }
      shadowAll(emptiesG); root.add(emptiesG);
    }
    // zones painted on the floor (simple view): STORAGE / PICKING / SHIPPING
    for (const zm of zoneMeshes) root.remove(zm); zoneMeshes.length = 0;
    for (const zl of zoneLabels) zl.until = 0; zoneLabels.length = 0;
    /* zone names are painted flat on the floor (DESIGN.md), see the decals below */
    if (api.simple()) for (const z of api.zonesOf(m)) {
      const w = z.r[2] - z.r[0], h = z.r[3] - z.r[1]; if (w <= 0 || h <= 0) continue;
      const cv = document.createElement("canvas"); const px = 64; cv.width = Math.min(2048, Math.round(w * px)); cv.height = Math.min(2048, Math.round(h * px));
      const g = cv.getContext("2d"); const col = { STORAGE: "196,150,90", PICKING: "47,167,156", SHIPPING: "61,180,120" }[z.name] || "150,150,150";
      g.fillStyle = "rgba(" + col + ",0.08)"; g.fillRect(0, 0, cv.width, cv.height); g.strokeStyle = "rgba(83,98,95,0.35)"; g.lineWidth = 6; g.strokeRect(3, 3, cv.width - 6, cv.height - 6);
      /* the name is painted on a strip of floor just in front of the zone (inside it would sit under the shelves) */
      const tex = new THREE.CanvasTexture(cv); tex.colorSpace = THREE.SRGBColorSpace; tex.anisotropy = 4;
      const mesh = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({ map: tex, transparent: true, depthWrite: false }));
      mesh.position.set((z.r[0] + z.r[2]) / 2, (z.r[1] + z.r[3]) / 2, 0.006); mesh.renderOrder = 1; root.add(mesh); zoneMeshes.push(mesh);
      const sh = 1.1, cv2 = document.createElement("canvas"); cv2.width = Math.min(2048, Math.round(w * 64)); cv2.height = Math.round(sh * 64);
      const g2 = cv2.getContext("2d"); const fs = Math.min(cv2.height * 0.8, cv2.width / (z.name.length * 0.72));
      g2.font = "600 " + fs + "px 'IBM Plex Sans', system-ui, sans-serif"; g2.textAlign = "center"; g2.textBaseline = "middle"; g2.fillStyle = "rgba(83,98,95,0.6)"; g2.fillText(z.name, cv2.width / 2, cv2.height / 2);   // --ink-2 at 60%
      const t2 = new THREE.CanvasTexture(cv2); t2.colorSpace = THREE.SRGBColorSpace; t2.anisotropy = 4;
      const strip = new THREE.Mesh(new THREE.PlaneGeometry(w, sh), new THREE.MeshBasicMaterial({ map: t2, transparent: true, depthWrite: false }));
      strip.position.set((z.r[0] + z.r[2]) / 2, Math.max(0.6, z.r[1] - sh / 2 - 0.1), 0.008); strip.renderOrder = 2; root.add(strip); zoneMeshes.push(strip);
    }
  }
  // camera flights (presets)
  let flight = null;
  function flyTo(x, y, dist, instant, d) {
    const tgt = new THREE.Vector3(x, 0.4, -y);
    const dir = d ? new THREE.Vector3(d[0], d[2], -d[1]).normalize() : camera.position.clone().sub(controls.target).normalize();   // d: Z-up floor direction
    if (dir.y < 0.35) { dir.y = 0.6; dir.normalize(); }
    flight = { t0: api.vnow(), dur: instant ? 1 : 1100, fromP: camera.position.clone(), fromT: controls.target.clone(), toT: tgt, toP: tgt.clone().add(dir.multiplyScalar(dist)) };
    follow = false; controls.autoRotate = false; lastInput = api.vnow();
  }
  function stepFlight() {
    if (!flight) return;
    const k = Math.min(1, (api.vnow() - flight.t0) / flight.dur), e = k * k * (3 - 2 * k);
    camera.position.lerpVectors(flight.fromP, flight.toP, e); controls.target.lerpVectors(flight.fromT, flight.toT, e);
    if (k >= 1) flight = null;
  }
  // the focused robot's planned path (brain route), a teal line on the floor
  const routeGeo = new THREE.BufferGeometry(); routeGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(3 * 400), 3)); routeGeo.setDrawRange(0, 0);
  const routeLine = new THREE.Line(routeGeo, new THREE.LineBasicMaterial({ color: 0x0e9f93 })); routeLine.frustumCulled = false; root.add(routeLine);
  let routeSig = null;
  function updateRoute() {
    const r = api.route(); const sig = r ? r.rx : null; if (sig === routeSig) return; routeSig = sig;
    const pts = r && r.path ? r.path.slice(0, 400) : []; const a = routeGeo.attributes.position.array;
    pts.forEach((p, i) => { a[3 * i] = p[0]; a[3 * i + 1] = p[1]; a[3 * i + 2] = 0.03; });
    routeGeo.attributes.position.needsUpdate = true; routeGeo.setDrawRange(0, pts.length);
  }
  // killShot: the routes other robots re-planned around a robot that went down, as orange ribbons on the floor (with an arrow
  // head at the goal); a growing set while they re-plan. Paths from brain route events, nothing invented.
  const kGeo = new THREE.BufferGeometry(); const KMAX = 6 * 3000; kGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(3 * KMAX), 3)); kGeo.setDrawRange(0, 0);
  { const nrm = new Float32Array(3 * KMAX); for (let i = 0; i < KMAX; i++) nrm[3 * i + 2] = 1; kGeo.setAttribute("normal", new THREE.BufferAttribute(nrm, 3)); }   // up: the AO pass reads normals
  const kMesh = new THREE.Mesh(kGeo, new THREE.MeshBasicMaterial({ color: 0xff8a1f, side: THREE.DoubleSide, toneMapped: false, fog: false, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2 })); kMesh.frustumCulled = false; kMesh.renderOrder = 3; root.add(kMesh);
  const kGeo2 = new THREE.BufferGeometry(); kGeo2.setAttribute("position", new THREE.BufferAttribute(new Float32Array(3 * KMAX), 3)); kGeo2.setDrawRange(0, 0);
  { const nrm = new Float32Array(3 * KMAX); for (let i = 0; i < KMAX; i++) nrm[3 * i + 2] = 1; kGeo2.setAttribute("normal", new THREE.BufferAttribute(nrm, 3)); }
  const kMesh2 = new THREE.Mesh(kGeo2, new THREE.MeshBasicMaterial({ color: 0x2f8bff, side: THREE.DoubleSide, toneMapped: false, fog: false, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2 })); kMesh2.frustumCulled = false; root.add(kMesh2);   // detours around a held robot: blue
  let kSig = null;
  function updateKillRoutes() {
    const L = api.killRoutes ? api.killRoutes() : null; const sig = L ? L.map((r) => r.robot + ":" + r.rx).join(",") : ""; if (sig === kSig) return; kSig = sig;
    let a = kGeo.attributes.position.array; let n = 0; const W = 0.07, Z = 0.035; const fin = [];
    for (const pass of [false, true]) { a = pass ? kGeo2.attributes.position.array : kGeo.attributes.position.array; n = 0;
    const quad = (x0, y0, x1, y1, w0, w1) => { if (n + 6 > KMAX) return; const dx = x1 - x0, dy = y1 - y0, l = Math.hypot(dx, dy) || 1, nx = -dy / l, ny = dx / l;
      const P = [[x0 + nx * w0, y0 + ny * w0], [x0 - nx * w0, y0 - ny * w0], [x1 + nx * w1, y1 + ny * w1], [x1 - nx * w1, y1 - ny * w1]];
      for (const k of [0, 1, 2, 2, 1, 3]) { a[3 * n] = P[k][0]; a[3 * n + 1] = P[k][1]; a[3 * n + 2] = Z; n++; } };
    for (const r of L || []) { const p = r.path; if (!p || p.length < 2 || !!r.detour !== pass) continue;
      for (let i = 0; i + 1 < p.length; i++) quad(p[i][0], p[i][1], p[i + 1][0], p[i + 1][1], W, W);
      const e = p[p.length - 1], f = p[p.length - 2], dx = e[0] - f[0], dy = e[1] - f[1], l = Math.hypot(dx, dy) || 1;     // arrow head
      quad(e[0] - dx / l * 0.45, e[1] - dy / l * 0.45, e[0], e[1], 0.28, 0.001); }
    fin.push(n); }
    kGeo.attributes.position.needsUpdate = true; kGeo.setDrawRange(0, fin[0]); kGeo2.attributes.position.needsUpdate = true; kGeo2.setDrawRange(0, fin[1]);
  }
  const geomPrev = new Map(); const geomLog = [];
  const geomBox = document.createElement("div"); geomBox.className = "gl-geom"; geomBox.hidden = !api.debugGeom; wrap.append(geomBox);
  function drawnToteNear(pt) {        // centre of the tote the page draws nearest to a dock point (carried totes use their robot pose)
    let best = null, bd = 1e9;
    for (const t of S.totes.values()) {
      if (t[3] === 0) continue;
      const cp = carriedPose.get(t[0]); const x = cp ? cp[0] : t[1], y = cp ? cp[1] : t[2];
      if (t[3] === 1 && !cp) continue;
      const d = Math.hypot(x - pt[0], y - pt[1]); if (d < bd) { bd = d; best = [t[0], x, y]; }
    }
    return best;
  }
  function geomCheck(wall) {
    for (const a of arms) {
      const h = S.held.get(a.id) || null, was = geomPrev.get(a.id) || null;
      const ev = h && !was ? "attach" : !h && was ? "release" : null; geomPrev.set(a.id, h);
      if (!ev) continue;
      a.tip.getWorldPosition(tipW); root.worldToLocal(tipW);
      const cl = (S.map.cells || []).find((c) => c.id === a.id); if (!cl) continue;
      const dock = ev === "attach" ? cl.bin : cl.order; const tt = drawnToteNear(dock);
      const dist = tt ? Math.hypot(tipW.x - tt[1], tipW.y - tt[2]) : null;
      const rec = { cell: a.id, ev, tip: [+tipW.x.toFixed(2), +tipW.y.toFixed(2), +tipW.z.toFixed(2)], tote: tt ? tt[0] : null,
        tote_xy: tt ? [+tt[1].toFixed(2), +tt[2].toFixed(2)] : null, dock, dist: dist != null ? +dist.toFixed(2) : null, view: "3d" };
      geomLog.push(rec); if (geomLog.length > 12) geomLog.shift();
      if (dist == null || dist > 0.3) api.geomBad(rec);
      if (api.debugGeom) geomBox.textContent = geomLog.slice(-6).map((r) => "cell " + r.cell + " " + r.ev + ": tip (" + r.tip.join(", ") + ") tote " + r.tote + " at (" + (r.tote_xy || []).join(", ") + ") dock (" + r.dock.join(", ") + ") -> " + r.dist + " m" + (r.dist > 0.3 ? "  <-- OFF" : "")).join("\n");
    }
  }
  const person = new THREE.Group();
  const pm = new THREE.MeshStandardMaterial({ color: 0xffc928, roughness: 0.5 });
  const body = new THREE.Mesh(new THREE.CapsuleGeometry(0.2, 1.1, 4, 12).rotateX(Math.PI / 2), pm); body.position.z = 0.8; person.add(body);
  const head = new THREE.Mesh(new THREE.SphereGeometry(0.15, 16, 12), pm); head.position.z = 1.62; person.add(head);
  const ring = new THREE.Mesh(new THREE.RingGeometry(0.965, 1.035, 96), new THREE.MeshBasicMaterial({ color: 0xffb000, transparent: true, opacity: 0.85 }));
  ring.position.z = 0.01; person.add(ring);
  const disc = new THREE.Mesh(new THREE.CircleGeometry(1, 64), new THREE.MeshBasicMaterial({ color: 0xffd84d, transparent: true, opacity: 0.12 }));
  disc.position.z = 0.008; person.add(disc);
  let personFig = null;
  let walkRig = null, walkDist = 0;
  if (V2) { body.visible = head.visible = false; personFig = M.person.clone(); person.add(personFig);    // models_v2: hi-vis vest, helmet
    // a walk cycle from the model's separate parts: each leg with its foot swings about the hip, each arm with its hand about
    // the shoulder, opposite phase; driven by the distance the person actually moved (no motion, no swing)
    const by = (n) => personFig.getObjectByName(n);
    const pivot = (z, y, parts) => { const g = new THREE.Group(); g.position.set(0, y, z); personFig.add(g); for (const p2 of parts) if (p2) { p2.position.z -= z; p2.position.y -= y; g.add(p2); } return g; };
    try { walkRig = { lL: pivot(0.88, -0.09, [by("Cylinder"), by("Cube")]), lR: pivot(0.88, 0.09, [by("Cylinder.001"), by("Cube.001")]),
                      aL: pivot(1.42, -0.235, [by("Cylinder.002"), by("Sphere")]), aR: pivot(1.42, 0.235, [by("Cylinder.003"), by("Sphere.001")]) }; } catch (e) { walkRig = null; }
  }
  ring.material.color.set(0xff5a1f); ring.material.opacity = 0.95;
  shadowAll(person); ring.castShadow = disc.castShadow = false; person.visible = false; root.add(person);
  let personPrev = null, personSpeed = 0;
  // the ring shows the distance the brain really uses (Fable's ruling): brain "stop_at_m" (person message or map specs) when
  // sent, else the largest distance in its stop traces ("a person is D m away"), else specs.stop_radius
  function personRing(m) { return (S.personStopAt > 0 && S.personStopAt) || (m.specs && m.specs.stop_at_m) || S.personStopM || (m.specs && m.specs.stop_radius) || 1.5; }
  const selRing = new THREE.Mesh(new THREE.RingGeometry(0.55, 0.62, 48), new THREE.MeshBasicMaterial({ color: 0x111111 }));
  selRing.position.z = 0.012; selRing.visible = false; root.add(selRing);

  const qTote = new THREE.Quaternion(), vOff = new THREE.Vector3(), qTmp = new THREE.Quaternion();
  const itemPose = new Map();                       // item id -> {x,y,z,q, fx,fy,fz,fq, t0, key}: drawn pose in the tote frame, eased
  // the world does not simulate an item's pose inside an order tote (CONTRACT: slots on a 0.12 m grid, larger items overlap): for the
  // drawing, pack them row by row across the tote floor (0.58 x 0.38 m inside), a new layer on top when the floor is full
  const PACK = new Map();
  function packOrder(tid, list) {
    const sig = list.map((it) => it[0]).join(","); const c = PACK.get(tid); if (c && c.sig === sig) return c.out;
    const IX = V2 ? 0.40 : 0.58, IY = V2 ? 0.30 : 0.38, out = []; let x = -IX / 2, y = -IY / 2, rowH = 0, z = 0, layerH = 0;   // inside the drawn order tote (v2 model: 0.44 x 0.34 outer)
    for (const it of list) { let sx = it[6] || 0.08, sy = it[7] || 0.08; const sz = it[8] || 0.05; let rz = 0;
      if (sx < sy) { const t = sx; sx = sy; sy = t; rz = Math.PI / 2; }             // long side along the tote
      sx = Math.min(sx, IX); sy = Math.min(sy, IY);
      if (x + sx > IX / 2 + 1e-6) { x = -IX / 2; y += rowH + 0.005; rowH = 0; }
      if (y + sy > IY / 2 + 1e-6) { x = -IX / 2; y = -IY / 2; rowH = 0; z += layerH; layerH = 0; }
      const w = rz ? [it[7] || 0.08, it[6] || 0.08] : [sx, sy];
      out.push([it[0], it[1], x + sx / 2, y + sy / 2, z, rz, w[0], w[1], sz]);
      x += sx + 0.005; rowH = Math.max(rowH, sy); layerH = Math.max(layerH, sz); }
    PACK.set(tid, { sig, out }); if (PACK.size > 400) PACK.delete(PACK.keys().next().value); return out;
  }
  const ITEM_EASE_MS = 450; let itemAnimOK = api.vnow() + 3000;   // items that appear later (a restock refills the totes) settle in instead of popping
  function itemLocal(it, now, canGrow) {
    const [iid, , ix, iy, iz, rz] = it; const hasQ = it.length >= 14 && it[10] != null;
    const key = hasQ ? ix + "," + iy + "," + iz + "," + it[10] + "," + it[11] + "," + it[12] + "," + it[13] : ix + "," + iy + "," + iz + "," + rz;
    let P = itemPose.get(iid);
    if (P && P.key === key && P.done) return P;            // at rest: nothing to compute
    const tq = P && P.key === key ? P.tq : hasQ ? new THREE.Quaternion(it[11], it[12], it[13], it[10]).normalize() : new THREE.Quaternion().setFromAxisAngle(zAxis, rz || 0);
    if (!P) { P = { born: canGrow && now > itemAnimOK ? now : 0, x: ix, y: iy, z: iz || 0, q: tq.clone(), key, t0: -1e9, fx: ix, fy: iy, fz: iz || 0, fq: tq.clone(), tx: ix, ty: iy, tz: iz || 0, tq }; itemPose.set(iid, P); if (itemPose.size > 6000) itemPose.delete(itemPose.keys().next().value); return P; }
    if (P.key !== key) {                            // new pose from the world: ease from where it is drawn now (only when close: a pick is not a slide)
      const near = Math.hypot(P.x - ix, P.y - iy) < 0.25;
      P.fx = P.x; P.fy = P.y; P.fz = P.z; P.fq = P.q.clone(); P.tx = ix; P.ty = iy; P.tz = iz || 0; P.tq = tq; P.key = key; P.t0 = near ? now : -1e9; P.done = false; }
    const u = Math.min(1, Math.max(0, (now - P.t0) / ITEM_EASE_MS)), e = u < 1 ? u * u * (3 - 2 * u) : 1;
    P.x = P.fx + (P.tx - P.fx) * e; P.y = P.fy + (P.ty - P.fy) * e; P.z = P.fz + (P.tz - P.fz) * e; P.q.copy(P.fq).slerp(P.tq, e); if (e === 1) P.done = true;
    return P;
  }
  const m4 = new THREE.Matrix4(), q4 = new THREE.Quaternion(), v3 = new THREE.Vector3(), s3 = new THREE.Vector3(1, 1, 1), col = new THREE.Color(), zAxis = new THREE.Vector3(0, 0, 1);
  const robotOrder = [];
  function update(wall) {
    const m = S.map; if (!m) return;
    const key = S.mapKey; if (key !== mapKey) { mapKey = key; buildFloor(m); }
    // robots
    let n = 0, nc = 0; robotOrder.length = 0; toteDraw.clear(); carriedNow.clear(); nHalo = 0; liftNow.clear(); liftSlot.clear();
    const touched = new Set(); { let nf = 0; for (const c of S.contacts || []) { const age = (S.rx - c.rx) / 1e9; if (age < 0 || age > 3) continue; for (const id of c.ids) touched.add(id);
        if (c.x != null && nf < 32) { const k = 1 - age / 3; v3.set(c.x, c.y, 0.009); m4.compose(v3, q4.identity(), s3.set(0.5 + 0.7 * (1 - k), 0.5 + 0.7 * (1 - k), 1)); flash.setMatrixAt(nf++, m4); } }
      s3.set(1, 1, 1); flash.count = nf; flash.instanceMatrix.needsUpdate = true; }
    animating = new Set([...anims.keys()].filter((id) => wall - anims.get(id).t0 < anims.get(id).dur));   // this frame's, so a tote is never skipped by both loops
    // the eased drawing must never make two robots touch where the brain's poses do not (reports never overlap: measured on
    // 075855-int1, 0 of 200 frames): any drawn pair that overlaps is put back on its reported poses this frame
    if (!(api.noGuard && api.noGuard())) { const list = [];
      for (const r of S.robots.values()) { if (r.nopose || !r.d) continue; const p = r.dx(wall); const L = r.tote ? 0.66 : ROBOT_L; list.push([r, obb(p.x, p.y, p.h, L, ROBOT_W)]); }
      for (let i = 0; i < list.length; i++) for (let j = i + 1; j < list.length; j++) { const A = list[i], B = list[j];
        if (Math.hypot(A[1].x - B[1].x, A[1].y - B[1].y) > 1.0 || !obbHit(A[1], B[1])) continue;
        // no jumps: whichever robot moved INTO the other this frame goes back to where it was drawn last frame (it waits);
        // only two robots already overlapping and both standing still fall back to the reported poses (reports never overlap)
        const sep = (P, Q) => Math.hypot(P.x - Q.x, P.y - Q.y);
        let fixed = false;
        for (const [M, O] of [[A, B], [B, A]]) { const lp = M[0].lastDraw; if (!lp) continue; const before = sep(lp, O[0].lastDraw || O[1]), now2 = sep(M[1], O[1]);
          if (now2 < before - 1e-4) { M[0].d.x = lp.x; M[0].d.y = lp.y; M[0].d.h = lp.h; M[0].d.v = 0; M[1] = obb(lp.x, lp.y, lp.h, M[0].tote ? 0.66 : ROBOT_L, ROBOT_W); fixed = true;
            const SH = window.__verraHolds || (window.__verraHolds = { n: 0 }); SH.n++; } }
        if (fixed && !obbHit(A[1], B[1])) continue;
        if (fixed) continue;                                   // held, still overlapping from before: no jump, the check reports it
        for (const r of [A[0], B[0]]) { const d = r.d; const jump = Math.hypot(d.x - r.x, d.y - r.y); const SN = window.__verraSnaps || (window.__verraSnaps = { n: 0, max: 0, sum: 0 }); SN.n++; SN.sum += jump; SN.max = Math.max(SN.max, jump); d.x = r.x; d.y = r.y; d.h = r.h; d.v = 0; if (r.q) r.q.length = 0; } }
      for (const [r] of list) r.lastDraw = { x: r.d.x, y: r.d.y, h: r.d.h }; }
    for (const r of S.robots.values()) {
      if (n >= MAX_ROBOTS) break;
      if (r.nopose) continue;
      const p = r.dx(wall); q4.setFromAxisAngle(zAxis, p.h); v3.set(p.x, p.y, 0);
      m4.compose(v3, q4, s3);
      for (const im of robotIM) { im.setMatrixAt(n, m4); im.setColorAt(n, col.set(r.st === 5 ? 0x3a3f45 : (CINEMA && CIN.dim) ? (CIN.dim.has(r.id) ? 0xffffff : 0x8a9096) : hiId == null || r.id === hiId ? 0xffffff : 0x59616c)); }   // down: its process is dead, the body goes dark
      const stopL = r.st === 6 || (r.pstopUntil && S.rx < r.pstopUntil);     // stopped for a person (state 6 or its trace): a large red stop light
      v3.set(p.x - 0.18 * Math.cos(p.h), p.y - 0.18 * Math.sin(p.h), stopL ? 0.62 : 0.33);
      m4.compose(v3, q4, stopL ? s3.set(0.8, 0.8, 1.4) : V2 ? s3.set(0, 0, 0) : s3.set(1, 1, 1)); beacon.setMatrixAt(n, m4); s3.set(1, 1, 1);
      if ((stopL || r.st === 5 || touched.has(r.id)) && nHalo < MAX_ROBOTS) { v3.set(p.x, p.y, 0.006); m4.compose(v3, q4.identity(), s3); halo.setMatrixAt(nHalo++, m4); q4.setFromAxisAngle(zAxis, p.h); }   // v2 robots carry their own lamps
      beacon.setColorAt(n, col.set((r.pstopUntil && S.rx < r.pstopUntil) ? "#ff2a1a" : STATE_COL[r.st] || "#888888"));
      v3.set(p.x + 0.31 * Math.cos(p.h), p.y + 0.31 * Math.sin(p.h), 0.30); m4.compose(v3, q4, V2 ? s3.set(0, 0, 0) : s3); nose.setMatrixAt(n, m4); s3.set(1, 1, 1);   // v2: the model's own front light bar shows the heading
      const ldp = r.tote ? loadDone.get(r.tote) : null;
      if (r.tote && !animating.has(r.tote) && !(ldp && ldp.kind === "put" && wall - ldp.t0 < 4000)) {
        const tt = S.totes.get(r.tote); const atDock = tt && (tt[3] === 2 || tt[3] === 3);
        let cy = carriedYaw.get(r.id); if (cy == null) cy = p.h;
        let tgt = atDock ? Math.round(cy / (Math.PI / 2)) * (Math.PI / 2) : p.h;    // square to the floor (nearest quarter turn) at a dock
        if (atDock) tgt = Math.round(tgt / Math.PI) * Math.PI;                       // long side along x, like the cell frame
        let d = tgt - cy; while (d > Math.PI) d -= 2 * Math.PI; while (d < -Math.PI) d += 2 * Math.PI;
        const step = atDock ? (Math.PI / 2) * Math.min(1, dtFrame / 300) : 10; cy += Math.abs(d) <= step ? d : Math.sign(d) * step;   // driving: the tote turns with the robot (a lagging tote swept into rack posts)
        carriedYaw.set(r.id, cy); carriedPose.set(r.tote, [p.x, p.y, cy]); carriedNow.add(r.tote);
        // contents ride with the tote: rotate them with the tote, relative to how it sat at the dock (no flip at 90 degrees)
        if (atDock || !toteRef.has(r.tote)) toteRef.set(r.tote, atDock ? tgt : Math.round(cy / Math.PI) * Math.PI);
        toteDraw.set(r.tote, [p.x, p.y, ROBOT_TOP + 0.02, cy - toteRef.get(r.tote), 1, false, cy]);
        q4.setFromAxisAngle(zAxis, cy); v3.set(p.x, p.y, ROBOT_TOP); m4.compose(v3, q4, toteScale(r.tote)); carried.setMatrixAt(nc, m4); carried.setColorAt(nc, col.set(r.tote >= 5000 ? 0x2fa79c : 0x0d2e73)); nc++; }
      robotOrder.push(r.id); n++;
    }
    for (const im of robotIM) { im.count = n; im.instanceMatrix.needsUpdate = true; if (im.instanceColor) im.instanceColor.needsUpdate = true; }
    nose.count = n; nose.instanceMatrix.needsUpdate = true; halo.count = nHalo; halo.instanceMatrix.needsUpdate = true;
    beacon.count = n; beacon.instanceMatrix.needsUpdate = true; if (beacon.instanceColor) beacon.instanceColor.needsUpdate = true;
    carried.count = nc; carried.instanceMatrix.needsUpdate = true; if (carried.instanceColor) carried.instanceColor.needsUpdate = true;
    // totes. Racks: instanced on the slots (a slot is empty while its tote is away). Moves between a rack slot and a
    // robot are animated (lift/slide over ~0.9 s), so a viewer sees the pickup and the put-away. Outbound: totes ride a
    // conveyor and leave. Exceptions: totes park on the exception shelf. Two totes never drawn in one place.
    const now = wall;
    if (rackTotes) {
      const filled = new Set();
      let nf = 0, no = 0, na = 0, nx = 0;
      const seenSpot = new Set();
      const robotPos = new Map(); for (const r of S.robots.values()) robotPos.set(r.id, r.dx(wall));
      for (const t of S.totes.values()) {
        const id = t[0], where = t[3];
        if (where !== 4 && excSlot.has(id)) { excSlot.delete(id); excZ.delete(id); }
        const prev = toteMem.get(id);
        if (where === 0) toteMem.set(id, { where, slot: [t[1], t[2]] });
        else if (prev && prev.where !== where) {
          // the lift already ran at the brain's load event (onLoad): the later "where" change must not start it again
          const recent = (k) => { const a0 = anims.get(id) || loadDone.get(id); return a0 && a0.kind === k && api.vnow() - a0.t0 < 4000; };
          if (prev.where === 0 && where === 1 && !recent("pick")) startAnim(id, "pick", prev.slot, t[1], t);
          if (prev.where === 1 && where === 0 && !recent("put")) startAnim(id, "put", [t[1], t[2]], prev.robot, t);
          if (where === 5) outboundArrive(id, t);
          if (prev.where === 1 && where === 4 && m.manual) { excSlot.set(id, now); startAnim(id, "put", [m.manual[0], m.manual[1]], prev.robot, t); }   // set down from the robot at level 0
          toteMem.set(id, { where, slot: prev.slot, robot: where === 1 ? t[1] : prev.robot });
        } else if (!prev) toteMem.set(id, { where, slot: null, robot: where === 1 ? t[1] : null });
        const an = anims.get(id);
        if (an && now - an.t0 < an.dur) {                  // mid-animation: draw it on its slide path, slot stays empty
          const rp = robotPos.get(an.robot); if (!rp) { anims.delete(id); continue; }
          if (an.lift && an.wait) {                       // the lift starts only once the DRAWN robot stands under the slot (no plate rising beside it)
            const rp3 = robotPos.get(an.robot); if (rp3 && Math.hypot(rp3.x - an.slot[0], rp3.y - an.slot[1]) < 0.05) { an.wait = false; an.t0 = now; an.dur = LIFT_MS; const ldx = loadDone.get(id); if (ldx) ldx.t0 = now; }
            else if (now - an.t0 > 6000) { anims.delete(id); }
            else { if (an.kind === "pick") { toteDraw.set(id, [an.slot[0], an.slot[1], RACK_H + 0.02, 0, 1, true, 0]); continue; }
                   if (rp3) { toteDraw.set(id, [rp3.x, rp3.y, ROBOT_TOP + 0.02, 0, 1, false, rp3.h]); carriedNow.add(id); continue; } } }
          if (an.lift && !an.wait) { const L = liftSeq(an.kind, now - an.t0); v3.set(an.slot[0], an.slot[1], L.tote - 0.02); m4.compose(v3, q4.identity(), toteScale(id));
            if (na < 32) animTotes.setMatrixAt(na++, m4); toteDraw.set(id, [an.slot[0], an.slot[1], L.tote, 0, 1, L.tote > 0.5, 0]); liftNow.set(an.robot, L); liftSlot.set(Math.floor(an.slot[0] / CMv()) + "," + Math.floor(an.slot[1] / CMv()), L.fold); continue; }
          const k = (now - an.t0) / an.dur, e = k * k * (3 - 2 * k);
          const A = an.kind === "pick" ? [an.slot[0], an.slot[1], RACK_H] : [rp.x, rp.y, 0.30];
          const B = an.kind === "pick" ? [rp.x, rp.y, 0.30] : [an.slot[0], an.slot[1], RACK_H];
          const lift = an.under && V2 ? 0 : Math.sin(Math.PI * e) * 0.18;     // under the slot: the lift plate moves it straight up or down
          v3.set(A[0] + (B[0] - A[0]) * e, A[1] + (B[1] - A[1]) * e, A[2] + (B[2] - A[2]) * e + lift); m4.compose(v3, q4.identity(), toteScale(id));
          if (na < 32) animTotes.setMatrixAt(na++, m4);
          toteDraw.set(id, [v3.x, v3.y, v3.z + 0.02, 0, 1, false]);
          continue;
        } else if (an) anims.delete(id);
        const ld = loadDone.get(id), ldOn = ld && now - ld.t0 < 4000;
        if (where === 0 && ldOn && ld.kind === "pick") { const r = S.robots.get(anims.get(id) ? anims.get(id).robot : ld.robot); const rp2 = r ? robotPos.get(r.id) : null;
          if (rp2) { toteDraw.set(id, [rp2.x, rp2.y, ROBOT_TOP + 0.02, 0, 1, false, rp2.h]); carriedNow.add(id); continue; } }
        if (where === 1 && ldOn && ld.kind === "put" && ld.slot) { toteDraw.set(id, [ld.slot[0], ld.slot[1], RACK_H + 0.02, 0, 1, true, 0]); continue; }
        if (where === 0) { const k = rackIndex.get(Math.floor(t[1] / CMv()) + "," + Math.floor(t[2] / CMv())); if (k != null) { filled.add(k);
            const ps = rackTotes.userData.pos[k], ks = CMv() < 0.7 ? Math.min(0.40 / toteDims(id)[0], 0.30 / toteDims(id)[1]) : 1;
            toteDraw.set(id, [ps[0], ps[1], RACK_H + 0.02, 0, ks, true]); } continue; }
        if (where === 1) continue;                          // on a robot: drawn with the robot
        if (where === 2 && [...S.robots.values()].some((r) => r.tote === id)) continue;   // at the bin dock on the robot that names it
        if (where === 5) { const ob = outbound.get(id); const o = ob && ob.o || [t[1], t[2]], od = ob && ob.dir || outDir;
          // the belt carries it through the door into the truck (v2: ends inside the truck body, so it never vanishes in view)
          const len = V2 && ob && ob.o ? Math.max(0.3, outGeom(m, ob.o).wall - 0.45) : 3.0, dur = OUT_MS * Math.max(1, len) / 3.0;   // owner Dec 14: the belt ends at the inside of the wall (no tote through the wall)
          if (!ob || now - ob.t0 > dur) continue;
          const k = (now - ob.t0) / dur;
          v3.set(o[0] + od[0] * (0.2 + k * len), o[1] + od[1] * (0.2 + k * len), 0.42); m4.compose(v3, q4.identity(), toteScale(id)); toteDraw.set(id, [v3.x, v3.y, 0.44, 0, 1, false]);
          if (no < 64) floorOrder.setMatrixAt(no++, m4); continue; }
        if (where === 4) { const o = m.manual || [t[1], t[2]];
          // each tote keeps the shelf slot it was given on arrival (no neighbour shuffles along when one leaves)
          // newest at level 0 (where the robot set it down); earlier ones move up one level, smoothly, never jumping
          if (!excSlot.has(id)) excSlot.set(id, now); const order = [...excSlot.entries()].sort((a, b) => b[1] - a[1]).map((e) => e[0]); const slotN = order.indexOf(id); nx++;
          const zT = RACK_H + slotN * 0.5; let zD = excZ.get(id); zD = zD == null ? zT : zD + (zT - zD) * Math.min(1, dtFrame / 400); excZ.set(id, zD);
          v3.set(o[0], o[1], zD); m4.compose(v3, q4.identity(), toteScale(id)); if (slotN < EXC_LEVELS) toteDraw.set(id, [v3.x, v3.y, v3.z + 0.02, 0, 1, slotN > 0]);
          if (slotN < EXC_LEVELS) (id >= 5000 ? floorOrder.setMatrixAt(no++, m4) : floorTotes.setMatrixAt(nf++, m4)); continue; }
        const spot = Math.round(t[1] * 10) + "," + Math.round(t[2] * 10);
        if (seenSpot.has(spot)) { api.overlap("tote " + id + " drawn at the same place as another tote", t); continue; }
        seenSpot.add(spot);
        // a robot parked under this dock position carries it: draw it on the robot's top, not inside the robot body
        const under = robotUnder(t[1], t[2], robotPos);
        if (id >= 5000 && !under && V2) { seenSpot.delete(spot); continue; }   // v2.2 order totes always ride a robot at the dock: one lying on the floor is a leftover from an earlier brain epoch (ids restart after a restock)
        v3.set(t[1], t[2], under ? ROBOT_TOP : 0); m4.compose(v3, q4.identity(), toteScale(id));
        if (!toteDraw.has(id)) toteDraw.set(id, [t[1], t[2], (under ? ROBOT_TOP : 0) + 0.02, 0, 1, false]);
        if (under) dockOnRobot.set(id, true); else dockOnRobot.delete(id);
        if (id >= 5000 && no < 64) floorOrder.setMatrixAt(no++, m4); else if (nf < 256) floorTotes.setMatrixAt(nf++, m4);
      }
      const pos = rackTotes.userData.pos;
      for (let k = 0; k < pos.length; k++) { if (filled.has(k)) { v3.set(pos[k][0], pos[k][1], 0); m4.compose(v3, q4.identity(), toteScale(1000, true)); } else m4.makeScale(0, 0, 0); rackTotes.setMatrixAt(k, m4); }
      rackTotes.instanceMatrix.needsUpdate = true;
      floorTotes.count = nf; floorTotes.instanceMatrix.needsUpdate = true; floorOrder.count = no; floorOrder.instanceMatrix.needsUpdate = true;
      animTotes.count = na; animTotes.instanceMatrix.needsUpdate = true;
      if (V2) {                                          // v2: every tote from where it is drawn (inner floor, absolute yaw); v1 meshes off
        for (const im of [carried, floorTotes, floorOrder, animTotes, rackTotes]) if (im) im.visible = false;
        const n2 = { stock: 0, order: 0, farStock: 0 }; const R = LOD_M(), cx = camera.position.x, cy = -camera.position.z, cz = camera.position.y;
        for (const [tid, d] of toteDraw) { let set = tid >= 5000 ? "order" : "stock"; if (set === "stock" && d[5] && Math.hypot(d[0] - cx, d[1] - cy, d[2] - cz) > R) set = "farStock";
          if (n2[set] >= (set === "order" ? 400 : 2000)) continue;
          q4.setFromAxisAngle(zAxis, d[6] || 0); v3.set(d[0], d[1], d[2]); m4.compose(v3, q4, s3.set(1, 1, 1)); for (const im of TV2[set]) im.setMatrixAt(n2[set], m4); n2[set]++; }
        for (const set of ["stock", "order", "farStock"]) for (const im of TV2[set]) { im.count = n2[set]; im.instanceMatrix.needsUpdate = true; }
        rackLodTick();
        // lift plates and columns of the robots that are lifting right now
        let np = 0, ncol = 0;
        for (const [rid, L] of liftNow) { const r = S.robots.get(rid); if (!r || L.plate < 0.305) continue; const p = r.dx(wall);
          q4.setFromAxisAngle(zAxis, p.h); v3.set(p.x, p.y, L.plate - 0.008); m4.compose(v3, q4, s3.set(1, 1, 1)); liftPlate.setMatrixAt(np++, m4);
          const hcol = L.plate - 0.27; for (const dx of [-0.12, 0.12]) { v3.set(p.x + Math.cos(p.h) * dx, p.y + Math.sin(p.h) * dx, 0.27 + hcol / 2); m4.compose(v3, q4, s3.set(1, 1, hcol)); liftCol.setMatrixAt(ncol++, m4); } }
        s3.set(1, 1, 1); liftPlate.count = np; liftCol.count = ncol; liftPlate.instanceMatrix.needsUpdate = true; liftCol.instanceMatrix.needsUpdate = true;
        // latch tabs: four per slot under the stored tote's rim, reaching in from the rails; folded up against the rails during a transfer
        if (tabs && rackLOD === null) { let nt = 0; const R = LOD_M() * 1.2, cxm = camera.position.x, cym = -camera.position.z, hc = rackHc;
          for (const [x, y, i, j] of rackIndexList) { if (Math.hypot(x - cxm, y - cym) > R) continue; const fold = liftSlot.get(i + "," + j) || 0;
            for (const sx of [-1, 1]) for (const sy of [-1, 1]) {
              const yOut = y + sy * (hc - 0.02), reach = 0.375 - 0.2 + 0.03;          // from the rail in to 2 cm under the tote rim (rim at 0.228)
              const yIn = y + sy * (hc - reach / 2 - 0.02);
              const cy2 = yIn + (yOut - yIn) * fold, sy2 = reach * (1 - fold) + 0.012 * fold, sz2 = 0.012 * (1 - fold) + 0.12 * fold, cz2 = (rackRailZ + 0.021) + 0.06 * fold;
              v3.set(x + sx * 0.2, cy2, cz2); m4.compose(v3, q4.identity(), s3.set(0.05, sy2, sz2)); tabs.setMatrixAt(nt++, m4); } }
          s3.set(1, 1, 1); tabs.count = nt; tabs.instanceMatrix.needsUpdate = true; }
      }
      animating = new Set([...anims.keys()].filter((id) => now - anims.get(id).t0 < anims.get(id).dur));
    }
    // items: every tote's contents are its last world bin, drawn wherever the tote is drawn (on a robot, in a rack slot,
    // sliding, at a dock, on the belt, on the exception shelf). Items move only by a pick (world attach -> release).
    // At a dock the poses are the world's, unrotated (the arm picks there); elsewhere they turn with the tote.
    let ni = 0; const drawnNow = new Map(), culled = new Set(); const prevTotes = new Set(itemsDrawnPrev.values());
    heldIds = new Set(); for (const h of S.held.values()) heldIds.add(h.item);    // this frame's grips (a released item is drawn in its tote this very frame)
    const camX = camera.position.x, camY = -camera.position.z, camZ = camera.position.y;
    // contents: the world's bin when known; otherwise the brain's item count (brain totes 6th element, v2.1) drawn as that
    // many items of the tote's product, so a tote never looks empty or full against what was picked
    const lists = new Map(S.bins);
    for (const [tid, l] of lists) if (tid >= 5000 && l && l.length > 1) lists.set(tid, packOrder(tid, l));   // order totes: items placed side by side, never inside one another
    for (const [tid] of toteDraw) { if (lists.has(tid)) continue; const tt = S.totes.get(tid); const n = tt && tt.length > 5 ? tt[5] : 0; if (n > 0) lists.set(tid, stockItems(tid, n, tt[4])); }
    for (const [tid, list] of lists) {
      const d = toteDraw.get(tid); if (!d || !list || !list.length) continue;
      if (d[5] && Math.hypot(d[0] - camX, d[1] - camY, d[2] - camZ) > RACK_ITEMS_M) { for (const it of list) culled.add(it[0]); continue; }      // rack slots: only near the camera
      let zf = d[2]; if (!d[5] && Math.abs(d[2] - (ROBOT_TOP + 0.02)) < 0.005 && S.zfloor != null) zf = S.zfloor;
      const packed = tid >= 5000 && list.length > 1, rot = packed && V2 ? (d[6] || 0) : d[3], c = Math.cos(rot), sn = Math.sin(rot), k = d[4];   // packed order items: in the drawn tote's own axes
      for (const it of list) {
        if (ni >= MAX_ITEMS) break;
        const [iid, kind, ix, iy, iz, rz, sx, sy, sz] = it;
        if (heldIds.has(iid)) continue;                   // in the gripper right now: drawn there instead
        // the item's pose in the tote frame: full orientation when the world sends it (qw..qz: a leaning panel leans, a
        // spanner points its real way), else upright turned by rz. A pose change (a prod, a neighbour taken) eases over 0.45 s.
        const P = itemLocal(it, now, prevTotes.has(tid)); const gr = P.born ? Math.min(1, (now - P.born) / 600) : 1, ge = gr * gr * (3 - 2 * gr), gk = 0.35 + 0.65 * ge;   // a new item in a tote already on screen (restock, placement) settles in
        const ox = (P.x * c - P.y * sn) * k, oy = (P.x * sn + P.y * c) * k;
        qTote.setFromAxisAngle(zAxis, rot); q4.copy(qTote).multiply(P.q);
        vOff.set(0, 0, (sz || 0.05) / 2).applyQuaternion(P.q).applyQuaternion(qTote);   // box centre above its bottom-centre origin
        v3.set(d[0] + ox + vOff.x * k, d[1] + oy + vOff.y * k, zf + P.z * k + vOff.z * k + (1 - ge) * 0.12);
        ni += putItem(api.shapeOf ? api.shapeOf(kind) : "box", v3, q4, (sx || 0.08) * k * gk, (sy || 0.08) * k * gk, (sz || 0.05) * k * gk, col.set(api.itemColor(kind)), ni); drawnNow.set(iid, tid);
      }
      s3.set(1, 1, 1);
    }
    itemsDrawnNow = drawnNow; itemsCulled = culled; window.__verraToteDraw = toteDraw;
    // ?debug=geom: at every attach/release, the DRAWN cup tip vs the DRAWN totes at that cell (floor metres)
    geomCheck(wall);
    // the item in each arm's cup or fingers (world attach -> release)
    heldIds = new Set();
    for (const a of arms) {
      const h = S.held.get(a.id); if (!h || ni >= MAX_ITEMS) continue;
      heldIds.add(h.item);
      a.tip.getWorldPosition(tipW); root.worldToLocal(tipW);
      // the item hangs a moment behind the cup when the arm moves fast (V2 film look), and sits on it at rest
      const want = [tipW.x, tipW.y, tipW.z - (h.sz || 0.05) / 2 - 0.005];
      if (!V2 || !a.itemAt || a.itemFor !== h.item) { a.itemAt = want.slice(); a.itemFor = h.item; }
      else { const k = Math.min(1, dtFrame / 45); for (let q = 0; q < 3; q++) a.itemAt[q] += (want[q] - a.itemAt[q]) * k;
        const off = Math.hypot(want[0] - a.itemAt[0], want[1] - a.itemAt[1]); if (off > 0.03) { const f = 0.03 / off; a.itemAt[0] = want[0] + (a.itemAt[0] - want[0]) * f; a.itemAt[1] = want[1] + (a.itemAt[1] - want[1]) * f; } a.itemAt[2] = want[2]; }
      if (a.fingers && a.fingers.visible) {
        // fingers pinch from the sides (owner Dec 13: "not like grabbing a flat surface"): the item's side nearest the finger opening
        // lies across the jaws, its longest side along the other jaw axis, the rest hangs below; the fingertips sit 3 cm down its sides
        const dims = [h.sx || 0.08, h.sy || 0.08, h.sz || 0.05]; const j6 = S.joints.get(a.id), open = j6 && Array.isArray(j6.q) && j6.q.length >= 6 ? +j6.q[5] : null;
        // qnx3's rule (Dec 14): fingers pinch from the sides only on steep faces (an item standing or leaning >= 30 deg); a flat-lying
        // item is gripped across its width and stays level, its height hanging below the fingertips
        const steep = (h.tilt || 0) >= 30, order = steep ? [0, 1, 2] : [0, 1];
        const cI = open != null ? order.reduce((m, i) => Math.abs(dims[i] - open) < Math.abs(dims[m] - open) ? i : m, order[0]) : order.reduce((m, i) => dims[i] < dims[m] ? i : m, order[0]);
        const rest = [0, 1, 2].filter((i) => i !== cI).sort((x, y) => dims[y] - dims[x]); const lI = steep ? rest[0] : (cI === 0 ? 1 : 0), dI = steep ? rest[1] : 2;
        a.fingers.getWorldQuaternion(qTmp); root.getWorldQuaternion(qTote); qTote.invert().multiply(qTmp);     // jaw frame in floor coordinates: x = along the tool (down), y = closing
        // item frame axes (its sx, sy, sz) -> jaw axes: closing dim -> y, longest -> z, the other -> x (hanging)
        const M3 = new THREE.Matrix4(), ax = [new THREE.Vector3(), new THREE.Vector3(), new THREE.Vector3()];
        ax[cI].set(0, 1, 0); ax[lI].set(0, 0, 1); ax[dI].set(1, 0, 0); if (new THREE.Vector3().crossVectors(ax[0], ax[1]).dot(ax[2]) < 0) ax[lI].negate();
        M3.makeBasis(ax[0], ax[1], ax[2]); const qItem = new THREE.Quaternion().setFromRotationMatrix(M3); q4.copy(qTote).multiply(qItem);
        const down = new THREE.Vector3(1, 0, 0).applyQuaternion(qTote); const hx = dims[dI] / 2, grip = h.grip != null ? Math.max(0.004, Math.min(dims[dI] * 0.95, h.grip)) : Math.min(0.03, dims[dI] * 0.6);   // fingertips at the cell's vision z when known
        // the fingertips reach `grip` below the item's top, on its sides (qnx3: pads press horizontally on steep faces); box centred on v3
        v3.set(tipW.x + down.x * (hx - grip), tipW.y + down.y * (hx - grip), tipW.z + down.z * (hx - grip));
        ni += putItem("box" === (api.shapeOf ? api.shapeOf(h.kind) : "box") ? "box" : api.shapeOf(h.kind), v3, q4, dims[0], dims[1], dims[2], col.set(api.itemColor(h.kind)), ni);
      } else {
      q4.identity(); v3.set(a.itemAt[0], a.itemAt[1], a.itemAt[2]);     // the held item keeps its product's shape (ring, cylinder, pouch...)
      ni += putItem(api.shapeOf ? api.shapeOf(h.kind) : "box", v3, q4, h.sx || 0.08, h.sy || 0.08, h.sz || 0.05, col.set(api.itemColor(h.kind)), ni); }
      s3.set(1, 1, 1);
    }
    for (const id of heldIds) itemsDrawnNow.set(id, "held");
    { const gone = [];
      for (const [iid, where] of itemsDrawnPrev) if (!itemsDrawnNow.has(iid) && !itemsCulled.has(iid)) {
        const tt = where !== "held" ? S.totes.get(where) : null;
        const shipped = tt && tt[3] === 5;                               // rode the belt into the truck: leaves on purpose
        if (!shipped) gone.push([iid, where, tt ? tt[3] : null]);
      }
      if (gone.length) { const L = window.__verraVanish || (window.__verraVanish = []); L.push({ t: api.vnow(), gone: gone.slice(0, 8) }); if (L.length > 300) L.shift(); }
      itemsDrawnPrev = itemsDrawnNow;
      window.__verraItems = { drawn: itemsDrawnNow.size, totes: toteDraw.size, culled: itemsCulled.size }; }
    if (api.capture) overlapCheck(wall);
    items.count = ni; items.instanceMatrix.needsUpdate = true; if (items.instanceColor) items.instanceColor.needsUpdate = true;
    for (const [m, n] of [[itemsRing, nRing], [itemsCyl, nCyl], [itemsPouch, nPouch]]) { m.count = n; m.instanceMatrix.needsUpdate = true; if (m.instanceColor) m.instanceColor.needsUpdate = true; }
    nRing = nCyl = nPouch = 0;
    if (outLabel) { const n = S.metric ? (S.metric.orders_shipped != null ? S.metric.orders_shipped : S.metric.orders_done) : null;
      outLabel.el.textContent = document.body.classList.contains("lay2") ? "SHIPPING" : (api.simple() ? "SHIPPING · " : "OUTBOUND · ") + (n != null ? n : "-") + " orders shipped"; }   // layout 2: the count is in the strip
    if (excLabel) { const n = S.metric ? (S.metric.exceptions != null ? S.metric.exceptions : S.metric.lines_manual) : null;
      excLabel.el.textContent = document.body.classList.contains("lay2") ? "PROBLEM SHELF" : api.simple() ? "PROBLEM SHELF · " + (n != null ? n : "-") + " items no robot could pick" : "EXCEPTIONS · " + (n != null ? n : "-"); }
    // person
    person.visible = !!S.person;
    if (S.person) {
      // the drawn person eases toward the reported position (reports ~5 a second), so the walk is continuous
      if (!personPrev || Math.hypot(S.person[0] - personPrev[0], S.person[1] - personPrev[1]) > 3) personPrev = [S.person[0], S.person[1]];
      const nx = personPrev[0] + (S.person[0] - personPrev[0]) * Math.min(1, dtFrame / 220), ny = personPrev[1] + (S.person[1] - personPrev[1]) * Math.min(1, dtFrame / 220);
      const dx = nx - personPrev[0], dy = ny - personPrev[1], dd = Math.hypot(dx, dy);
      if (personFig && dd > 0.002) personFig.rotation.z = Math.atan2(dy, dx);
      if (walkRig) { walkDist += dd; const sp = dd / Math.max(1, dtFrame) * 1000; personSpeed += (sp - personSpeed) * 0.15; const k = Math.min(1, personSpeed / 0.8), ph = walkDist / 1.4 * 2 * Math.PI;
        walkRig.lL.rotation.y = 0.45 * k * Math.sin(ph); walkRig.lR.rotation.y = -0.45 * k * Math.sin(ph); walkRig.aL.rotation.y = -0.35 * k * Math.sin(ph); walkRig.aR.rotation.y = 0.35 * k * Math.sin(ph); }
      personPrev = [nx, ny]; person.position.set(nx, ny, 0); const R = personRing(m); ring.scale.set(R, R, 1); disc.scale.set(R, R, 1); }
    poseArms(); updateRoute(); updateKillRoutes();
    // a clicked tote: the camera glides to it and keeps it in view while it moves (until the card is closed or the user drags)
    { const tf = api.toteFocus ? api.toteFocus() : null, d = tf != null ? toteDraw.get(tf) : null;
      if (d && !CINEMA) { if (tfLast !== tf) { tfLast = tf; flyTo(d[0], d[1], 4.5, false, null); tfFrom = api.vnow(); }
        else if (!flight && api.vnow() - lastInput > 1500) { const tgt = new THREE.Vector3(d[0], 0.3, -d[1]); const dd = tgt.clone().sub(controls.target); controls.target.add(dd.multiplyScalar(0.12)); camera.position.add(dd); } }
      else if (tf == null) tfLast = null; }
    // follow the selected robot
    const fid = S.sel != null ? S.sel : hiId;
    const sel = fid != null ? S.robots.get(fid) : null;
    selRing.visible = !!sel;
    if (sel) {
      const p = sel.dx(wall); selRing.position.set(p.x, p.y, 0.012);
      if (follow || (followId != null && followId === fid && !flight)) { const tgt = new THREE.Vector3(p.x, 0, -p.y); const d = tgt.clone().sub(controls.target); controls.target.add(d.multiplyScalar(0.12)); camera.position.add(d); }
    }
  }

  // ---------------------------------------------------------------- camera, controls, picking
  const controls = new OrbitControls(camera, canvas);
  controls.enableDamping = true; controls.dampingFactor = 0.08; controls.maxPolarAngle = Math.PI * 0.47; controls.minDistance = 3; controls.maxDistance = 70;
  controls.autoRotateSpeed = 0.35;
  let follow = false, lastInput = api.vnow(), tfLast = null, tfFrom = 0;
  function home(W, H) {
    W = W || (S.map ? S.map.w * CMv() : 32); H = H || (S.map ? S.map.h * CMv() : 20);
    // frame the floor AND the shipping truck outside the wall, so shipping is always in the default shot
    let x0 = 0, y0 = 0, x1 = W, y1 = H;
    for (const o of S.map ? docksOf(S.map) : []) { const og = outGeom(S.map, o); const tx = og.o[0] + og.dir[0] * 7, ty = og.o[1] + og.dir[1] * 7; x0 = Math.min(x0, tx); x1 = Math.max(x1, tx); y0 = Math.min(y0, ty); y1 = Math.max(y1, ty); }
    const cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    // fit the whole floor (and the truck) to the view: distance from the camera's field of view and the panel's aspect
    const vf = camera.fov * Math.PI / 180, hf = 2 * Math.atan(Math.tan(vf / 2) * (camera.aspect || 1.6));
    const dir = new THREE.Vector3(0.05, 0.75, 0.66).normalize();        // looking down at ~49 degrees from the front
    const dW = ((x1 - x0) / 2) / Math.tan(hf / 2), dD = ((y1 - y0) * 0.5) / Math.tan(vf / 2);
    const dist = Math.max(dW, dD) * 1.04;
    controls.target.set(cx, 0, -cy);
    camera.position.set(cx + dir.x * dist, dir.y * dist, -cy + dir.z * dist);
    follow = false; controls.update();
  }
  controls.addEventListener("start", () => { lastInput = api.vnow(); controls.autoRotate = false; });
  const ray = new THREE.Raycaster(), ndc = new THREE.Vector2();
  let downAt = null;
  function armUnder(e) {             // the arm (cell) under the pointer, if any: its own meshes, not the gantry
    if (!arms.length) return null;
    const rc = canvas.getBoundingClientRect(); ndc.set(((e.clientX - rc.left) / rc.width) * 2 - 1, -((e.clientY - rc.top) / rc.height) * 2 + 1);
    ray.setFromCamera(ndc, camera); ray.layers.set(0);
    const hits = ray.intersectObjects(arms.map((a) => a.g), true); ray.layers.enableAll();
    if (!hits.length) return null;
    for (let o = hits[0].object; o; o = o.parent) { const a = arms.find((x) => x.g === o); if (a) return a.id; }
    return null;
  }
  canvas.addEventListener("pointerdown", (e) => { downAt = [e.clientX, e.clientY]; });
  canvas.addEventListener("pointerup", (e) => {
    if (!downAt || Math.hypot(e.clientX - downAt[0], e.clientY - downAt[1]) > 6) return;
    const rc = canvas.getBoundingClientRect(); ndc.set(((e.clientX - rc.left) / rc.width) * 2 - 1, -((e.clientY - rc.top) / rc.height) * 2 + 1);
    ray.setFromCamera(ndc, camera);
    { const shown = (o) => { for (; o; o = o.parent) if (!o.visible) return false; return true; };   // three also hits hidden meshes (the culled roof/walls)
      const all = ray.intersectObject(root, true).filter((h) => shown(h.object) && !(h.object.isInstancedMesh && h.object.count === 0)); const hp = all.length ? all[0].point : null;     // a tote clicked: show what is inside it
      // instanced totes move every frame but three's ray test uses their first bounding sphere: test the ray against where each tote
      // is drawn instead - a box around its drawn centre (0.6 x 0.4 x 0.25 m), nearest along the ray, in front of the first solid hit
      const rHit = ray.intersectObjects(robotIM, false); const robotFirst = rHit.length && (!all.length || rHit[0].distance <= all[0].distance + 0.05);
      if (api.focusTote && !robotFirst && !e.altKey) { let best = null, bt = all.length ? all[0].distance + 0.05 : 1e9; const bb = new THREE.Box3(), hit = new THREE.Vector3();
        for (const [tid, d] of toteDraw) { const c = new THREE.Vector3(d[0], (d[2] || 0) + 0.08, -d[1]);       // three coordinates (root turned)
          bb.setFromCenterAndSize(c, new THREE.Vector3(0.62, 0.3, 0.62)); if (!ray.ray.intersectBox(bb, hit)) continue;
          const t = hit.distanceTo(ray.ray.origin); if (t < bt) { bt = t; best = tid; } }
        if (best != null) { const carrier = [...S.robots.values()].find((r) => r.tote === best && r.st !== 3 && r.st !== 2);
          if (carrier && !e.shiftKey) { api.select(carrier.id); follow = true; lastInput = api.vnow(); controls.autoRotate = false; return; }   // a tote riding a robot: that robot (shift-click for the tote)
          api.focusTote(best); lastInput = api.vnow(); controls.autoRotate = false; return; } } }
    const hits = ray.intersectObjects([...robotIM, carried], false);
    let id = null;
    if (hits.length && hits[0].instanceId != null) {
      if (hits[0].object === carried) {      // carried totes are packed; find the robot under the hit point
        const hp = hits[0].point; let best = 1e9;
        for (const r of S.robots.values()) { const d = Math.hypot(r.x - hp.x, r.y + hp.z); if (d < best) { best = d; id = r.id; } }
      } else id = robotOrder[hits[0].instanceId];
    }
    if (id == null) { const aid = armUnder(e); if (aid != null) { api.focusCell(aid); lastInput = api.vnow(); controls.autoRotate = false; return; } }
    api.select(id); follow = id != null; lastInput = api.vnow(); controls.autoRotate = false;
  });

  // ---------------------------------------------------------------- loop, size, fps
  let running = true, frames = 0, fpsT = api.vnow(), fps = 0, raf = 0;
  const stat = { fps: 0, gpu, armErr: 0, wristFixed: 0, drawCalls: 0, robots: 0 };
  // picture-in-picture: a close-up of one arm (its stock tote, order tote and the item in hand) in a corner of the floor
  const pipCam = new THREE.PerspectiveCamera(40, 1.4, 0.05, 60);
  const pipBox = document.createElement("div"); pipBox.className = "gl-pip"; pipBox.hidden = true; wrap.append(pipBox);
  const pipLab = document.createElement("div"); pipLab.className = "gl-pip-label"; pipBox.append(pipLab);
  function renderPip() {
    const want = api.pip && api.pipCell ? api.pipCell() : null;     // the inset only with ?pip=1 (owner: no close-up frame on the page)
    const cl = want != null && S.map ? (S.map.cells || []).find((c) => c.id === want) : null;
    pipBox.hidden = !cl; if (!cl) return;
    const W = canvas.clientWidth, H = canvas.clientHeight; const pw = Math.round(Math.min(W * 0.4, 520)), ph = Math.round(pw / 1.4);
    const px = W - pw - 10, py = 10;                       // viewport origin is bottom-left in WebGL
    pipBox.style.width = pw + "px"; pipBox.style.height = ph + "px"; pipBox.style.right = "10px"; pipBox.style.bottom = "10px";
    pipLab.textContent = "Picking arm " + (cl.id + 1) + ", close up";
    // aim between the arm base and its two docks; look from the open side (away from the arm's back), slightly above
    // frame the stock tote, the order tote and the cup: aim at their middle; stand on the side AWAY from the gantry post,
    // so the post is behind the arm, never between the viewer and the arm
    const mx = (cl.base[0] + cl.bin[0] + cl.order[0]) / 3, my = (cl.base[1] + cl.bin[1] + cl.order[1]) / 3;
    const arm = arms.find((a) => a.id === cl.id); const post = arm && arm.post;
    // the gantry is on its own layer that this camera does not render, so nothing stands between the viewer and the arm;
    // the camera stands in front of the docks (away from the arm's back), slightly to the side
    let vx = mx - cl.base[0], vy = my - cl.base[1]; const vl = Math.hypot(vx, vy) || 1; vx /= vl; vy /= vl;
    const sx = -vy * 0.35, sy = vx * 0.35;
    const span = Math.max(Math.hypot(cl.bin[0] - cl.order[0], cl.bin[1] - cl.order[1]), 0.8) + 0.9;   // docks apart + a tote's width
    const dist = Math.max(2.4, span / (2 * Math.tan((pipCam.fov * Math.PI / 180) / 2) * (pw / ph)) * 1.6);
    pipCam.position.set(mx + (vx + sx) * dist, 1.2 + dist * 0.55, -(my + (vy + sy) * dist)); pipCam.lookAt(mx, 0.45, -my); pipCam.aspect = pw / ph; pipCam.updateProjectionMatrix();
    renderer.setScissorTest(true); renderer.setScissor(px, py, pw, ph); renderer.setViewport(px, py, pw, ph);
    renderer.render(scene, pipCam); renderer.setScissorTest(false); renderer.setViewport(0, 0, W, H);
  }
  function resize() {
    const box = wrap.parentElement; const avail = box ? box.clientHeight : 0;   // WATCH gives the floor a fixed share of the screen
    let w = wrap.clientWidth || 600, h = Math.round(avail > 260 ? avail : Math.min(window.innerHeight * 0.72, Math.max(320, w * 0.62)));
    if (CINEMA) { w = 1920; h = 1080; }
    if (canvas.width !== Math.round(w * renderer.getPixelRatio()) || canvas.height !== Math.round(h * renderer.getPixelRatio())) {
      renderer.setSize(w, h, true); camera.aspect = w / h; camera.updateProjectionMatrix();
    }
  }
  // ================================================================ CINEMA (capture, ?cinema=1): the 3D view fills the frame, a
  // scripted camera on the virtual clock, post-processing (GTAO ambient occlusion, depth of field for close shots), overlays.
  const W2T = (p) => new THREE.Vector3(p[0], p[2] != null ? p[2] : 0, -p[1]);          // Z-up floor [x,y,z] -> three
  const CIN = { pos: null, tgt: null, fov: 38, tween: null, follow: null, orbit: null, dof: 0, dim: null };
  const ease = { linear: (k) => k, inOut: (k) => k * k * (3 - 2 * k), out: (k) => 1 - (1 - k) * (1 - k), in: (k) => k * k };
  let composer = null, gtao = null, bokeh = null;
  if (FILM) {
    composer = new EffectComposer(renderer); composer.addPass(new RenderPass(scene, camera));
    gtao = new GTAOPass(scene, camera, 1920, 1080); gtao.output = GTAOPass.OUTPUT.Default; gtao.blendIntensity = 0.9;
    gtao.updateGtaoMaterial({ radius: 0.35, distanceExponent: 1.5, thickness: 1.2, scale: 1.0, samples: 16 }); composer.addPass(gtao);
    bokeh = new BokehPass(scene, camera, { focus: 3.0, aperture: 0.0008, maxblur: 0.006 }); bokeh.enabled = false; composer.addPass(bokeh);
    composer.addPass(new OutputPass());
  }
  if (CINEMA) { controls.enabled = false; pipBox.hidden = true; labelBox.classList.add("cinema-only"); }   // cinema: only contact labels show
  // quality ladder for the live page (Fable Dec 13): High = film look with GTAO and 2k shadows; Medium = no AO, 1k shadows;
  // Low = no AO, no shadows, 1x pixels. Auto starts High and steps down while the measured frame rate stays under 30.
  const QL = { want: api.quality || "auto", level: CINEMA ? "cinema" : (api.quality && api.quality !== "auto" ? api.quality : "high"), since: api.vnow(), frames: 0, fps: 0, note: "" };
  function applyQuality(lv) {
    if (CINEMA) return; QL.level = lv; QL.since = api.vnow(); QL.frames = 0;
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    renderer.setPixelRatio(lv === "high" ? dpr : 1);
    const sm = lv === "high" ? 2048 : lv === "medium" ? 1024 : 0;
    renderer.shadowMap.enabled = sm > 0; sun.castShadow = sm > 0;
    if (sm && sun.shadow.mapSize.x !== sm) { sun.shadow.mapSize.set(sm, sm); if (sun.shadow.map) { sun.shadow.map.dispose(); sun.shadow.map = null; } }
    scene.traverse((o) => { if (o.material) { const ms = Array.isArray(o.material) ? o.material : [o.material]; for (const m of ms) m.needsUpdate = true; } });
    if (composer) composer._sz = "";
    // Low: no image lighting (its per-pixel cost), no light pools (transparent overdraw); a brighter sky light instead
    if (FILM) { scene.environment = lv === "low" ? null : envTex; hemi.intensity = lv === "low" ? 1.0 : 0.35; if (poolMesh) poolMesh.visible = lv !== "low"; }
    if (api.onQuality) api.onQuality(QL);
  }
  function qualityTick(wall) {      // measured, never silent: the chosen level and its frame rate are shown next to the setting
    if (CINEMA || api.capture) return;
    QL.frames++; const dt = wall - QL.since;
    if (dt < 3000) return;
    QL.fps = QL.frames * 1000 / dt; QL.since = wall; QL.frames = 0;
    if (QL.want === "auto" && QL.fps < 30 && document.visibilityState === "visible") {
      if (QL.level === "high") return applyQuality("medium"); if (QL.level === "medium") return applyQuality("low");
    }
    if (api.onQuality) api.onQuality(QL);
  }
  function cinPose(wall) {           // -> {pos, tgt} in three coordinates for this frame
    if (CIN.tween) { const t = CIN.tween, k = Math.min(1, (wall - t.t0) / t.dur), e = (ease[t.ease] || ease.inOut)(k);
      const pos = t.fromP.clone().lerp(t.toP, e), tgt = t.fromT.clone().lerp(t.toT, e); CIN.fov = t.fromF + (t.toF - t.fromF) * e;
      if (k >= 1) { CIN.tween = null; CIN.pos = t.toP; CIN.tgt = t.toT; } return { pos, tgt }; }
    if (CIN.follow) { const f = CIN.follow, at = cinWhere(f.id, wall); if (at) {
        const h = at.h || 0; let off = f.offset || [-2.2, 1.4, 1.3];        // offset in the unit's frame: back, side, up
        // keep the subject at least minPx tall: never farther than the distance at which its height spans minPx
        const hm = f.id === "person" ? 1.8 : /^arm/.test(String(f.id)) ? 1.5 : 0.6, minPx = f.minPx || 160;
        const dmax = hm * 1080 / (2 * Math.tan(CIN.fov * Math.PI / 360) * minPx), dl = Math.hypot(off[0], off[1], off[2] - (at.z || 0.35));
        if (dl > dmax) { const k = dmax / dl; off = [off[0] * k, off[1] * k, (at.z || 0.35) + (off[2] - (at.z || 0.35)) * k]; }
        const ox = Math.cos(h) * off[0] - Math.sin(h) * off[1], oy = Math.sin(h) * off[0] + Math.cos(h) * off[1];
        const la = f.lookAhead || 0; const want = W2T([at.x + ox, at.y + oy, off[2]]), tg = W2T([at.x + Math.cos(h) * la, at.y + Math.sin(h) * la, at.z != null ? at.z : 0.35]);
        if (!CIN.fpos || CIN.fsnap > 0) { CIN.fpos = want.clone(); CIN.ftgt = tg.clone(); if (CIN.fsnap > 0) CIN.fsnap--; }
        CIN.fpos.lerp(want, 0.08); CIN.ftgt.lerp(tg, 0.15);   // a camera operator, not a rigid mount
        // inside the central 60%: if the subject drifts past 30% from the centre, the aim catches up at once
        camera.position.copy(CIN.fpos); camera.lookAt(CIN.ftgt); camera.updateMatrixWorld(); const sp = W2T([at.x, at.y, at.z != null ? at.z : 0.35]).project(camera);
        if (Math.abs(sp.x) > 0.6 || Math.abs(sp.y) > 0.6 || sp.z > 1) { CIN.ftgt.copy(tg); CIN.fpos.lerp(want, 0.5); }
        return { pos: CIN.fpos.clone(), tgt: CIN.ftgt.clone() }; } }
    if (CIN.orbit) { const o = CIN.orbit, a = o.a0 + (wall - o.t0) / 1000 * o.deg * Math.PI / 180;
      return { pos: W2T([o.t[0] + Math.cos(a) * o.r, o.t[1] + Math.sin(a) * o.r, o.h]), tgt: W2T(o.t) }; }
    return { pos: CIN.pos || camera.position.clone(), tgt: CIN.tgt || controls.target.clone() };
  }
  function cinWhere(id, wall) {      // a unit's floor pose: robot id, "arm3", "person", "tote:1234"
    if (typeof id === "number") { const r = S.robots.get(id); if (!r) return null; const p = r.dx(wall); return { x: p.x, y: p.y, h: p.h }; }
    if (id === "person") return S.person ? { x: S.person[0], y: S.person[1], h: personFig ? personFig.rotation.z : 0, z: 1.0 } : null;
    if (/^arm\d+$/.test(id)) { const cl = (S.map.cells || []).find((c) => c.id === +id.slice(3)); return cl ? { x: cl.base[0], y: cl.base[1], h: 0, z: 0.6 } : null; }
    if (/^tote:\d+$/.test(id)) { const d = toteDraw.get(+id.slice(5)); return d ? { x: d[0], y: d[1], h: d[6] || 0, z: d[2] } : null; }
    return null;
  }
  function cinApply(wall) {
    const { pos, tgt } = cinPose(wall);
    camera.position.copy(pos); camera.lookAt(tgt); controls.target.copy(tgt);
    if (camera.fov !== CIN.fov) { camera.fov = CIN.fov; camera.updateProjectionMatrix(); }
    // shadows fitted to what the camera sees: a 4k map over the shot, not the whole floor
    const d = pos.distanceTo(tgt), R = Math.max(3, Math.min(40, d * 1.1));
    sun.target.position.copy(tgt); sun.position.copy(tgt).add(new THREE.Vector3(R * 0.5, R * 1.6, R * 0.7));
    const sc = sun.shadow.camera; if (sc.right !== R) { sc.left = -R; sc.right = R; sc.top = R; sc.bottom = -R; sc.near = 0.5; sc.far = R * 5; sc.updateProjectionMatrix(); }
    sun.target.updateMatrixWorld();
    if (bokeh) { bokeh.enabled = CIN.dof > 0 && d < 6; if (bokeh.enabled) { bokeh.uniforms.focus.value = d; bokeh.uniforms.aperture.value = 0.0006 * CIN.dof; } }
    if (gtao) gtao.updateGtaoMaterial({ radius: Math.max(0.15, Math.min(1.2, d * 0.08)) });
    if (d < 7) camera.layers.disable(1); else camera.layers.enable(1);        // close shots: no camera gantry standing behind the arm
    buildingCull();
  }
  function armPose(n) {
    const cl = cellGeom(n); if (!cl || !cl.bin || !cl.order) return null;
    const mx = (cl.bin[0] + cl.order[0]) / 2, my = (cl.bin[1] + cl.order[1]) / 2;
    let vx = mx - cl.base[0], vy = my - cl.base[1]; const L = Math.hypot(vx, vy) || 1; vx /= L; vy /= L;     // from the arm toward its docks
    const asp = camera.aspect || 1.78, wide = asp < 1.7 ? 1.7 / asp : 1;      // a narrower panel than the film frame: step back to keep the same subject
    // stand on the side away from the neighbouring arms (8-arm floors put them 2-3 m apart): of the two three-quarter
    // positions, take the one whose line of sight to the docks passes farthest from any other arm base
    const others = (S.map.cells || []).filter((c) => c.id !== n && c.base).map((c) => c.base);
    const D = 1.9 * wide; let best = null;
    for (const sg of [1, -1]) { const sx = -vy * sg, sy = vx * sg; const px = mx + vx * D + sx * 0.9 * wide, py = my + vy * D + sy * 0.9 * wide;
      let clear = 1e9; for (const o of others) { for (let k = 0; k <= 10; k++) { const qx = px + (mx - px) * k / 10, qy = py + (my - py) * k / 10; clear = Math.min(clear, Math.hypot(o[0] - qx, o[1] - qy)); } }
      if (!best || clear > best.clear) best = { clear, px, py }; }
    const high = best.clear < 1.6;                       // a neighbour still near the line of sight: look over it from higher up
    if (high) { best.px = mx + (best.px - mx) * 0.75; best.py = my + (best.py - my) * 0.75; }
    return { pos: [best.px, best.py, (high ? 2.3 : 1.05) + 0.3 * (wide - 1)], target: [(mx * 2 + cl.base[0]) / 3, (my * 2 + cl.base[1]) / 3, 0.55], fov: 40 };
  }
  function cellGeom(n) { const cl = S.map && (S.map.cells || []).find((c) => c.id === n); return cl || null; }
  // screenOf: the on-screen box of a unit after the last drawn frame (page pixels), and whether any of it is seen
  const sbox = new THREE.Box3(), sv = new THREE.Vector3(), sray = new THREE.Raycaster();
  function unitBox(id) {             // -> Box3 in three coordinates, or null
    const fromFloor = (x0, y0, z0, x1, y1, z1) => sbox.set(new THREE.Vector3(Math.min(x0, x1), z0, -Math.max(y0, y1)), new THREE.Vector3(Math.max(x0, x1), z1, -Math.min(y0, y1)));
    let m;
    if (id === "person") { if (!S.person) return null; return fromFloor(S.person[0] - 0.3, S.person[1] - 0.3, 0, S.person[0] + 0.3, S.person[1] + 0.3, 1.8); }
    if ((m = /^robot(\d+)$/.exec(id))) { const r = S.robots.get(+m[1]); if (!r || r.nopose) return null; const p = r.dx(api.vnow()); const e = 0.36; return fromFloor(p.x - e, p.y - e, 0, p.x + e, p.y + e, r.tote ? 0.55 : 0.32); }
    if ((m = /^arm(\d+)$/.exec(id))) { const a = arms.find((x) => x.id === +m[1]); if (!a) return null; sbox.makeEmpty(); a.g.updateMatrixWorld(true);
      a.g.traverse((o) => { if (o.isMesh && o.layers.isEnabled(0) && o.visible) { o.geometry.computeBoundingBox(); const b = o.geometry.boundingBox.clone().applyMatrix4(o.matrixWorld); sbox.union(b); } }); return sbox.isEmpty() ? null : sbox; }
    if ((m = /^tool(\d+)$/.exec(id))) { const a = arms.find((x) => x.id === +m[1]); if (!a) return null; a.tip.getWorldPosition(sv); const h = S.held.get(a.id); const hz = h ? (h.sz || 0.05) + 0.02 : 0;
      return sbox.set(new THREE.Vector3(sv.x - 0.08, sv.y - 0.06 - hz, sv.z - 0.08), new THREE.Vector3(sv.x + 0.08, sv.y + 0.16, sv.z + 0.08)); }
    if ((m = /^tote(\d+)$/.exec(id))) { const d = toteDraw.get(+m[1]); if (!d) return null; const dm = toteDims(+m[1]); const e = Math.max(dm[0], dm[1]) / 2 + 0.02; return fromFloor(d[0] - e, d[1] - e, d[2] - 0.04, d[0] + e, d[1] + e, d[2] + 0.2); }
    if ((m = /^ship(\d+)$/.exec(id))) { const o = docksOf(S.map)[+m[1]]; if (!o) return null; const og = outGeom(S.map, o); const far = [o[0] + og.dir[0] * 10, o[1] + og.dir[1] * 10];
      return fromFloor(Math.min(o[0], far[0]) - 1.5, Math.min(o[1], far[1]) - 1.5, 0, Math.max(o[0], far[0]) + 1.5, Math.max(o[1], far[1]) + 1.5, 3.2); }
    return null;
  }
  function screenOf(id) {
    const b = unitBox(id); if (!b) return { visible: false, why: "no such unit now" };
    camera.updateMatrixWorld(); const rc = canvas.getBoundingClientRect(); let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, front = 0;
    for (let i = 0; i < 8; i++) { sv.set(i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z).project(camera); if (sv.z >= 1 || sv.z < -1) continue; front++;
      const px = rc.left + (sv.x + 1) / 2 * rc.width, py = rc.top + (1 - sv.y) / 2 * rc.height; x0 = Math.min(x0, px); x1 = Math.max(x1, px); y0 = Math.min(y0, py); y1 = Math.max(y1, py); }
    const clipped = front < 8 || x0 < rc.left || y0 < rc.top || x1 > rc.right || y1 > rc.bottom;      // partly behind the camera or past an edge
    if (front < 8 && front > 0) { x0 = Math.min(x0, rc.left); y0 = Math.min(y0, rc.top); x1 = Math.max(x1, rc.right); y1 = Math.max(y1, rc.bottom); }
    x0 = Math.max(x0, rc.left); y0 = Math.max(y0, rc.top); x1 = Math.min(x1, rc.right); y1 = Math.min(y1, rc.bottom);
    const out = { x: Math.round(x0), y: Math.round(y0), w: Math.max(0, Math.round(x1 - x0)), h: Math.max(0, Math.round(y1 - y0)), clipped };
    if (!front || out.w <= 0 || out.h <= 0) return Object.assign(out, { visible: false, why: "off screen" });
    // hidden? cast rays at 9 points of the box: seen if any first hit lands inside the (slightly grown) box
    const grown = b.clone().expandByScalar(0.06); const c = b.getCenter(new THREE.Vector3()), hs = b.getSize(new THREE.Vector3()).multiplyScalar(0.35);
    const meshes = []; scene.traverse((o) => { if ((o.isMesh || o.isInstancedMesh) && o.visible && o.layers.isEnabled(0)) meshes.push(o); });
    let seen = 0;
    for (const [dx, dy, dz] of [[0, 0, 0], [1, 1, 1], [-1, 1, -1], [1, -1, 1], [-1, -1, -1], [1, 1, -1], [-1, 1, 1], [0, 1, 0], [0, -1, 0]]) {
      const pnt = c.clone().add(new THREE.Vector3(dx * hs.x, dy * hs.y, dz * hs.z)); const dir = pnt.clone().sub(camera.position); const L = dir.length(); dir.normalize();
      sray.set(camera.position, dir); sray.far = L + 0.5; const hit = sray.intersectObjects(meshes, false)[0];
      if (!hit || grown.containsPoint(hit.point) || hit.distance >= L - 0.05) { seen++; }
    }
    return Object.assign(out, { visible: seen > 0, seen: seen + "/9" });
  }
  const cinema = {
    screenOf,
    where: (id) => { const w = cinWhere(typeof id === "string" && /^robot\d+$/.test(id) ? +id.slice(5) : /^tote\d+$/.test(id) ? "tote:" + id.slice(4) : id, api.vnow()); return w ? { x: w.x, y: w.y, z: w.z || 0, h: w.h } : null; },
    cam(c, ms, ez) { const fromP = camera.position.clone(), fromT = controls.target.clone(); const toP = c.pos ? W2T(c.pos) : fromP, toT = c.target ? W2T(c.target) : fromT;
      CIN.follow = null; CIN.orbit = null;
      if (!ms) { CIN.tween = null; CIN.pos = toP; CIN.tgt = toT; CIN.fov = c.fov || CIN.fov; } else CIN.tween = { t0: api.vnow(), dur: ms, ease: ez || "inOut", fromP, toP, fromT, toT, fromF: CIN.fov, toF: c.fov || CIN.fov }; },
    follow(id, o) { if (typeof id === "string" && /^robot\d+$/.test(id)) id = +id.slice(5); if (typeof id === "string" && /^tote\d+$/.test(id)) id = "tote:" + id.slice(4);
      CIN.tween = null; CIN.orbit = null; CIN.fpos = null; CIN.follow = { id, offset: o && o.offset, lookAhead: o && o.lookAhead, minPx: o && o.minPx };
      CIN.fsnap = o && o.snap === false ? 0 : 3;        // snap (default): the first frames jump onto the follow pose, easing only afterwards
      if (o && o.fov) CIN.fov = o.fov; },
    orbit(t, r, h, deg) { CIN.tween = null; CIN.follow = null; CIN.orbit = { t, r, h, deg, t0: api.vnow(), a0: 0 }; },
    dof(v) { CIN.dof = v || 0; },
    pickDetail(n, o) {  // the arm close from behind its tool rack: rack and the swap in front, the arm, both docks beyond it
      const cl = cellGeom(n); if (!cl || !cl.bin || !cl.order) return false; o = o || {};
      const bx = cl.base[0], by = cl.base[1], mx = (cl.bin[0] + cl.order[0]) / 2, my = (cl.bin[1] + cl.order[1]) / 2;
      let vx = bx + TOOL_RACK[0] - mx, vy = by + TOOL_RACK[1] - my; const L = Math.hypot(vx, vy) || 1; vx /= L; vy /= L;    // docks -> rack
      const side = o.side != null ? o.side : 0.7, back = o.back || 2.9, up = o.up || 2.4;
      const t = [(bx + mx) / 2, (by + my) / 2, 0.42];
      const others = (S.map.cells || []).filter((c) => c.id !== n && c.base).map((c) => c.base); let pos = null, bestC = -1;
      for (const sg of o.side != null ? [1] : [1, -1, 0]) { const p = [bx + vx * back - vy * side * sg, by + vy * back + vx * side * sg, up]; let clear = 1e9;   // the side whose line of sight passes farthest from other arms
        for (const ob of others) for (let k = 0; k <= 10; k++) clear = Math.min(clear, Math.hypot(ob[0] - (p[0] + (t[0] - p[0]) * k / 10), ob[1] - (p[1] + (t[1] - p[1]) * k / 10)));
        if (clear > bestC + 0.3) { bestC = clear; pos = p; } }
      this.cam({ pos, target: t, fov: o.fov || 40 }); CIN.dof = 1; return true; },
    armClose(n) {       // low three-quarter view: cup or fingers, item, stock tote and order tote all large in frame
      const P = armPose(n); if (!P) return false; this.cam(P); CIN.dof = 1; return true; },
    slotShot(x, y) {
      // racks here are solid blocks robots drive under, so there is no open side above the floor. The clear line of sight is
      // UNDER the racks, along a row of cell centres (posts stand only on cell corners, rails at 0.58 m run along the post lines):
      // the camera sits at 0.42 m, 2.6 m down the row, looking at the slot from below its rails. Of the four row directions,
      // the one with the fewest robots on the line is taken.
      const dirs = [[1, 0], [-1, 0], [0, 1], [0, -1]]; let best = null;
      for (const [dx, dy] of dirs) { let n = 0; for (const r of S.robots.values()) { if (r.nopose) continue; const ax = r.x - x, ay = r.y - y; const along = ax * dx + ay * dy, side = Math.abs(ax * dy - ay * dx);
          if (along > 0.4 && along < 2.8 && side < 0.45) n++; }
        if (!best || n < best.n) best = { n, dx, dy }; }
      this.cam({ pos: [x + best.dx * 1.9, y + best.dy * 1.9, 0.40], target: [x, y, 0.48], fov: 48 }); CIN.dof = 0; return best.n; },
    rackPickup(robot) { this.follow(robot, { offset: [-1.6, 1.1, 1.0], lookAhead: 0.3, fov: 42 }); CIN.dof = 1; },
    shippingDock(n) { const docks = docksOf(S.map); const o = docks[n || 0] || docks[0]; if (!o) return false; const og = outGeom(S.map, o);
      const sx = -og.dir[1], sy = og.dir[0];
      // from the floor, back from the wall and a little above: the belt, the door and the truck beyond it in one frame
      this.cam({ pos: [o[0] - og.dir[0] * 5.5 + sx * 2.4, o[1] - og.dir[1] * 5.5 + sy * 2.4, 2.6], target: [o[0] + og.dir[0] * 1.6, o[1] + og.dir[1] * 1.6, 0.9], fov: 45 }); CIN.dof = 0; return true; },
    personWalk() { this.follow("person", { offset: [-3.8, 2.6, 2.4], lookAhead: 0.5, fov: 45 }); CIN.dof = 0; },
    wideFloor(o) {     // inside the building, under the lights, from a corner across the floor; o.ms: a slow dolly along the near wall
      const W = S.map.w * CMv(), H = S.map.h * CMv();
      this.cam({ pos: [W * 0.06, H * 0.08, 5.6], target: [W * 0.5, H * 0.55, 0.4], fov: 55 }); CIN.dof = 0;
      if (o && o.ms) this.cam({ pos: [W * 0.32, H * 0.06, 5.0], target: [W * 0.62, H * 0.6, 0.4], fov: 55 }, o.ms, "inOut"); },
    parkingShot(o) {   // end of day: the whole parking area ('K' cells) from high up, every robot home in frame; o.ms: ease in
      const rows = S.map.rows || [], cm = CMv(); let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, n = 0;
      for (let j = 0; j < S.map.h; j++) for (let i = 0; i < S.map.w; i++) if ((rows[j] || "")[i] === "K") { n++; x0 = Math.min(x0, i * cm); x1 = Math.max(x1, (i + 1) * cm); y0 = Math.min(y0, j * cm); y1 = Math.max(y1, (j + 1) * cm); }
      if (!n) return { ok: false, parking: 0 };
      if (o && o.close) {                               // low three-quarter along the strip: robots pulling in and out, each large in frame
        const L = x1 - x0, Wd = y1 - y0, along = L >= Wd, f = o.at != null ? o.at : 0.3, fov2 = o.fov || 40;
        const tx = along ? x0 + L * f : (x0 + x1) / 2, ty = along ? (y0 + y1) / 2 : y0 + Wd * f;
        const side = (S.map.h * CMv() / 2 > (y0 + y1) / 2) ? 1 : -1;      // stand on the floor side of the strip, not against the wall
        const pos = along ? [tx - 3.5, ty + side * 4.6, 4.2] : [tx + side * 4.6, ty - 3.5, 4.2];
        this.cam({ pos, target: [tx + (along ? 2.5 : 0), ty - (along ? side * 0.6 : 0), 0.2], fov: fov2 }, o.ms, "inOut"); CIN.dof = 0;
        return { ok: true, parking: n, close: true, box: [x0, y0, x1, y1].map((v) => +v.toFixed(2)) }; }
      const fov = (o && o.fov) || 40, asp = camera.aspect || 16 / 9, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, pad = 1.25;
      const half = Math.max((y1 - y0) / 2, (x1 - x0) / 2 / asp) * pad + 0.6, d = half / Math.tan(fov * Math.PI / 360);
      const ty = cy + half * 0.55; this.cam({ pos: [cx, ty - d * 0.34, d * 0.94], target: [cx, ty, 0], fov }, o && o.ms, "inOut"); CIN.dof = 0;
      return { ok: true, parking: n, box: [x0, y0, x1, y1].map((v) => +v.toFixed(2)) }; },
    dim(ids) { CIN.dim = ids ? new Set(ids) : null; },
    pose: () => ({ pos: [camera.position.x, -camera.position.z, camera.position.y], target: [controls.target.x, -controls.target.z, controls.target.y], fov: camera.fov }),
  };
  function frame() {
    if (!running) return;
    if (!api.capture) raf = requestAnimationFrame(frame);       // capture mode: one frame per verra.advance()
    const wall = api.vnow();
    window.__verraFrameStart = performance.now();
    dtFrame = Math.min(100, wall - lastFrameT); lastFrameT = wall;
    resize(); update(wall);
    qualityTick(wall);
    if (CINEMA) { cinApply(wall); renderer.setScissorTest(false); const sz = canvas.clientWidth + "x" + canvas.clientHeight; if (composer._sz !== sz) { composer._sz = sz; composer.setPixelRatio(renderer.getPixelRatio()); composer.setSize(canvas.clientWidth, canvas.clientHeight); } composer.render(); }
    else {
    if (!follow && wall - lastInput > 20000 && (!api.autoCam || api.autoCam())) controls.autoRotate = true;   // owner Dec 14: Director off = no automatic turning
    else if (api.autoCam && !api.autoCam() && controls.autoRotate) controls.autoRotate = false;
    stepFlight();
    controls.update();
    if (camera.position.distanceTo(controls.target) < 7) camera.layers.disable(1); else camera.layers.enable(1);   // close: no camera gantry in the way
    buildingCull();                                                       // walls toward the camera and the roof above it: hidden
    renderer.setScissorTest(false); renderer.setViewport(0, 0, canvas.clientWidth, canvas.clientHeight);
    { const inset = api.focusInset ? api.focusInset() : 0, cw = canvas.clientWidth, ch = canvas.clientHeight;   // a panel over the right side: the picture centre moves into the free part
      if (inset > 0 && inset < cw * 0.8) { if (!camera.view || camera.view.offsetX !== Math.round(inset / 2) || camera.view.fullWidth !== cw || camera.view.fullHeight !== ch) camera.setViewOffset(cw, ch, Math.round(inset / 2), 0, cw, ch); }
      else if (camera.view && camera.view.enabled) camera.clearViewOffset(); }
    if (QL.level === "high" && composer) { const sz = canvas.clientWidth + "x" + canvas.clientHeight + "@" + renderer.getPixelRatio(); if (composer._sz !== sz) { composer._sz = sz; composer.setPixelRatio(renderer.getPixelRatio()); composer.setSize(canvas.clientWidth, canvas.clientHeight); }
      gtao.updateGtaoMaterial({ radius: Math.max(0.15, Math.min(1.2, camera.position.distanceTo(controls.target) * 0.06)) }); composer.render(); }
    else renderer.render(scene, camera);
    renderPip(); }
    if (bFirst) { bFirst = false; const t0f = window.__verraFrameStart; if (window.__verraBuild && t0f) window.__verraBuild.firstFrame = Math.round(performance.now() - t0f); }
    placeLabels(); placeQtag(wall);
    frames++;
    if (wall - fpsT >= 1000) { fps = frames * 1000 / (wall - fpsT); frames = 0; fpsT = wall;
      Object.assign(stat, { fps: Math.round(fps * 10) / 10, armErr, wristFixed, drawCalls: renderer.info.render.calls, robots: S.robots.size }); api.onStat(stat); }
  }
  if (!CINEMA) applyQuality(QL.level);
  frame();
  window.VERRA3D = stat;
  window.VERRA3D_TEST = {            // for screenshots: where is something happening right now
    anim() { for (const [id, an] of anims) if (api.vnow() - an.t0 < an.dur) { const r = S.robots.get(an.robot); if (r) return [r.x, r.y, id]; } return null; },
    held() { for (const [c] of S.held) { const cl = (S.map.cells || []).find((x) => x.id === c); if (cl) return [cl.base[0], cl.base[1], c]; } return null; },
    geom: () => geomLog.slice(),
    dbg() { const out = []; const mm = new THREE.Matrix4(), pp = new THREE.Vector3();
      const sc = new THREE.Vector3(), qq = new THREE.Quaternion();
      for (let i = 0; i < items.count; i++) { items.getMatrixAt(i, mm); mm.decompose(pp, qq, sc); out.push([+pp.x.toFixed(2), +pp.y.toFixed(2), +pp.z.toFixed(2), +sc.x.toFixed(2), +sc.y.toFixed(2), +sc.z.toFixed(2)]); }
      const tips = arms.map((a) => { a.tip.getWorldPosition(tipW); root.worldToLocal(tipW); return [a.id, +tipW.x.toFixed(2), +tipW.y.toFixed(2), +tipW.z.toFixed(2)]; });
      return { held: [...S.held.keys()], tips, items: out.slice(-4), n: items.count }; },
    out() { for (const [id, ob] of outbound) if (api.vnow() - ob.t0 < 2500) return id; return null; },
  };
  return {
    ok: true, gpu, stat,
    home: () => home(),
    nav(op, a, k) {                    // k: fraction of one step (held keys call this every frame)                       // qnx2 Dec 14 (owner: easy map controls): buttons and keys move the camera like a drag would
      flight = null; follow = false; controls.autoRotate = false; lastInput = api.vnow();
      const t = controls.target, p = camera.position, off = p.clone().sub(t);
      if (op === "zoom") { off.setLength(Math.min(controls.maxDistance, Math.max(controls.minDistance, off.length() * Math.pow(a, k || 1)))); p.copy(t).add(off); }
      else if (op === "rotate") { off.applyAxisAngle(camera.up, a * (k || 1)); p.copy(t).add(off); }
      else if (op === "pan") {
        camera.updateMatrixWorld(); const right = new THREE.Vector3().setFromMatrixColumn(camera.matrixWorld, 0); right.addScaledVector(camera.up, -right.dot(camera.up)).normalize();
        const fwd = new THREE.Vector3().crossVectors(camera.up, right).normalize(); const step = Math.max(0.6, off.length() * 0.12) * (k || 1);
        const mv = right.multiplyScalar(a[0] * step).add(fwd.multiplyScalar(a[1] * step)); p.add(mv); t.add(mv);
      }
      controls.update();
    },
    renderOnce: () => frame(),
    fly: (x, y, dist, instant, d) => flyTo(x, y, dist || 6, instant, d),
    followRobot: (id, hi, chase) => { followId = chase && id != null ? id : null; hiId = hi != null ? hi : id; },      // highlight (others dimmed); chase: the camera rides along (owner Dec 14: idle = focus a worker)
    rebuild: () => { mapKey = ""; },
    followSel: (on) => { follow = !!on; },
    contactLabel(x, y, text) { addLabel(x, y, 1.3, text, 3000, "cin contact"); },
    tag(key, track, text, cls, dz) { setTag(key, track, text, cls, dz); },   // track: "tote:<id>" | "arm<n>" | robot id; text null removes
    tagKeys: () => [...tags.keys()],
    stepOnly(wall) { update(wall); },                         // capture scans: update and check what would be drawn, no rendering
    rackCellOf(x, y) { return rackCells ? rackCells.has(Math.floor(x / CMv()) + "," + Math.floor(y / CMv())) : false; },
    onLoad: (e) => onLoad(e),
    resetState() { itemPose.clear(); itemAnimOK = api.vnow() + 2500; excSlot.clear(); excZ.clear(); loadDone.clear(); toteMem.clear(); anims.clear(); outbound.clear(); carriedYaw.clear(); carriedPose.clear(); toteRef.clear(); dockSeen.clear(); dockOnRobot.clear(); itemsDrawnPrev = new Map(); },   // after a seek: no slides or belt rides from before it
    setQuality(q) { QL.want = q; applyQuality(q === "auto" ? "high" : q); },
    quality: () => ({ want: QL.want, level: QL.level, fps: Math.round(QL.fps * 10) / 10 }),
    flyArm(n) { const P = armPose(n); if (!P) return false;      // the whole panel flies to the arm (cinema armClose framing)
      flight = { t0: api.vnow(), dur: 1200, fromP: camera.position.clone(), fromT: controls.target.clone(), toP: W2T(P.pos), toT: W2T(P.target) }; follow = false; controls.autoRotate = false; lastInput = api.vnow(); return true; },
    cinema,
    stop() { running = false; cancelAnimationFrame(raf); controls.dispose(); renderer.dispose(); canvas.remove(); labelBox.remove(); delete window.VERRA3D; },
  };
}
