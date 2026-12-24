// prelude.js — runs BEFORE the game's own script.
// It is a tiny pretend web browser, so the exact same game script that runs on the
// web page can run inside Unreal Engine. Nothing is drawn here: every drawing call is
// written down in a list, and the Unreal side reads the lists and draws them.

var window = globalThis, self = globalThis;
var __ue = {
  draws: [],          // 3D draw calls of this frame
  U: {},              // the 3D shader settings of this frame (camera, lights, fog)
  deleted: [],        // 3D buffers thrown away (so Unreal can free its copies)
  snd: [],            // sounds asked for this frame
  canvases: {},       // off-screen 2D canvases (the minimap pictures)
  handlers: {},       // keyboard handlers the game registered
  nowMs: 0,
  skipText: { 'or play with friends': 1 },      // there is no multiplayer button in the Unreal version
};
var __ue_log = typeof __native_log === 'function' ? __native_log : (typeof print === 'function' ? print : function () {});
var __ue_measure = typeof __native_measure === 'function' ? __native_measure : function (str, size) { return str.length * size * 0.55; };

var console = { log: (...a) => __ue_log(a.join(' ')), warn: (...a) => __ue_log('warn: ' + a.join(' ')), error: (...a) => __ue_log('error: ' + a.map(e => e && e.stack ? e + '\n' + e.stack : e).join(' ')), info() {}, debug() {} };
var performance = { now: () => __ue.nowMs };
var devicePixelRatio = 2;
function addEventListener(type, fn) { (__ue.handlers[type] = __ue.handlers[type] || []).push(fn); }
function removeEventListener() {}
function requestAnimationFrame(fn) { __ue.raf = fn; return 0; }
function cancelAnimationFrame() {}
function setInterval() { return 0; }
function setTimeout() { return 0; }
function clearInterval() {}
function clearTimeout() {}

