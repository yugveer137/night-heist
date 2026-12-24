// glue.js — runs AFTER the game's own script.
// Unreal calls __ue_tick() once per frame and __ue_key() when a key goes down or up.

// sounds: the web game makes its sounds from tones and noise. Write them down; Unreal plays them.
const __WAVES = { sine: 0, square: 1, triangle: 2, sawtooth: 3 };
tone = function (f, dur, type = 'sine', vol = 0.1, to = null, delay = 0) {
  if (quiet || __ue.snd.length > 400) return;
  __ue.snd.push(0, f, dur, __WAVES[type] || 0, vol, to || 0, delay);
};
noise = function (dur, vol, freq) {
  if (quiet || __ue.snd.length > 400) return;
  __ue.snd.push(1, freq, dur, 0, vol, 0, 0);
};
initAudio = function () {};

// boxes: the game builds everything out of boxes and triangles. Unreal has a fast built-in version of both
// (see HeistVM.cpp); it writes exactly the same numbers as the game's own code.
const __jsBox = Batch.prototype.box, __jsTri = Batch.prototype.tri;
// a self-check: build the same random boxes and triangles both ways and count the numbers that differ
function __ue_boxcheck() {
  const A = new Batch(64), B = new Batch(64), R = () => Math.random() * 20 - 10;
  for (let k = 0; k < 400; k++) {
    const v = [R(), R(), R(), R(), R(), R()], c = [Math.random(), Math.random(), Math.random()], m = k % 14, T = k % 3 ? TF(R(), R(), R(), R()) : null;
    A.box(...v, c, m, T); __jsBox.call(B, ...v, c, m, T);
    const p = [[R(), R(), R()], [R(), R(), R()], [R(), R(), R()]];
    A.tri(p[0], k % 7 ? p[1] : p[0], p[2], c, m); __jsTri.call(B, p[0], k % 7 ? p[1] : p[0], p[2], c, m);
  }
  let bad = A.n === B.n ? 0 : 1e9, worst = 0;
  for (let i = 0; i < B.n * 10; i++) { const d = Math.abs(A.a[i] - B.a[i]); if (!(d <= 1e-6)) bad++; if (d > worst) worst = d; }
  return `${B.n} corners, ${bad} numbers differ, biggest difference ${worst}`;
}
if (typeof __native_box === 'function') {
  const room = (B, more) => {
    if ((B.n + more) * 10 <= B.a.length) return;
    let len = B.a.length * 2;
    while ((B.n + more) * 10 > len) len *= 2;
    const b = new Float32Array(len); b.set(B.a); B.a = b;
  };
  Batch.prototype.box = function (x0, y0, z0, x1, y1, z1, c, m = 0, T = null) {
    room(this, 36);
    if (T) __native_box(this.a, this.n, x0, y0, z0, x1, y1, z1, c[0], c[1], c[2], m, T.x, T.y, T.z, T.c, T.s);
    else __native_box(this.a, this.n, x0, y0, z0, x1, y1, z1, c[0], c[1], c[2], m);
    this.n += 36;
  };
  Batch.prototype.tri = function (p0, p1, p2, c, m = 0) {
    room(this, 3);
    __native_tri(this.a, this.n, p0[0], p0[1], p0[2], p1[0], p1[1], p1[2], p2[0], p2[1], p2[2], c[0], c[1], c[2], m);
    this.n += 3;
  };
}

const __STATES = { title: 0, play: 1, dead: 2, won: 3 };
// numbers Unreal reads every frame, in one flat list (see FHeistFrame in HeistVM.h)
__ue.F = new Float64Array(160);
__ue.sndBuf = new Float64Array(420);