// ---------------------------------------------------------------- 2D canvas (the HUD)
// every call is stored as: op number, then a fixed count of numbers
const __OP = {
  save: [1, 0], restore: [2, 0], translate: [3, 2], rotate: [4, 1], scale: [5, 2], setTransform: [6, 6],
  beginPath: [7, 0], moveTo: [8, 2], lineTo: [9, 2], closePath: [10, 0], arc: [11, 6], arcTo: [12, 5], ellipse: [13, 8],
  quadraticCurveTo: [14, 4], bezierCurveTo: [15, 6], rect: [16, 4], fill: [17, 0], stroke: [18, 0], clip: [19, 0],
  fillRect: [20, 4], strokeRect: [21, 4], clearRect: [22, 4],
};
const __CSS_NAMES = { white: [1, 1, 1, 1], black: [0, 0, 0, 1], transparent: [0, 0, 0, 0], red: [1, 0, 0, 1], gold: [1, 0.843, 0, 1], gray: [0.5, 0.5, 0.5, 1], grey: [0.5, 0.5, 0.5, 1] };
const __cssCache = {};
function __css(s) {
  let c = __cssCache[s];
  if (c) return c;
  c = [0, 0, 0, 1];
  if (typeof s === 'string') {
    const t = s.trim().toLowerCase();
    if (t[0] === '#') {
      const h = t.slice(1);
      if (h.length === 3 || h.length === 4) { c = [...h].map(x => parseInt(x + x, 16) / 255); if (c.length === 3) c.push(1); }
      else { c = [0, 2, 4].map(i => parseInt(h.slice(i, i + 2), 16) / 255); c.push(h.length >= 8 ? parseInt(h.slice(6, 8), 16) / 255 : 1); }
    } else if (t.startsWith('rgb')) {
      const p = t.slice(t.indexOf('(') + 1, t.lastIndexOf(')')).split(',').map(Number);
      c = [p[0] / 255, p[1] / 255, p[2] / 255, p.length > 3 ? p[3] : 1];
    } else if (__CSS_NAMES[t]) c = __CSS_NAMES[t];
    else __ue_log('unknown colour: ' + s);
  }
  for (let i = 0; i < 4; i++) if (!(c[i] >= 0)) c[i] = 0;
  return __cssCache[s] = c;
}
let __canvasId = 0;
class __Ctx2D {
  constructor(canvas) {
    this.canvas = canvas; this.buf = new Float64Array(8192); this.n = 0; this.strs = [];
    this._fill = '#000000'; this._stroke = '#000000'; this._lw = 1; this._cap = 'butt'; this._join = 'miter'; this._alpha = 1; this._comp = 'source-over';
    this._font = '10px sans-serif'; this._size = 10; this._bold = 0; this._fam = 0; this._align = 'start'; this._base = 'alphabetic';
  }
  _room(k) { if (this.n + k > this.buf.length) { const b = new Float64Array(this.buf.length * 2); b.set(this.buf); this.buf = b; } }
  _p(a) { this._room(a.length); for (let i = 0; i < a.length; i++) this.buf[this.n++] = +a[i] || 0; if (this.canvas) this.canvas._ver++; }
  set fillStyle(v) {
    this._fill = v;
    if (v && v._grad) { const g = v, o = [36, g.x0, g.y0, g.r0, g.x1, g.y1, g.r1, Math.min(4, g.stops.length)]; for (let i = 0; i < 4; i++) { const s = g.stops[i] || [0, [0, 0, 0, 0]]; o.push(s[0], s[1][0], s[1][1], s[1][2], s[1][3]); } this._p(o); }
    else { const c = __css(v); this._p([23, c[0], c[1], c[2], c[3]]); }
  }
  get fillStyle() { return this._fill; }
  set strokeStyle(v) { this._stroke = v; const c = __css(v); this._p([24, c[0], c[1], c[2], c[3]]); }
  get strokeStyle() { return this._stroke; }
  set lineWidth(v) { this._lw = v; this._p([25, v]); }
  get lineWidth() { return this._lw; }
  set lineCap(v) { this._cap = v; this._p([26, v === 'round' ? 1 : v === 'square' ? 2 : 0]); }
  get lineCap() { return this._cap; }
  set lineJoin(v) { this._join = v; this._p([27, v === 'round' ? 1 : v === 'bevel' ? 2 : 0]); }
  get lineJoin() { return this._join; }
  set globalAlpha(v) { this._alpha = v; this._p([28, v]); }
  get globalAlpha() { return this._alpha; }
  set globalCompositeOperation(v) { this._comp = v; this._p([29, v === 'destination-out' ? 1 : 0]); }
  get globalCompositeOperation() { return this._comp; }
  set font(v) {
    this._font = v;
    const m = /([\d.]+)px/.exec(v);
    this._size = m ? +m[1] : 10; this._bold = /bold/.test(v) ? 1 : 0; this._fam = /Impact/.test(v) ? 1 : 0;
    this._p([30, this._bold, this._size, this._fam]);
  }
  get font() { return this._font; }
  set textAlign(v) { this._align = v; this._p([31, v === 'center' ? 1 : v === 'right' || v === 'end' ? 2 : 0]); }
  get textAlign() { return this._align; }
  set textBaseline(v) { this._base = v; this._p([32, v === 'middle' ? 1 : v === 'top' || v === 'hanging' ? 2 : v === 'bottom' ? 3 : 0]); }
  get textBaseline() { return this._base; }
  _text(op, str, x, y) { str = String(str); if (__ue.skipText[str]) return; this.strs.push(str); this._p([op, this.strs.length - 1, x, y]); }
  fillText(str, x, y) { this._text(33, str, x, y); }
  strokeText(str, x, y) { this._text(34, str, x, y); }
  measureText(str) { return { width: __ue_measure(String(str), this._size, this._bold, this._fam) }; }
  drawImage(img, x, y, w, h) { if (img && img._ctx) this._p([35, img._id, img._ver, x, y, w === undefined ? img.width : w, h === undefined ? img.height : h]); }
  createRadialGradient(x0, y0, r0, x1, y1, r1) { return { _grad: 1, x0, y0, r0, x1, y1, r1, stops: [], addColorStop(o, c) { this.stops.push([o, __css(c)]); } }; }
  createLinearGradient(x0, y0, x1, y1) { return { _grad: 2, x0, y0, r0: -1, x1, y1, r1: -1, stops: [], addColorStop(o, c) { this.stops.push([o, __css(c)]); } }; }
  arc(x, y, r, a0, a1, ccw) { this._p([11, x, y, r, a0, a1, ccw ? 1 : 0]); }
  ellipse(x, y, rx, ry, rot, a0, a1, ccw) { this._p([13, x, y, rx, ry, rot, a0, a1, ccw ? 1 : 0]); }
  setLineDash() {}
}
for (const name in __OP) {
  if (name === 'arc' || name === 'ellipse') continue;
  const [op, argc] = __OP[name];
  __Ctx2D.prototype[name] = function (a, b, c, d, e, f) {
    this._room(argc + 1);
    const B = this.buf; let n = this.n;
    B[n++] = op;
    if (argc > 0) B[n++] = +a || 0; if (argc > 1) B[n++] = +b || 0; if (argc > 2) B[n++] = +c || 0;
    if (argc > 3) B[n++] = +d || 0; if (argc > 4) B[n++] = +e || 0; if (argc > 5) B[n++] = +f || 0;
    this.n = n;
    if (this.canvas) this.canvas._ver++;
  };
}

// ---------------------------------------------------------------- 3D (WebGL): just write down what is drawn
const __GLC = { ARRAY_BUFFER: 1, STATIC_DRAW: 2, DYNAMIC_DRAW: 3, TRIANGLES: 4, COLOR_BUFFER_BIT: 16384, DEPTH_BUFFER_BIT: 256, BLEND: 10, DEPTH_TEST: 11,
  VERTEX_SHADER: 20, FRAGMENT_SHADER: 21, COMPILE_STATUS: 30, LINK_STATUS: 31, FLOAT: 40, SRC_ALPHA: 50, ONE_MINUS_SRC_ALPHA: 51 };
function __makeGL() {
  let cur = null, nextId = 1, blend = false, layer = 0;
  const nop = function () {};
  const g = Object.assign({}, __GLC, {
    createShader: () => ({}), getShaderParameter: () => true, getShaderInfoLog: () => '',
    createProgram: () => ({}), getProgramParameter: () => true, getProgramInfoLog: () => '',
    getAttribLocation: () => 0, getUniformLocation: (p, name) => name,
    createBuffer: () => ({ id: nextId++, ver: 0, data: null, isStatic: false }),
    deleteBuffer(b) { if (b) __ue.deleted.push(b.id); },
    bindBuffer(t, b) { cur = b; },
    bufferData(t, data, usage) { if (!cur) return; cur.isStatic = usage === __GLC.STATIC_DRAW; cur.data = cur.isStatic ? new Float32Array(data) : data; cur.ver++; },
    drawArrays(mode, first, n) { if (cur && n > 0) __ue.draws.push({ buf: cur, data: cur.data, n, alpha: __ue.U.uAlpha === undefined ? 1 : __ue.U.uAlpha, layer, blend }); },
    clear(mask) { if (mask & __GLC.COLOR_BUFFER_BIT) { __ue.draws.length = 0; layer = 0; } else layer++; },
    clearColor(r, gg, b) { __ue.U.clear = [r, gg, b]; },
    enable(x) { if (x === __GLC.BLEND) blend = true; }, disable(x) { if (x === __GLC.BLEND) blend = false; },
    uniform1f(l, v) { __ue.U[l] = v; }, uniform3fv(l, v) { __ue.U[l] = v; }, uniform4fv(l, v) { __ue.U[l] = v; }, uniformMatrix4fv(l, t, v) { __ue.U[l] = v; },
  });
  return new Proxy(g, { get: (t, k) => k in t ? t[k] : nop });
}

// ---------------------------------------------------------------- the page
function __makeEl(tag) {
  const el = {
    tagName: tag, style: { setProperty() {} }, hidden: false, width: 0, height: 0, offsetWidth: 0, offsetHeight: 0, clientWidth: 960, clientHeight: 640,
    innerHTML: '', textContent: '', dataset: {}, classList: { add() {}, remove() {}, toggle() {}, contains() { return false; } },
    addEventListener() {}, removeEventListener() {}, blur() {}, focus() {}, appendChild() {}, remove() {}, setAttribute() {}, getAttribute() { return null; },
    querySelector() { return null; }, querySelectorAll() { return []; }, closest() { return null; },
    _id: 0, _ver: 0, _ctx: null, _gl: null,
    getContext(kind) {
      if (kind === '2d') {
        if (!this._ctx) { this._ctx = new __Ctx2D(this); if (this._main) __ue.hud = this._ctx; else { this._id = ++__canvasId; __ue.canvases[this._id] = this; } }
        return this._ctx;
      }
      if (!this._gl) this._gl = __makeGL();
      return this._gl;
    },
  };
  return el;
}
const __els = {};
var document = {
  getElementById(id) { if (!__els[id]) { __els[id] = __makeEl(id); if (id === 'hud') __els[id]._main = true; } return __els[id]; },
  createElement(tag) { return __makeEl(tag); },
  addEventListener() {}, removeEventListener() {},
  head: __makeEl('head'), body: __makeEl('body'),
};