function __ue_tick(dt) {
  dt = Math.min(0.033, Math.max(0, dt));
  __ue.nowMs += dt * 1000;
  const hud = __ue.hud;
  hud.n = 0; hud.strs.length = 0;
  update(dt);
  render();
  const F = __ue.F, Uf = __ue.U;
  let i = 0;
  const put3 = v => { F[i++] = v ? v[0] : 0; F[i++] = v ? v[1] : 0; F[i++] = v ? v[2] : 0; };
  F[i++] = __STATES[state] || 0;                                   // 0
  F[i++] = AREA_IDS.indexOf(cur);                                  // 1
  F[i++] = level;                                                  // 2
  put3(Uf.uEye); put3(Uf.uDir);                                    // 3..8
  F[i++] = Uf.uAmbient || 0; F[i++] = Uf.uTorch || 0;              // 9, 10
  put3(Uf.uFog); F[i++] = Uf.uFogD || 30;                          // 11..14
  put3(Uf.uSunDir); put3(Uf.uSunCol); put3(Uf.clear);              // 15..23
  const LP = Uf['uLP[0]'], LC = Uf['uLC[0]'];
  for (let k = 0; k < 16; k++) F[i++] = LP ? LP[k] : 0;            // 24..39
  for (let k = 0; k < 12; k++) F[i++] = LC ? LC[k] : 0;            // 40..51
  const D = __ue.draws, nd = Math.min(8, D.length);
  F[i++] = nd;                                                     // 52
  for (let k = 0; k < 8; k++) {                                    // 53..108 (8 x 7)
    const d = D[k];
    if (k < nd) { F[i++] = d.buf.id; F[i++] = d.buf.ver; F[i++] = d.n; F[i++] = d.alpha; F[i++] = d.layer; F[i++] = d.blend ? 1 : 0; F[i++] = d.buf.isStatic ? 1 : 0; __ue['d' + k] = d.data; }
    else { i += 7; __ue['d' + k] = null; }
  }
  F[i++] = hud.n;                                                  // 109
  F[i++] = hud.strs.length;                                        // 110
  const ns = Math.min(__ue.snd.length, __ue.sndBuf.length);
  for (let k = 0; k < ns; k++) __ue.sndBuf[k] = __ue.snd[k];
  __ue.snd.length = 0;
  F[i++] = ns / 7;                                                 // 111
  F[i++] = time;                                                   // 112
  F[i++] = loots ? loots.length : 0;                               // 113
  F[i++] = lootCount || 0;                                         // 114
  F[i++] = player ? player.hp : 0;                                 // 115
  F[i++] = __ue.deleted.length;                                    // 116
  __ue.hudBuf = hud.buf; __ue.hudStrs = hud.strs;
  return 0;
}

// the list of glowing things on this floor, for real Unreal lights: [x, y, z, radius, r, g, b] each
__ue.glow = new Float64Array(7 * 128);
function __ue_glows() {
  const G = __ue.glow; let n = 0;
  const add = (x, y, z, rad, r, g, b) => { if (n < 128) { G.set([x, y, z, rad, r, g, b], n * 7); n++; } };
  if (state !== 'title' && cur !== 'outside') {
    for (const L of loots) if (L.area === cur && !L.stolen) add(L.x * U, 1.5, L.y * U, 3.2, 0.5, 0.4, 0.14);
    for (const z of areas[cur].cops) if (!z.dead) add(z.x * U, 1.2, z.y * U, -1, z.ang, z.state === 'chase' ? 1 : 0, 0);      // radius -1: an officer's flashlight (r holds his angle)
  }
  return n;
}

function __ue_key(down, key, repeat) {
  const list = __ue.handlers[down ? 'keydown' : 'keyup'] || [];
  const e = { key, code: key === ' ' ? 'Space' : key, repeat: !!repeat, preventDefault() {}, stopPropagation() {} };
  for (const fn of list) fn(e);
}
function __ue_blur() { for (const fn of __ue.handlers.blur || []) fn({}); }
function __ue_canvas(id) { const c = __ue.canvases[id]; return c && c._ctx ? c : null; }
function __ue_freeCanvases(keep) { for (const id in __ue.canvases) if (!keep.includes(+id)) delete __ue.canvases[id]; }
function __ue_takeDeleted() { const d = __ue.deleted.slice(); __ue.deleted.length = 0; return d; }
