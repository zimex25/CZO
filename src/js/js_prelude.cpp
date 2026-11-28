// CZO Engine — JS: preludium (czysty JS wykonywany raz na kontekst). Klasy DOM, zdarzenia, Web API.
// Dostaje obiekt G z funkcjami natywnymi (niewidoczny dla strony) i zwraca haki dla C++.
#include "js_internal.h"

namespace gm {
namespace jsi {

const char* const kPrelude = R"JS((function (G) {
'use strict';
const g = globalThis;
const LS = Symbol('gmListeners'), HC = Symbol('gmHandlers'), CL = Symbol('gmClassList'), ST = Symbol('gmStyle'),
      DS = Symbol('gmDataset'), TC = Symbol('gmTemplate');
const def = (o, props) => { for (const k of Object.keys(props)) Object.defineProperty(o, k, Object.getOwnPropertyDescriptor(props, k)); };
const report = (e) => { try { G.console(3, 'Uncaught ' + (e && e.stack ? e + '\n' + e.stack : String(e))); } catch (_) {} };
const illegal = () => { throw new TypeError('Illegal constructor'); };
// Web Animations API: CZO does not animate frames, so an animation finishes immediately and its final keyframe is
// applied (frameworks such as Framer Motion render content with opacity:0 and reveal it via element.animate()).
const CAMEL = (k) => k.startsWith('--') ? k : k.replace(/-([a-z])/g, (m, c) => c.toUpperCase());
const KEYFRAME_META = { offset: 1, easing: 1, composite: 1 };
function czoFinalFrame(keyframes) {
  const last = {};
  if (Array.isArray(keyframes)) { if (keyframes.length) Object.assign(last, keyframes[keyframes.length - 1]); }
  else if (keyframes && typeof keyframes === 'object') {
    for (const k of Object.keys(keyframes)) { const v = keyframes[k]; last[k] = Array.isArray(v) ? v[v.length - 1] : v; }
  }
  for (const k of Object.keys(last)) if (KEYFRAME_META[k]) delete last[k];
  return last;
}
class Animation {
  constructor(effect) {
    this.effect = effect || null; this.id = ''; this.playState = 'finished'; this.pending = false; this.playbackRate = 1;
    this.currentTime = effect && effect._duration || 0; this.startTime = 0; this.timeline = null; this.replaceState = 'active';
    this.onfinish = null; this.oncancel = null; this.onremove = null; this._ls = {};
    this.ready = NativePromise.resolve(this); this.finished = NativePromise.resolve(this);
  }
  addEventListener(t, f) { (this._ls[t] = this._ls[t] || []).push(f); }
  removeEventListener(t, f) { const l = this._ls[t]; if (l) { const i = l.indexOf(f); if (i >= 0) l.splice(i, 1); } }
  dispatchEvent(e) { const l = (this._ls[e.type] || []).slice(); for (const f of l) { try { f.call(this, e); } catch (x) { report(x); } } return true; }
  _fire(type) {
    const e = new Event(type); try { Object.defineProperty(e, 'currentTime', { value: this.currentTime }); } catch (_) {}
    const h = this['on' + type]; if (typeof h === 'function') { try { h.call(this, e); } catch (x) { report(x); } }
    this.dispatchEvent(e);
  }
  commitStyles() { if (this.effect) this.effect._apply(true); }
  persist() {} play() { this.playState = 'finished'; } pause() {} reverse() {} updatePlaybackRate(r) { this.playbackRate = r; }
  finish() { this.playState = 'finished'; }
  cancel() { this.playState = 'idle'; this._fire('cancel'); }
}
class KeyframeEffect {
  constructor(target, keyframes, options) {
    this.target = target || null; this._frames = keyframes; this._opts = typeof options === 'number' ? { duration: options } : (options || {});
    this._duration = +this._opts.duration || 0; this.composite = 'replace'; this.pseudoElement = this._opts.pseudoElement || null;
  }
  getKeyframes() { return Array.isArray(this._frames) ? this._frames.slice() : [czoFinalFrame(this._frames)]; }
  setKeyframes(k) { this._frames = k; }
  getTiming() { return Object.assign({ delay: 0, endDelay: 0, fill: 'auto', iterations: 1, duration: this._duration, direction: 'normal', easing: 'linear' }, this._opts); }
  getComputedTiming() { const t = this.getTiming(); return Object.assign(t, { progress: null, currentIteration: null, activeDuration: this._duration, endTime: this._duration, localTime: this._duration }); }
  updateTiming(t) { Object.assign(this._opts, t || {}); }
  _apply(all) {
    const el = this.target; if (!el || !el.style || this.pseudoElement) return;
    const fill = this._opts.fill || 'none';
    const keep = all || fill === 'forwards' || fill === 'both';
    const it = this._opts.iterations;
    if (it === Infinity) return;   // infinite loops (spinners): leave the element in its own state
    const last = czoFinalFrame(this._frames);
    for (const k of Object.keys(last)) {
      const prop = CAMEL(k);
      // without fill the browser would return to the element's own style; opacity/visibility are still applied,
      // because content would otherwise stay invisible forever (we have no frames in between)
      if (!keep && prop !== 'opacity' && prop !== 'visibility') continue;
      try { if (prop.startsWith('--')) el.style.setProperty(prop, String(last[k])); else el.style[prop] = String(last[k]); } catch (_) {}
    }
  }
}
function czoAnimate(el, keyframes, options) {
  const fx = new KeyframeEffect(el, keyframes, options);
  if (options && typeof options === 'object' && options.id) { /* id kept on animation below */ }
  fx._apply(false);
  const a = new Animation(fx);
  if (options && typeof options === 'object' && options.id) a.id = String(options.id);
  setTimeout(() => { a._fire('finish'); }, 0);
  return a;
}
// Native Promise captured BEFORE page scripts run: polyfills (core-js in Next.js) replace global Promise and build
// their microtasks on queueMicrotask. If queueMicrotask used the global Promise we'd get an endless loop
// (page "does not load" even with JS on).
// Even native then() is unsafe here: core-js rewrites Promise.prototype.constructor, so then() would build
// the derived promise with the polyfill. Microtasks therefore go straight to the QuickJS job queue (G.microtask).
const NativePromise = Promise;
const micro = (f) => { G.microtask(f); };

// ------------------------------------------------------------ zdarzenia
class Event {
  constructor(type, init) {
    if (arguments.length < 1) throw new TypeError("Failed to construct 'Event': 1 argument required");
    init = init || {};
    this.type = String(type); this.bubbles = !!init.bubbles; this.cancelable = !!init.cancelable;
    this.composed = !!init.composed; this.defaultPrevented = false; this.target = null; this.currentTarget = null;
    this.eventPhase = 0; this.timeStamp = G.now(); this.isTrusted = false;
    this._stop = false; this._imm = false; this._passive = false; this._path = [];
  }
  preventDefault() { if (this.cancelable && !this._passive) this.defaultPrevented = true; }
  stopPropagation() { this._stop = true; }
  stopImmediatePropagation() { this._stop = this._imm = true; }
  composedPath() { return this._path.slice(); }
  get srcElement() { return this.target; }
  get returnValue() { return !this.defaultPrevented; }
  set returnValue(v) { if (!v) this.preventDefault(); }
  get cancelBubble() { return this._stop; }
  set cancelBubble(v) { if (v) this._stop = true; }
  initEvent(t, b, c) { this.type = String(t); this.bubbles = !!b; this.cancelable = !!c; }
}
def(Event, { NONE: 0, CAPTURING_PHASE: 1, AT_TARGET: 2, BUBBLING_PHASE: 3 });
const evClass = (name, Base, fields) => {
  const C = { [name]: class extends Base {
    constructor(type, init) { super(type, init); init = init || {}; for (const k in fields) this[k] = init[k] !== undefined ? init[k] : fields[k]; }
  } }[name];
  return C;
};
const UIEvent = evClass('UIEvent', Event, { view: null, detail: 0, which: 0 });
const mouseF = { screenX: 0, screenY: 0, clientX: 0, clientY: 0, pageX: 0, pageY: 0, offsetX: 0, offsetY: 0, ctrlKey: false,
  shiftKey: false, altKey: false, metaKey: false, button: 0, buttons: 0, relatedTarget: null, movementX: 0, movementY: 0 };
const MouseEvent = evClass('MouseEvent', UIEvent, mouseF);
Object.defineProperty(MouseEvent.prototype, 'x', { get() { return this.clientX; } });
Object.defineProperty(MouseEvent.prototype, 'y', { get() { return this.clientY; } });
MouseEvent.prototype.getModifierState = function () { return false; };
const PointerEvent = evClass('PointerEvent', MouseEvent, { pointerId: 1, width: 1, height: 1, pressure: 0, pointerType: 'mouse', isPrimary: true });
const WheelEvent = evClass('WheelEvent', MouseEvent, { deltaX: 0, deltaY: 0, deltaZ: 0, deltaMode: 0 });
const KeyboardEvent = evClass('KeyboardEvent', UIEvent, { key: '', code: '', location: 0, ctrlKey: false, shiftKey: false,
  altKey: false, metaKey: false, repeat: false, isComposing: false, charCode: 0, keyCode: 0 });
KeyboardEvent.prototype.getModifierState = function () { return false; };
const keyCodes = { Enter: 13, Escape: 27, Tab: 9, Backspace: 8, ' ': 32, ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Delete: 46 };
const FocusEvent = evClass('FocusEvent', UIEvent, { relatedTarget: null });
const InputEvent = evClass('InputEvent', UIEvent, { data: null, inputType: '', isComposing: false });
const CustomEvent = evClass('CustomEvent', Event, { detail: null });
CustomEvent.prototype.initCustomEvent = function (t, b, c, d) { this.initEvent(t, b, c); this.detail = d; };
const SubmitEvent = evClass('SubmitEvent', Event, { submitter: null });
const HashChangeEvent = evClass('HashChangeEvent', Event, { oldURL: '', newURL: '' });
const PopStateEvent = evClass('PopStateEvent', Event, { state: null });
const ErrorEvent = evClass('ErrorEvent', Event, { message: '', filename: '', lineno: 0, colno: 0, error: null });
const ProgressEvent = evClass('ProgressEvent', Event, { lengthComputable: false, loaded: 0, total: 0 });
const MessageEvent = evClass('MessageEvent', Event, { data: null, origin: '', lastEventId: '', source: null, ports: [] });
const PageTransitionEvent = evClass('PageTransitionEvent', Event, { persisted: false });
const AnimationEvent = evClass('AnimationEvent', Event, { animationName: '', elapsedTime: 0, pseudoElement: '' });
const TransitionEvent = evClass('TransitionEvent', Event, { propertyName: '', elapsedTime: 0, pseudoElement: '' });
const StorageEvent = evClass('StorageEvent', Event, { key: null, oldValue: null, newValue: null, url: '', storageArea: null });
const ClipboardEvent = evClass('ClipboardEvent', Event, { clipboardData: null });
const evCtors = { Event, UIEvent, MouseEvent, PointerEvent, WheelEvent, KeyboardEvent, FocusEvent, InputEvent, CustomEvent,
  SubmitEvent, HashChangeEvent, PopStateEvent, ErrorEvent, ProgressEvent, MessageEvent, PageTransitionEvent,
  AnimationEvent, TransitionEvent, StorageEvent, ClipboardEvent };

class EventTarget {
  addEventListener(type, cb, opt) {
    if (cb == null || (typeof cb !== 'function' && typeof cb !== 'object')) return;
    const capture = typeof opt === 'boolean' ? opt : !!(opt && opt.capture);
    const once = !!(opt && opt.once), passive = !!(opt && opt.passive), signal = opt && opt.signal;
    if (signal && signal.aborted) return;
    const t = this == null ? g : this;
    let m = t[LS];
    if (!m) { m = new Map(); Object.defineProperty(t, LS, { value: m, configurable: true }); }
    type = String(type);
    let list = m.get(type);
    if (!list) { list = []; m.set(type, list); }
    for (const l of list) if (l.cb === cb && l.capture === capture) return;
    const rec = { cb, capture, once, passive, removed: false };
    list.push(rec);
    if (signal) signal.addEventListener('abort', () => t.removeEventListener(type, cb, capture));
  }
  removeEventListener(type, cb, opt) {
    const t = this == null ? g : this;
    const capture = typeof opt === 'boolean' ? opt : !!(opt && opt.capture);
    const m = t[LS]; if (!m) return;
    const list = m.get(String(type)); if (!list) return;
    const i = list.findIndex(l => l.cb === cb && l.capture === capture);
    if (i >= 0) { list[i].removed = true; list.splice(i, 1); }
  }
  dispatchEvent(ev) {
    if (!(ev instanceof Event)) throw new TypeError("parameter 1 is not of type 'Event'");
    ev.isTrusted = false;
    return !dispatch(this == null ? g : this, ev);
  }
}

let doc = null;   // document
const parentOf = (n, ev) => {
  if (n === g) return null;
  if (n === doc) return ev.type === 'load' ? null : g;
  if (n instanceof Node) return n.parentNode;
  return null;
};
const compileHandler = (n, code) => {
  let c = n[HC];
  if (!c) { c = new Map(); Object.defineProperty(n, HC, { value: c, configurable: true }); }
  let fn = c.get(code);
  if (fn === undefined) {
    try { fn = new Function('event', code); } catch (e) { report(e); fn = null; }
    c.set(code, fn);
  }
  return fn;
};
const winAttrEvents = new Set(['load', 'unload', 'beforeunload', 'hashchange', 'popstate', 'message', 'resize', 'online', 'offline', 'pageshow', 'pagehide']);
function handlerFor(n, type) {
  const own = n['on' + type];
  if (typeof own === 'function') return own;
  if (n instanceof Element) {
    const code = n.getAttribute('on' + type);
    if (code != null) return compileHandler(n, code);
  } else if (n === g && winAttrEvents.has(type) && doc) {
    const b = doc.body;
    const code = b && b.getAttribute('on' + type);
    if (code != null) return compileHandler(b, code);
  }
  return null;
}
function invoke(n, ev, phase) {
  ev.currentTarget = n;
  ev.eventPhase = phase;
  if (phase !== 1) {
    const h = handlerFor(n, ev.type);
    if (h) {
      const prevEv = g.event; g.event = ev;
      try { const r = h.call(n, ev); if (r === false) ev.preventDefault(); } catch (e) { report(e); }
      g.event = prevEv;
      if (ev._imm) return;
    }
  }
  const m = n[LS]; if (!m) return;
  const list = m.get(ev.type); if (!list || !list.length) return;
  for (const l of list.slice()) {
    if (l.removed) continue;
    if (phase === 1 && !l.capture) continue;
    if (phase === 3 && l.capture) continue;
    if (l.once) n.removeEventListener(ev.type, l.cb, l.capture);
    ev._passive = l.passive;
    const prevEv = g.event; g.event = ev;
    try {
      if (typeof l.cb === 'function') l.cb.call(n, ev);
      else if (l.cb && typeof l.cb.handleEvent === 'function') l.cb.handleEvent(ev);
    } catch (e) { report(e); }
    g.event = prevEv;
    ev._passive = false;
    if (ev._imm) break;
  }
}
function dispatch(t, ev) {
  ev.target = t; ev._stop = ev._imm = false;
  const path = [];
  for (let n = t; n; n = parentOf(n, ev)) path.push(n);
  ev._path = path;
  for (let i = path.length - 1; i > 0 && !ev._stop; i--) invoke(path[i], ev, 1);
  if (!ev._stop) invoke(t, ev, 2);
  if (ev.bubbles) for (let i = 1; i < path.length && !ev._stop; i++) invoke(path[i], ev, 3);
  ev.eventPhase = 0; ev.currentTarget = null;
  return ev.defaultPrevented;
}
const fire = (t, type, C, init) => dispatch(t, new (C || Event)(type, init || {}));
const fireTrusted = (t, type, C, init) => { const ev = new (C || Event)(type, init || {}); ev.isTrusted = true; return dispatch(t, ev); };

// ------------------------------------------------------------ węzły
class Node extends EventTarget { constructor() { super(); illegal(); } }
G.installNode(Node.prototype);
const NT = { ELEMENT_NODE: 1, ATTRIBUTE_NODE: 2, TEXT_NODE: 3, CDATA_SECTION_NODE: 4, PROCESSING_INSTRUCTION_NODE: 7,
  COMMENT_NODE: 8, DOCUMENT_NODE: 9, DOCUMENT_TYPE_NODE: 10, DOCUMENT_FRAGMENT_NODE: 11,
  DOCUMENT_POSITION_DISCONNECTED: 1, DOCUMENT_POSITION_PRECEDING: 2, DOCUMENT_POSITION_FOLLOWING: 4,
  DOCUMENT_POSITION_CONTAINS: 8, DOCUMENT_POSITION_CONTAINED_BY: 16, DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC: 32 };
def(Node, NT); def(Node.prototype, NT);
const NLP = Object.create(Array.prototype);
NLP.item = function (i) { const v = this[i]; return v === undefined ? null : v; };
NLP.namedItem = function (n) { return this.find(e => e && (e.id === n || (e.getAttribute && e.getAttribute('name') === n))) || null; };
NLP.getNamedItem = function (n) { return this.find(a => a.name === n) || null; };
function NodeList() { illegal(); }
NodeList.prototype = NLP; NLP.constructor = NodeList;
Object.defineProperty(NodeList, Symbol.species, { get() { return Array; } });
G.setProto('#nodelist', NLP);
const nl = (a) => Object.setPrototypeOf(a, NLP);
const toNode = (x) => x instanceof Node ? x : G.createText(String(x));
def(Node.prototype, {
  isSameNode(o) { return this === o; },
  get baseURI() { return G.baseUrl(); },
  append(...ns) { for (const x of ns) this.appendChild(toNode(x)); },
  prepend(...ns) { const f = this.firstChild; for (const x of ns) this.insertBefore(toNode(x), f && f.parentNode === this ? f : null); },
  before(...ns) { const p = this.parentNode; if (!p) return; for (const x of ns) p.insertBefore(toNode(x), this); },
  after(...ns) {
    const p = this.parentNode; if (!p) return;
    let ref = this.nextSibling;
    while (ref && ns.includes(ref)) ref = ref.nextSibling;
    for (const x of ns) p.insertBefore(toNode(x), ref);
  },
  remove() { const p = this.parentNode; if (p) p.removeChild(this); },
  replaceWith(...ns) {
    const p = this.parentNode; if (!p) return;
    let ref = this.nextSibling;
    while (ref && ns.includes(ref)) ref = ref.nextSibling;
    p.removeChild(this);
    for (const x of ns) p.insertBefore(toNode(x), ref);
  },
  replaceChildren(...ns) { while (this.firstChild) this.removeChild(this.firstChild); this.append(...ns); },
  lookupNamespaceURI() { return null; },
  get namespaceURI() { return this.nodeType === 1 ? 'http://www.w3.org/1999/xhtml' : null; },
  get prefix() { return null; },
});
class CharacterData extends Node {}
def(CharacterData.prototype, {
  appendData(s) { this.data += s; },
  substringData(o, c) { return this.data.substr(o, c); },
  insertData(o, s) { const d = this.data; this.data = d.slice(0, o) + s + d.slice(o); },
  deleteData(o, c) { const d = this.data; this.data = d.slice(0, o) + d.slice(o + c); },
  replaceData(o, c, s) { const d = this.data; this.data = d.slice(0, o) + s + d.slice(o + c); },
});
class Text extends CharacterData {
  constructor(s) { return G.createText(s === undefined ? '' : String(s)); }
  get wholeText() { return this.data; }
  splitText(o) { const d = this.data; const t = G.createText(d.slice(o)); this.data = d.slice(0, o); if (this.parentNode) this.parentNode.insertBefore(t, this.nextSibling); return t; }
}
class Comment extends CharacterData { constructor(s) { return G.createComment(s === undefined ? '' : String(s)); } }
class DocumentFragment extends Node { constructor() { return G.createFragment(); } }
class DocumentType extends Node { constructor() { illegal(); } }
class Element extends Node {}
// Custom elements: the HTMLElement constructor either returns the element being upgraded, or creates a new
// element for `new MyElement()` / document.createElement('my-element').
let ceUpgrading = null;
const CE_DONE = Symbol('czoCeDone'), CE_CONN = Symbol('czoCeConn');
class HTMLElement extends Element {
  constructor() {
    if (ceUpgrading) { const el = ceUpgrading; ceUpgrading = null; Object.setPrototypeOf(el, new.target.prototype); return el; }
    const name = customElements.getName(new.target);
    if (!name) illegal();
    const el = G.createElement(name);
    Object.setPrototypeOf(el, new.target.prototype);
    el[CE_DONE] = true;
    return el;
  }
}
class SVGElement extends Element {}
G.setProto('#text', Text.prototype);
G.setProto('#comment', Comment.prototype);
G.setProto('#fragment', DocumentFragment.prototype);
G.setProto('*', HTMLElement.prototype);

// --- odbicia atrybutów
const reflect = (proto, list, kind) => {
  for (const p of list) {
    const [prop, attr] = Array.isArray(p) ? p : [p, p.toLowerCase()];
    let d;
    if (kind === 'bool') d = { get() { return this.hasAttribute(attr); }, set(v) { if (v) this.setAttribute(attr, ''); else this.removeAttribute(attr); } };
    else if (kind === 'url') d = { get() { const v = this.getAttribute(attr); return v == null ? '' : (G.resolve(v.trim()) || v); }, set(v) { this.setAttribute(attr, v); } };
    else if (kind === 'int') d = { get() { const v = parseInt(this.getAttribute(attr), 10); return isNaN(v) ? 0 : v; }, set(v) { this.setAttribute(attr, String(parseInt(v, 10) || 0)); } };
    else d = { get() { const v = this.getAttribute(attr); return v == null ? '' : v; }, set(v) { this.setAttribute(attr, v); } };
    Object.defineProperty(proto, prop, Object.assign(d, { configurable: true, enumerable: true }));
  }
};

// --- classList / dataset / style
const badToken = (t) => {
  if (t === '') throw new DOMException('The token provided must not be empty.', 'SyntaxError');
  if (/[ \t\n\f\r]/.test(t)) throw new DOMException('The token contains HTML space characters.', 'InvalidCharacterError');
};
class DOMTokenList {
  constructor(el, a) { this._el = el; this._a = a; }
  _get() { const v = this._el.getAttribute(this._a); return v ? [...new Set(v.split(/[ \t\n\f\r]+/).filter(Boolean))] : []; }
  _set(l) { this._el.setAttribute(this._a, l.join(' ')); }
  get length() { return this._get().length; }
  item(i) { const v = this._get()[i]; return v === undefined ? null : v; }
  contains(t) { return this._get().includes(String(t)); }
  add(...ts) { const l = this._get(); let ch = false; for (let t of ts) { t = String(t); badToken(t); if (!l.includes(t)) { l.push(t); ch = true; } } if (ch) this._set(l); }
  remove(...ts) { const l = this._get(); const r = l.filter(x => !ts.includes(x)); for (const t of ts) badToken(String(t)); if (r.length !== l.length) this._set(r); }
  toggle(t, force) {
    t = String(t); badToken(t);
    const l = this._get(), i = l.indexOf(t);
    if (i >= 0 && force !== true) { l.splice(i, 1); this._set(l); return false; }
    if (i < 0 && force !== false) { l.push(t); this._set(l); return true; }
    return i >= 0;
  }
  replace(a, b) { const l = this._get(), i = l.indexOf(String(a)); if (i < 0) return false; l[i] = String(b); this._set([...new Set(l)]); return true; }
  supports() { return true; }
  get value() { return this._el.getAttribute(this._a) || ''; }
  set value(v) { this._el.setAttribute(this._a, v); }
  toString() { return this.value; }
  forEach(cb, t) { this._get().forEach((v, i) => cb.call(t, v, i, this)); }
  keys() { return this._get().keys(); }
  values() { return this._get().values(); }
  entries() { return this._get().entries(); }
  [Symbol.iterator]() { return this._get()[Symbol.iterator](); }
}
const camel = (s) => s.replace(/-([a-z])/g, (_, c) => c.toUpperCase());
const kebab = (p) => {
  if (p.startsWith('--')) return p;
  if (p === 'cssFloat') return 'float';
  return p.replace(/^(webkit|moz|ms|o)(?=[A-Z])/, '-$1').replace(/[A-Z]/g, c => '-' + c.toLowerCase());
};
const parseDecls = (s) => {
  const out = []; if (!s) return out;
  let depth = 0, q = '', start = 0;
  const push = (part) => {
    const i = part.indexOf(':'); if (i <= 0) return;
    let name = part.slice(0, i).trim(), val = part.slice(i + 1).trim(), imp = false;
    if (!name.startsWith('--')) name = name.toLowerCase();
    const m = /!\s*important\s*$/i.exec(val);
    if (m) { imp = true; val = val.slice(0, m.index).trim(); }
    const j = out.findIndex(d => d[0] === name);
    if (j >= 0) out.splice(j, 1);
    out.push([name, val, imp]);
  };
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (q) { if (c === q) q = ''; else if (c === '\\') i++; continue; }
    if (c === '"' || c === "'") q = c;
    else if (c === '(') depth++;
    else if (c === ')') depth--;
    else if (c === ';' && depth <= 0) { push(s.slice(start, i)); start = i + 1; }
  }
  push(s.slice(start));
  return out;
};
const serDecls = (l) => l.map(d => d[0] + ': ' + d[1] + (d[2] ? ' !important' : '') + ';').join(' ');
class CSSStyleDeclaration {
  constructor(el) { this._el = el; }
  _l() { return parseDecls(this._el ? this._el.getAttribute('style') : ''); }
  get cssText() { return serDecls(this._l()); }
  set cssText(v) { this._el.setAttribute('style', serDecls(parseDecls(String(v)))); }
  get length() { return this._l().length; }
  item(i) { const d = this._l()[i]; return d ? d[0] : ''; }
  getPropertyValue(p) { p = String(p); if (!p.startsWith('--')) p = p.toLowerCase(); const d = this._l().find(d => d[0] === p); return d ? d[1] : ''; }
  getPropertyPriority(p) { const d = this._l().find(d => d[0] === String(p).toLowerCase()); return d && d[2] ? 'important' : ''; }
  setProperty(p, v, prio) {
    p = String(p); if (!p.startsWith('--')) p = p.toLowerCase();
    v = v == null ? '' : String(v).trim();
    const l = this._l(), i = l.findIndex(d => d[0] === p);
    if (v === '') { if (i < 0) return; l.splice(i, 1); }
    else if (i >= 0) { l[i][1] = v; l[i][2] = prio === 'important'; }
    else l.push([p, v, prio === 'important']);
    this._el.setAttribute('style', serDecls(l));
  }
  removeProperty(p) { const old = this.getPropertyValue(p); this.setProperty(p, ''); return old; }
  get parentRule() { return null; }
}
const styleProxy = (el) => new Proxy(new CSSStyleDeclaration(el), {
  get(t, k) {
    if (typeof k === 'symbol' || k in t) { const v = Reflect.get(t, k, t); return typeof v === 'function' ? v.bind(t) : v; }
    if (/^\d+$/.test(k)) return t.item(+k);
    return t.getPropertyValue(kebab(k));
  },
  set(t, k, v) {
    if (typeof k === 'symbol' || k === 'cssText' || k.startsWith('_')) { Reflect.set(t, k, v, t); return true; }
    t.setProperty(kebab(k), v);
    return true;
  },
  has(t, k) { return typeof k === 'string' || k in t; },
});
const datasetProxy = (el) => new Proxy({}, {
  get(t, k) { if (typeof k !== 'string') return undefined; const v = el.getAttribute('data-' + kebab(k)); return v == null ? undefined : v; },
  set(t, k, v) { el.setAttribute('data-' + kebab(String(k)), String(v)); return true; },
  deleteProperty(t, k) { el.removeAttribute('data-' + kebab(String(k))); return true; },
  has(t, k) { return typeof k === 'string' && el.hasAttribute('data-' + kebab(k)); },
  ownKeys() { return el.getAttributeNames().filter(n => n.startsWith('data-')).map(n => camel(n.slice(5))); },
  getOwnPropertyDescriptor(t, k) {
    const v = typeof k === 'string' ? el.getAttribute('data-' + kebab(k)) : null;
    return v == null ? undefined : { value: v, writable: true, enumerable: true, configurable: true };
  },
});

class DOMRect {
  constructor(x, y, w, h) { this.x = +x || 0; this.y = +y || 0; this.width = +w || 0; this.height = +h || 0; }
  get top() { return Math.min(this.y, this.y + this.height); }
  get left() { return Math.min(this.x, this.x + this.width); }
  get right() { return Math.max(this.x, this.x + this.width); }
  get bottom() { return Math.max(this.y, this.y + this.height); }
  toJSON() { return { x: this.x, y: this.y, width: this.width, height: this.height, top: this.top, left: this.left, right: this.right, bottom: this.bottom }; }
  static fromRect(o) { o = o || {}; return new DOMRect(o.x, o.y, o.width, o.height); }
}
const vp = () => G.viewport();
let active = null, pendingChange = null;
const isRoot = (el) => el === doc.documentElement || el === doc.body;
const focusEl = (el) => {
  if (active === el) return;
  const old = active; active = el;
  if (old && old.isConnected) { fireTrusted(old, 'blur', FocusEvent, { relatedTarget: el }); fireTrusted(old, 'focusout', FocusEvent, { bubbles: true, relatedTarget: el }); }
  if (el) { fireTrusted(el, 'focus', FocusEvent, { relatedTarget: old }); fireTrusted(el, 'focusin', FocusEvent, { bubbles: true, relatedTarget: old }); }
};
const flushChange = (except) => {
  const p = pendingChange;
  if (p && p !== except) { pendingChange = null; fireTrusted(p, 'change', Event, { bubbles: true }); }
};
const runJsUrl = (h) => {
  let code = String(h).replace(/^\s*javascript:/i, '');
  try { code = decodeURIComponent(code); } catch (e) {}
  try { (0, eval)(code); } catch (e) { report(e); }
};
const activation = (el) => {
  const a = el.closest('a[href],area[href]');
  if (a) {
    const h = a.getAttribute('href');
    if (/^\s*javascript:/i.test(h)) { runJsUrl(h); return; }
    const t = (a.getAttribute('target') || '').toLowerCase();
    if (t === '_blank') { G.open(a.href); return; }
    navigateTo(a.href, false);
    return;
  }
  const btn = el.closest('button,input');
  if (btn && !btn.disabled) {
    const ty = btn.type;
    if ((btn.tagName === 'BUTTON' && ty === 'submit') || (btn.tagName === 'INPUT' && (ty === 'submit' || ty === 'image'))) {
      const f = btn.form; if (f) f.requestSubmit(btn);
    } else if (ty === 'reset' && btn.form) btn.form.reset();
  }
  const lab = el.closest('label');
  if (lab && lab !== el) { const c = lab.control; if (c && c !== el) c.click(); }
};
def(Element.prototype, {
  get id() { return this.getAttribute('id') || ''; }, set id(v) { this.setAttribute('id', v); },
  get className() { return this.getAttribute('class') || ''; }, set className(v) { this.setAttribute('class', v); },
  get classList() { return this[CL] || (Object.defineProperty(this, CL, { value: new DOMTokenList(this, 'class') }), this[CL]); },
  set classList(v) { this.setAttribute('class', v); },
  get slot() { return this.getAttribute('slot') || ''; },
  get shadowRoot() { return null; },
  attachShadow(o) { const f = G.createElement('div'); f.setAttribute('data-gm-shadow', (o && o.mode) || 'open'); this.appendChild(f); f.host = this; f.mode = (o && o.mode) || 'open'; return f; },
  toggleAttribute(n, force) {
    const has = this.hasAttribute(n);
    if (has && force !== true) { this.removeAttribute(n); return false; }
    if (!has && force !== false) { this.setAttribute(n, ''); return true; }
    return has;
  },
  getAttributeNS(ns, n) { return this.getAttribute(n); },
  setAttributeNS(ns, n, v) { this.setAttribute(String(n).replace(/^.*:/, ''), v); },
  removeAttributeNS(ns, n) { this.removeAttribute(n); },
  hasAttributeNS(ns, n) { return this.hasAttribute(n); },
  getAttributeNode(n) { const v = this.getAttribute(n); return v == null ? null : { name: n, value: v }; },
  insertAdjacentElement(pos, el) {
    switch (String(pos).toLowerCase()) {
      case 'beforebegin': if (!this.parentNode) return null; this.parentNode.insertBefore(el, this); break;
      case 'afterbegin': this.insertBefore(el, this.firstChild); break;
      case 'beforeend': this.appendChild(el); break;
      case 'afterend': if (!this.parentNode) return null; this.parentNode.insertBefore(el, this.nextSibling); break;
      default: throw new DOMException('Invalid position', 'SyntaxError');
    }
    return el;
  },
  insertAdjacentText(pos, s) { this.insertAdjacentElement(pos, G.createText(String(s))); },
  get innerText() { return this.textContent; }, set innerText(v) { this.textContent = v; },
  get outerText() { return this.textContent; },
  webkitMatchesSelector(s) { return this.matches(s); },
  msMatchesSelector(s) { return this.matches(s); },
  getBoundingClientRect() { const r = this.__rect(); if (!r) return new DOMRect(0, 0, 0, 0); return new DOMRect(r[0], r[1] - vp()[2], r[2], r[3]); },
  getClientRects() { const r = this.__rect(); return r ? [this.getBoundingClientRect()] : []; },
  get offsetWidth() { const r = this.__rect(); return r ? Math.round(r[2]) : 0; },
  get offsetHeight() { const r = this.__rect(); return r ? Math.round(r[3]) : 0; },
  get offsetTop() { const r = this.__rect(); return r ? Math.round(r[1]) : 0; },
  get offsetLeft() { const r = this.__rect(); return r ? Math.round(r[0]) : 0; },
  get offsetParent() { return this.__rect() ? doc.body : null; },
  get clientWidth() { if (this === doc.documentElement) return vp()[0]; const r = this.__rect(); return r ? Math.round(r[2]) : 0; },
  get clientHeight() { if (this === doc.documentElement) return vp()[1]; const r = this.__rect(); return r ? Math.round(r[3]) : 0; },
  get clientTop() { return 0; }, get clientLeft() { return 0; },
  get scrollWidth() { return this.clientWidth; },
  get scrollHeight() { if (isRoot(this)) { const r = doc.documentElement.__rect(); return r ? Math.round(r[3]) : vp()[1]; } return this.clientHeight; },
  get scrollTop() { return isRoot(this) ? vp()[2] : 0; }, set scrollTop(v) { if (isRoot(this)) G.scrollTo(+v || 0); },
  get scrollLeft() { return 0; }, set scrollLeft(v) {},
  scrollIntoView() { const r = this.__rect(); if (r) G.scrollTo(r[1]); },
  scrollIntoViewIfNeeded() { this.scrollIntoView(); },
  scroll(x, y) { if (isRoot(this)) g.scrollTo(x, y); }, scrollTo(x, y) { if (isRoot(this)) g.scrollTo(x, y); }, scrollBy() {},
  focus() { if (this.isConnected) focusEl(this); },
  blur() { if (active === this) focusEl(null); },
  click() {
    if (this.disabled) return;
    const isCheck = this.tagName === 'INPUT' && (this.type === 'checkbox' || this.type === 'radio');
    const old = isCheck ? this.checked : false;
    if (isCheck) this.checked = this.type === 'radio' ? true : !old;
    const prevented = fire(this, 'click', MouseEvent, { bubbles: true, cancelable: true, composed: true, detail: 1, view: g });
    if (prevented) { if (isCheck) this.checked = old; return; }
    if (isCheck) { if (old !== this.checked) { fire(this, 'input', Event, { bubbles: true }); fire(this, 'change', Event, { bubbles: true }); } return; }
    activation(this);
  },
  animate(keyframes, options) { return czoAnimate(this, keyframes, options); },
  getAnimations() { return []; },
  requestFullscreen() { return Promise.reject(new DOMException('Fullscreen niedostępny', 'NotAllowedError')); },
  requestPointerLock() {}, setPointerCapture() {}, releasePointerCapture() {}, hasPointerCapture() { return false; },
  get isContentEditable() { return false; },
});
reflect(Element.prototype, ['title', 'lang', 'dir', 'accessKey', 'role', 'nonce', 'autocapitalize', 'enterKeyHint', 'inputMode']);
reflect(Element.prototype, ['hidden', 'inert', 'autofocus', 'translate'], 'bool');
def(HTMLElement.prototype, {
  get style() { return this[ST] || (Object.defineProperty(this, ST, { value: styleProxy(this) }), this[ST]); },
  set style(v) { this.setAttribute('style', v); },
  get dataset() { return this[DS] || (Object.defineProperty(this, DS, { value: datasetProxy(this) }), this[DS]); },
  get tabIndex() { const v = parseInt(this.getAttribute('tabindex'), 10); if (!isNaN(v)) return v; return /^(A|BUTTON|INPUT|SELECT|TEXTAREA|IFRAME)$/.test(this.tagName) ? 0 : -1; },
  set tabIndex(v) { this.setAttribute('tabindex', String(parseInt(v, 10) || 0)); },
  get contentEditable() { return this.getAttribute('contenteditable') || 'inherit'; }, set contentEditable(v) {},
  get draggable() { return this.getAttribute('draggable') === 'true'; }, set draggable(v) { this.setAttribute('draggable', v ? 'true' : 'false'); },
  get spellcheck() { return this.getAttribute('spellcheck') !== 'false'; }, set spellcheck(v) { this.setAttribute('spellcheck', v ? 'true' : 'false'); },
  get offsetParent() { return this.__rect() ? doc.body : null; },
  showPopover() {}, hidePopover() {}, togglePopover() { return false; },
});
def(SVGElement.prototype, {
  get style() { return this[ST] || (Object.defineProperty(this, ST, { value: styleProxy(this) }), this[ST]); },
  get dataset() { return this[DS] || (Object.defineProperty(this, DS, { value: datasetProxy(this) }), this[DS]); },
  get className() { return { baseVal: this.getAttribute('class') || '', animVal: this.getAttribute('class') || '' }; },
  set className(v) { this.setAttribute('class', v); },
  get ownerSVGElement() { return this.closest('svg'); },
  getBBox() { const r = this.__rect(); return new DOMRect(0, 0, r ? r[2] : 0, r ? r[3] : 0); },
  getTotalLength() { return 0; },
});
const svgTags = ['svg', 'g', 'path', 'circle', 'rect', 'line', 'polyline', 'polygon', 'ellipse', 'text', 'tspan', 'use',
  'defs', 'symbol', 'clippath', 'mask', 'lineargradient', 'radialgradient', 'stop', 'pattern', 'image', 'foreignobject', 'filter', 'marker', 'title', 'desc'];

// --- klasy elementów HTML (instanceof)
const elementClasses = {};
const mk = (name, tags, Base) => {
  const C = { [name]: class extends (Base || HTMLElement) {} }[name];
  elementClasses[name] = C;
  for (const t of tags) G.setProto(t, C.prototype);
  return C;
};
for (const t of svgTags) if (t !== 'title' && t !== 'image') G.setProto(t, SVGElement.prototype);
const simple = { HTMLDivElement: ['div'], HTMLSpanElement: ['span'], HTMLParagraphElement: ['p'], HTMLHeadingElement: ['h1', 'h2', 'h3', 'h4', 'h5', 'h6'],
  HTMLUListElement: ['ul'], HTMLOListElement: ['ol'], HTMLLIElement: ['li'], HTMLTableElement: ['table'], HTMLTableRowElement: ['tr'],
  HTMLTableCellElement: ['td', 'th'], HTMLTableSectionElement: ['tbody', 'thead', 'tfoot'], HTMLBodyElement: ['body'], HTMLHeadElement: ['head'],
  HTMLHtmlElement: ['html'], HTMLBRElement: ['br'], HTMLHRElement: ['hr'], HTMLPreElement: ['pre'], HTMLQuoteElement: ['blockquote', 'q'],
  HTMLMetaElement: ['meta'], HTMLTitleElement: ['title'], HTMLStyleElement: ['style'], HTMLBaseElement: ['base'], HTMLDListElement: ['dl'],
  HTMLFieldSetElement: ['fieldset'], HTMLLegendElement: ['legend'], HTMLOptGroupElement: ['optgroup'], HTMLDataListElement: ['datalist'],
  HTMLPictureElement: ['picture'], HTMLSourceElement: ['source'], HTMLTrackElement: ['track'], HTMLMapElement: ['map'], HTMLModElement: ['ins', 'del'],
  HTMLTimeElement: ['time'], HTMLDataElement: ['data'], HTMLOutputElement: ['output'], HTMLProgressElement: ['progress'], HTMLMeterElement: ['meter'],
  HTMLEmbedElement: ['embed'], HTMLObjectElement: ['object'], HTMLParamElement: ['param'], HTMLSlotElement: ['slot'], HTMLMenuElement: ['menu'],
  HTMLTableCaptionElement: ['caption'], HTMLTableColElement: ['col', 'colgroup'], HTMLUnknownElement: [] };
for (const n of Object.keys(simple)) mk(n, simple[n]);
reflect(elementClasses.HTMLMetaElement.prototype, ['name', 'content', ['httpEquiv', 'http-equiv'], 'charset']);
reflect(elementClasses.HTMLTableCellElement.prototype, ['colSpan', 'rowSpan'].map(p => [p, p.toLowerCase()]), 'int');
// Minimal CSSOM: <style>.sheet with cssRules/insertRule/deleteRule (CSS-in-JS: styled-components, emotion).
// Rules are mirrored into the element's text, so the CZO style engine applies them on the next restyle.
class CSSRule { constructor(text, sheet) { this.cssText = text; this.parentStyleSheet = sheet; this.type = /^\s*@media/i.test(text) ? 4 : 1; }
  get selectorText() { const i = this.cssText.indexOf('{'); return i < 0 ? '' : this.cssText.slice(0, i).trim(); } }
class CSSRuleList extends Array { item(i) { return this[i] || null; } }
const SHEET = Symbol('czoSheet');
class CSSStyleSheet {
  constructor(owner) { this.ownerNode = owner || null; this[SHEET] = null; this.disabled = false; this.type = 'text/css'; this.href = null; this.title = null; }
  get media() { const m = this.ownerNode ? (this.ownerNode.getAttribute('media') || '') : ''; return { mediaText: m, length: m ? 1 : 0, item(i) { return i === 0 && m ? m : null; }, toString() { return m; } }; }
  get cssRules() {
    // the rule list follows the element's current text (pages also append CSS as text nodes, e.g. styled-components)
    const txt = this.ownerNode ? this.ownerNode.textContent : (this._text || '');
    if (!this[SHEET] || (this.ownerNode && this.ownerNode.tagName === 'STYLE' && this._snap !== txt)) {
      const l = new CSSRuleList(); this[SHEET] = l; this._snap = txt;
      let depth = 0, start = 0;
      for (let i = 0; i < txt.length; i++) {
        const ch = txt[i];
        if (ch === '{') depth++;
        else if (ch === '}') { if (--depth === 0) { const r = txt.slice(start, i + 1).trim(); if (r) l.push(new CSSRule(r, this)); start = i + 1; } if (depth < 0) depth = 0; }
      }
    }
    return this[SHEET];
  }
  get rules() { return this.cssRules; }
  _sync() { const t = this.cssRules.map(r => r.cssText).join('\n'); this._snap = t; if (this.ownerNode) G.setStyleText(this.ownerNode, t); else { this._text = t; for (const n of this._adopted || []) G.setStyleText(n, t); } }
  insertRule(rule, index) {
    const l = this.cssRules; rule = String(rule);
    if (index === undefined) index = 0;
    index = index >>> 0;
    if (index > l.length) throw new DOMException('Index out of range', 'IndexSizeError');
    if (rule.indexOf('{') < 0 && !/^\s*@(import|charset|namespace)/i.test(rule)) throw new DOMException('Failed to parse the rule', 'SyntaxError');
    l.splice(index, 0, new CSSRule(rule, this)); this._sync(); return index;
  }
  deleteRule(index) { const l = this.cssRules; index = index >>> 0; if (index >= l.length) throw new DOMException('Index out of range', 'IndexSizeError'); l.splice(index, 1); this._sync(); }
  addRule(sel, style, index) { return this.insertRule(sel + '{' + style + '}', index === undefined ? this.cssRules.length : index); }
  removeRule(i) { this.deleteRule(i === undefined ? 0 : i); }
  replaceSync(t) { this[SHEET] = null; t = String(t); if (this.ownerNode) G.setStyleText(this.ownerNode, t); else { this._text = t; for (const n of this._adopted || []) G.setStyleText(n, t); } }
  replace(t) { this.replaceSync(t); return NativePromise.resolve(this); }
}
// adoptedStyleSheets (constructable stylesheets): each adopted sheet is mirrored into a hidden <style> in <head>,
// so the CZO style engine applies it like any other stylesheet.
const ADOPT = Symbol('czoAdopted');
const adoptedDesc = {
  get() { return this[ADOPT] ? this[ADOPT].list.slice() : []; },
  set(v) {
    const list = Array.from(v || []);
    const st = this[ADOPT] || (this[ADOPT] = { list: [], nodes: [] });
    for (const n of st.nodes) { try { n.remove(); } catch (_) {} }
    for (const sh of st.list) if (sh._adopted) sh._adopted = sh._adopted.filter(n => !st.nodes.includes(n));
    st.list = list; st.nodes = [];
    const doc = this.nodeType === 9 ? this : this.ownerDocument;
    const host = this.nodeType === 9 ? (this.head || this.documentElement) : this;
    if (!doc || !host) return;
    for (const sh of list) {
      if (!(sh instanceof CSSStyleSheet)) throw new TypeError('adoptedStyleSheets: not a CSSStyleSheet');
      const n = doc.createElement('style');
      n.setAttribute('data-czo-adopted', '');
      G.setStyleText(n, sh.ownerNode ? sh.ownerNode.textContent : (sh._text || ''));
      host.appendChild(n);
      (sh._adopted || (sh._adopted = [])).push(n);
      st.nodes.push(n);
    }
  },
  configurable: true
};// <link rel=stylesheet>.sheet: rules of cross-origin sheets are not readable (SecurityError, as in browsers);
// same-origin sheets expose an empty, writable rule list (inserted rules are kept on the object only).
function czoLinkSheet(el) {
  if (!el.isConnected || !/(^|\s)stylesheet(\s|$)/i.test(el.getAttribute('rel') || '')) return null;
  if (el[SHEET]) return el[SHEET];
  const sh = new CSSStyleSheet(null);
  sh.href = el.href || el.getAttribute('href');
  try { Object.defineProperty(sh, 'ownerNode', { value: el, writable: true }); } catch (_) { sh.ownerNode = el; }
  let cross = false;
  try { cross = new URL(sh.href, location.href).origin !== location.origin; } catch (_) {}
  if (cross) Object.defineProperty(sh, 'cssRules', { get() { throw new DOMException('Cannot access rules', 'SecurityError'); } });
  else { sh[SHEET] = new CSSRuleList(); sh._sync = function () {}; }
  el[SHEET] = sh;
  return sh;
}Object.defineProperty(elementClasses.HTMLStyleElement.prototype, 'sheet', { get() {
  if (!this.isConnected) return null;
  if (!this[SHEET]) this[SHEET] = new CSSStyleSheet(this);
  return this[SHEET];
} });
Object.defineProperty(elementClasses.HTMLTitleElement.prototype, 'text', { get() { return this.textContent; }, set(v) { this.textContent = v; } });
const HTMLAnchorElement = mk('HTMLAnchorElement', ['a']);
const HTMLAreaElement = mk('HTMLAreaElement', ['area']);
for (const C of [HTMLAnchorElement, HTMLAreaElement]) {
  reflect(C.prototype, ['href'], 'url');
  reflect(C.prototype, ['target', 'rel', 'download', 'hreflang', 'type', 'ping', ['referrerPolicy', 'referrerpolicy']]);
  for (const p of ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin', 'username', 'password']) {
    Object.defineProperty(C.prototype, p, {
      get() { try { return new URL(this.href)[p]; } catch (e) { return ''; } },
      set(v) { try { const u = new URL(this.href); u[p] = v; this.href = u.href; } catch (e) {} }, configurable: true });
  }
  def(C.prototype, { get text() { return this.textContent; }, set text(v) { this.textContent = v; }, toString() { return this.href; },
    get relList() { return new DOMTokenList(this, 'rel'); } });
}
const HTMLImageElement = mk('HTMLImageElement', ['img']);
reflect(HTMLImageElement.prototype, ['src'], 'url');
reflect(HTMLImageElement.prototype, ['alt', 'srcset', 'sizes', 'loading', 'decoding', ['crossOrigin', 'crossorigin'], ['useMap', 'usemap'], ['referrerPolicy', 'referrerpolicy'], ['fetchPriority', 'fetchpriority']]);
reflect(HTMLImageElement.prototype, [['isMap', 'ismap']], 'bool');
def(HTMLImageElement.prototype, {
  get width() { const v = parseInt(this.getAttribute('width'), 10); return isNaN(v) ? this.offsetWidth : v; }, set width(v) { this.setAttribute('width', String(v)); },
  get height() { const v = parseInt(this.getAttribute('height'), 10); return isNaN(v) ? this.offsetHeight : v; }, set height(v) { this.setAttribute('height', String(v)); },
  get naturalWidth() { const s = this.currentSrc; if (!s) return 0; const r = G.imgInfo(s); return r[0] === 1 ? r[1] : 0; },
  get naturalHeight() { const s = this.currentSrc; if (!s) return 0; const r = G.imgInfo(s); return r[0] === 1 ? r[2] : 0; },
  // complete: no src = true; otherwise only when decoded or failed (pages treat complete && naturalWidth==0 as a broken image)
  get complete() { const s = this.currentSrc; if (!s) return true; return G.imgInfo(s)[0] !== 0; },
  get currentSrc() { return this.src; }, decode() { return Promise.resolve(); },
});
const HTMLScriptElement = mk('HTMLScriptElement', ['script']);
reflect(HTMLScriptElement.prototype, ['src'], 'url');
reflect(HTMLScriptElement.prototype, ['type', 'charset', ['crossOrigin', 'crossorigin'], 'integrity', ['referrerPolicy', 'referrerpolicy'], 'event', ['htmlFor', 'for']]);
reflect(HTMLScriptElement.prototype, ['defer', ['noModule', 'nomodule']], 'bool');
def(HTMLScriptElement.prototype, {
  get async() { return this.hasAttribute('async') || !this.isConnected; }, set async(v) { if (v) this.setAttribute('async', ''); else this.removeAttribute('async'); },
  get text() { return this.textContent; }, set text(v) { this.textContent = v; },
});
HTMLScriptElement.supports = (t) => t === 'classic' || t === 'module';
const HTMLLinkElement = mk('HTMLLinkElement', ['link']);
reflect(HTMLLinkElement.prototype, ['href'], 'url');
reflect(HTMLLinkElement.prototype, ['rel', 'as', 'type', 'media', 'hreflang', ['crossOrigin', 'crossorigin'], 'integrity', 'sizes', ['referrerPolicy', 'referrerpolicy']]);
reflect(HTMLLinkElement.prototype, ['disabled'], 'bool');
def(HTMLLinkElement.prototype, { get relList() { return new DOMTokenList(this, 'rel'); }, get sheet() { return czoLinkSheet(this); } });
const HTMLIFrameElement = mk('HTMLIFrameElement', ['iframe']);
reflect(HTMLIFrameElement.prototype, ['src'], 'url');
reflect(HTMLIFrameElement.prototype, ['name', 'width', 'height', 'srcdoc', 'allow', 'loading', ['referrerPolicy', 'referrerpolicy']]);
def(HTMLIFrameElement.prototype, { get contentWindow() { return null; }, get contentDocument() { return null; }, get sandbox() { return new DOMTokenList(this, 'sandbox'); } });
const HTMLFrameElement = mk('HTMLFrameElement', ['frame']);
const HTMLCanvasElement = mk('HTMLCanvasElement', ['canvas']);
def(HTMLCanvasElement.prototype, {
  getContext() { return null; },   // brak canvas (także ochrona przed fingerprintingiem)
  toDataURL() { return 'data:,'; }, toBlob(cb) { if (cb) setTimeout(() => cb(null), 0); },
  get width() { return parseInt(this.getAttribute('width'), 10) || 300; }, set width(v) { this.setAttribute('width', String(v)); },
  get height() { return parseInt(this.getAttribute('height'), 10) || 150; }, set height(v) { this.setAttribute('height', String(v)); },
  captureStream() { return null; },
});
const HTMLMediaElement = mk('HTMLMediaElement', []);
const media = { paused: true, ended: false, currentTime: 0, duration: NaN, volume: 1, muted: false, playbackRate: 1, readyState: 0, networkState: 0, buffered: { length: 0 }, seeking: false };
def(HTMLMediaElement.prototype, {
  play() { return Promise.reject(new DOMException('Odtwarzanie multimediów z JS niedostępne', 'NotAllowedError')); },
  pause() {}, load() {}, canPlayType() { return ''; }, addTextTrack() { return {}; }, get textTracks() { return []; },
});
for (const k of Object.keys(media)) Object.defineProperty(HTMLMediaElement.prototype, k, { get() { return this['_' + k] !== undefined ? this['_' + k] : media[k]; }, set(v) { this['_' + k] = v; }, configurable: true });
reflect(HTMLMediaElement.prototype, ['src'], 'url');
reflect(HTMLMediaElement.prototype, ['autoplay', 'loop', 'controls', ['defaultMuted', 'muted'], ['playsInline', 'playsinline']], 'bool');
reflect(HTMLMediaElement.prototype, ['preload', 'poster', ['crossOrigin', 'crossorigin']]);
const HTMLVideoElement = mk('HTMLVideoElement', ['video'], HTMLMediaElement);
const HTMLAudioElement = mk('HTMLAudioElement', ['audio'], HTMLMediaElement);
def(HTMLVideoElement.prototype, { get videoWidth() { return 0; }, get videoHeight() { return 0; } });
const HTMLTemplateElement = mk('HTMLTemplateElement', ['template']);
const ihtml = Object.getOwnPropertyDescriptor(Node.prototype, 'innerHTML');
def(HTMLTemplateElement.prototype, {
  get content() {
    let f = this[TC];
    if (!f) { f = G.createFragment(); Object.defineProperty(this, TC, { value: f }); while (this.firstChild) f.appendChild(this.firstChild); }
    return f;
  },
  get innerHTML() { return ihtml.get.call(this.content); },
  set innerHTML(v) { ihtml.set.call(this.content, v); },
});
const HTMLLabelElement = mk('HTMLLabelElement', ['label']);
reflect(HTMLLabelElement.prototype, [['htmlFor', 'for']]);
def(HTMLLabelElement.prototype, {
  get control() { const f = this.getAttribute('for'); if (f) return doc.getElementById(f); return this.querySelector('input,select,textarea,button'); },
  get form() { const c = this.control; return c ? c.form : null; },
});
const HTMLDialogElement = mk('HTMLDialogElement', ['dialog']);
reflect(HTMLDialogElement.prototype, ['open'], 'bool');
def(HTMLDialogElement.prototype, {
  show() { this.open = true; }, showModal() { this.open = true; },
  close(v) { if (!this.open) return; this.open = false; if (v !== undefined) this.returnValue = String(v); fire(this, 'close'); },
  returnValue: '',
});
const HTMLDetailsElement = mk('HTMLDetailsElement', ['details']);
reflect(HTMLDetailsElement.prototype, ['open'], 'bool');

// --- formularze
const formOf = (el) => {
  const id = el.getAttribute('form');
  if (id) { const f = doc.getElementById(id); return f && f.tagName === 'FORM' ? f : null; }
  return el.parentElement ? el.parentElement.closest('form') : null;
};
const validity = { valid: true, valueMissing: false, typeMismatch: false, patternMismatch: false, tooLong: false, tooShort: false,
  rangeUnderflow: false, rangeOverflow: false, stepMismatch: false, badInput: false, customError: false };
const controlProps = {
  get form() { return formOf(this); },
  get labels() { const id = this.id; const l = id ? [...doc.querySelectorAll('label[for="' + CSS.escape(id) + '"]')] : []; const p = this.closest('label'); if (p && !l.includes(p)) l.push(p); return nl(l); },
  get validity() { return validity; }, get validationMessage() { return ''; }, get willValidate() { return true; },
  checkValidity() { return true; }, reportValidity() { return true; }, setCustomValidity() {},
};
const HTMLInputElement = mk('HTMLInputElement', ['input']);
const HTMLTextAreaElement = mk('HTMLTextAreaElement', ['textarea']);
const HTMLSelectElement = mk('HTMLSelectElement', ['select']);
const HTMLButtonElement = mk('HTMLButtonElement', ['button']);
const HTMLOptionElement = mk('HTMLOptionElement', ['option']);
const HTMLFormElement = mk('HTMLFormElement', ['form']);
for (const C of [HTMLInputElement, HTMLTextAreaElement, HTMLSelectElement, HTMLButtonElement]) {
  def(C.prototype, controlProps);
  reflect(C.prototype, ['name', 'autocomplete']);
  reflect(C.prototype, ['disabled', 'required', 'autofocus'], 'bool');
}
for (const C of [HTMLInputElement, HTMLTextAreaElement]) {
  reflect(C.prototype, ['placeholder', ['dirName', 'dirname']]);
  reflect(C.prototype, [['readOnly', 'readonly']], 'bool');
  def(C.prototype, {
    get selectionStart() { return this._ss !== undefined ? this._ss : this.value.length; }, set selectionStart(v) { this._ss = v; },
    get selectionEnd() { return this._se !== undefined ? this._se : this.value.length; }, set selectionEnd(v) { this._se = v; },
    selectionDirection: 'none',
    select() {}, setSelectionRange(a, b) { this._ss = a; this._se = b; }, setRangeText() {},
    get textLength() { return this.value.length; },
    get maxLength() { const v = parseInt(this.getAttribute('maxlength'), 10); return isNaN(v) ? -1 : v; }, set maxLength(v) { this.setAttribute('maxlength', String(v)); },
  });
}
reflect(HTMLInputElement.prototype, ['min', 'max', 'step', 'pattern', 'accept', ['formAction', 'formaction'], 'alt', 'src', 'list']);
reflect(HTMLInputElement.prototype, ['multiple', ['formNoValidate', 'formnovalidate']], 'bool');
reflect(HTMLInputElement.prototype, ['size'], 'int');
def(HTMLInputElement.prototype, {
  get type() { const t = (this.getAttribute('type') || '').toLowerCase().trim(); return /^(hidden|text|search|tel|url|email|password|date|month|week|time|datetime-local|number|range|color|checkbox|radio|file|submit|image|reset|button)$/.test(t) ? t : 'text'; },
  set type(v) { this.setAttribute('type', v); },
  get files() { return this.type === 'file' ? nl([]) : null; },
  get valueAsNumber() { const v = parseFloat(this.value); return isNaN(v) ? NaN : v; }, set valueAsNumber(v) { this.value = String(v); },
  get valueAsDate() { return null; },
  indeterminate: false,
  stepUp() {}, stepDown() {}, showPicker() {},
});
reflect(HTMLTextAreaElement.prototype, ['rows', 'cols'], 'int');
reflect(HTMLTextAreaElement.prototype, ['wrap']);
Object.defineProperty(HTMLTextAreaElement.prototype, 'type', { get() { return 'textarea'; } });
reflect(HTMLButtonElement.prototype, [['formAction', 'formaction']]);
def(HTMLButtonElement.prototype, {
  get type() { const t = (this.getAttribute('type') || '').toLowerCase(); return t === 'button' || t === 'reset' ? t : 'submit'; },
  set type(v) { this.setAttribute('type', v); },
});
reflect(HTMLSelectElement.prototype, ['multiple'], 'bool');
reflect(HTMLSelectElement.prototype, ['size'], 'int');
def(HTMLSelectElement.prototype, {
  get options() { const o = this.__options(); o.add = (opt, before) => this.add(opt, before); o.remove = (i) => this.remove(i);
    Object.defineProperty(o, 'selectedIndex', { get: () => this.selectedIndex, set: (v) => { this.selectedIndex = v; } }); return o; },
  get selectedOptions() { const i = this.selectedIndex; const o = this.__options(); return nl(i >= 0 && o[i] ? [o[i]] : []); },
  get type() { return this.multiple ? 'select-multiple' : 'select-one'; },
  item(i) { return this.__options()[i] || null; },
  namedItem(n) { return this.__options().namedItem(n); },
  add(opt, before) { if (typeof before === 'number') before = this.__options()[before] || null; if (before) before.parentNode.insertBefore(opt, before); else this.appendChild(opt); },
  remove(i) { if (arguments.length === 0) { Node.prototype.remove.call(this); return; } const o = this.__options()[i]; if (o) o.remove(); },
});
Object.defineProperty(HTMLSelectElement.prototype, 'length', { get() { return this.__options().length; }, set(n) { const o = this.__options(); for (let i = o.length - 1; i >= n; i--) o[i].remove(); } });
reflect(HTMLOptionElement.prototype, ['label']);
reflect(HTMLOptionElement.prototype, ['disabled', ['defaultSelected', 'selected']], 'bool');
def(HTMLOptionElement.prototype, {
  get selected() { const s = this.closest('select'); if (!s) return this.hasAttribute('selected'); return s.__options()[s.selectedIndex] === this; },
  set selected(v) { const s = this.closest('select'); if (!s) { this.defaultSelected = v; return; } const i = s.__options().indexOf(this); if (v) s.selectedIndex = i; else if (s.selectedIndex === i) s.selectedIndex = -1; },
  get text() { return this.textContent.replace(/\s+/g, ' ').trim(); }, set text(v) { this.textContent = v; },
  get index() { const s = this.closest('select'); return s ? s.__options().indexOf(this) : 0; },
  get form() { const s = this.closest('select'); return s ? s.form : null; },
});
function Option(text, value, defSel, sel) {
  const o = G.createElement('option');
  if (text !== undefined) o.textContent = String(text);
  if (value !== undefined) o.setAttribute('value', String(value));
  if (defSel) o.setAttribute('selected', '');
  if (sel) o._selPending = true;
  return o;
}
Option.prototype = HTMLOptionElement.prototype;
reflect(HTMLFormElement.prototype, ['name', 'target', 'enctype', 'encoding', ['acceptCharset', 'accept-charset'], 'autocomplete', 'rel']);
reflect(HTMLFormElement.prototype, [['noValidate', 'novalidate']], 'bool');
def(HTMLFormElement.prototype, {
  get action() { const a = this.getAttribute('action'); return a ? (G.resolve(a.trim()) || a) : doc.URL; }, set action(v) { this.setAttribute('action', v); },
  get method() { return (this.getAttribute('method') || '').toLowerCase() === 'post' ? 'post' : 'get'; }, set method(v) { this.setAttribute('method', v); },
  get elements() {
    const id = this.id;
    const all = [...doc.querySelectorAll('input,select,textarea,button,fieldset,output,object')].filter(e => e.form === this);
    const inner = [...this.querySelectorAll('input,select,textarea,button,fieldset,output,object')].filter(e => !all.includes(e) && e.form === this);
    const arr = nl(all.length || id ? all.concat(inner) : inner);
    for (const e of arr) { const n = e.getAttribute('name') || e.id; if (n && !(n in arr) && isNaN(+n)) arr[n] = e; }
    return arr;
  },
  submit() { G.formSubmit(this, null); },
  requestSubmit(sub) {
    flushChange(null);
    if (fire(this, 'submit', SubmitEvent, { bubbles: true, cancelable: true, submitter: sub || null })) return;
    G.formSubmit(this, sub || null);
  },
  reset() {
    if (fire(this, 'reset', Event, { bubbles: true, cancelable: true })) return;
    for (const e of this.elements) {
      if (e.tagName === 'INPUT') { if (e.type === 'checkbox' || e.type === 'radio') e.checked = e.defaultChecked; else e.value = e.defaultValue; }
      else if (e.tagName === 'TEXTAREA') e.value = e.defaultValue;
      else if (e.tagName === 'SELECT') { const o = e.__options(); const i = o.findIndex(x => x.hasAttribute('selected')); e.selectedIndex = i >= 0 ? i : (o.length ? 0 : -1); }
    }
  },
  checkValidity() { return true; }, reportValidity() { return true; },
});
function Image(w, h) { const i = G.createElement('img'); if (w != null) i.setAttribute('width', String(w)); if (h != null) i.setAttribute('height', String(h)); return i; }
Image.prototype = HTMLImageElement.prototype;
function Audio(src) { const a = G.createElement('audio'); if (src != null) a.setAttribute('src', String(src)); return a; }
Audio.prototype = HTMLAudioElement.prototype;

// ------------------------------------------------------------ dokument
class Document extends Node { constructor() { super(); } }
class HTMLDocument extends Document {}
Object.defineProperty(Document.prototype, 'adoptedStyleSheets', adoptedDesc);
Object.defineProperty(DocumentFragment.prototype, 'adoptedStyleSheets', adoptedDesc);
G.setProto('#document', HTMLDocument.prototype);
const ESC = (s) => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
const ctorFor = (type) => {
  const t = String(type).toLowerCase();
  if (t.startsWith('mouse')) return MouseEvent;
  if (t.startsWith('keyboard')) return KeyboardEvent;
  if (t.startsWith('custom')) return CustomEvent;
  if (t.startsWith('focus')) return FocusEvent;
  if (t.startsWith('ui')) return UIEvent;
  if (t === 'hashchangeevent') return HashChangeEvent;
  return Event;
};
let readyState = 'loading';
def(Document.prototype, {
  get documentElement() { return this.firstElementChild; },
  get head() { const de = this.firstElementChild; if (!de) return null; for (const c of de.children) if (c.tagName === 'HEAD') return c; return null; },
  get body() { const de = this.firstElementChild; if (!de) return null; for (const c of de.children) if (c.tagName === 'BODY' || c.tagName === 'FRAMESET') return c; return null; },
  set body(b) { const de = this.documentElement; const old = this.body; if (old) de.replaceChild(b, old); else de.appendChild(b); },
  get title() {
    if (this === doc) { const t = G.getTitle(); if (t) return t; }
    const t = this.querySelector('title'); return t ? t.textContent.replace(/\s+/g, ' ').trim() : '';
  },
  set title(v) {
    v = String(v);
    let t = this.querySelector('title');
    if (!t && this.head) { t = G.createElement('title'); this.head.appendChild(t); }
    if (t) t.textContent = v;
    if (this === doc) G.setTitle(v);
  },
  get URL() { return this === doc ? location.href : 'about:blank'; },
  get documentURI() { return this.URL; },
  get location() { return this === doc ? location : null; }, set location(v) { if (this === doc) location.href = v; },
  get domain() { return this === doc ? location.hostname : ''; }, set domain(v) {},
  get referrer() { return ''; },
  get cookie() { return this === doc ? G.getCookie() : ''; }, set cookie(v) { if (this === doc) G.setCookie(String(v)); },
  get readyState() { return this === doc ? readyState : 'complete'; },
  get visibilityState() { return 'visible'; }, get hidden() { return false; },
  get characterSet() { return 'UTF-8'; }, get charset() { return 'UTF-8'; }, get inputEncoding() { return 'UTF-8'; },
  get contentType() { return 'text/html'; }, get compatMode() { return 'CSS1Compat'; },
  get doctype() { return null; }, get defaultView() { return this === doc ? g : null; },
  get activeElement() { return active && active.isConnected ? active : this.body; },
  get currentScript() { return this === doc ? G.currentScript() : null; },
  get scrollingElement() { return this.documentElement; },
  get fullscreenElement() { return null; }, get fullscreenEnabled() { return false; }, get fullscreen() { return false; },
  get pointerLockElement() { return null; }, get pictureInPictureElement() { return null; },
  get designMode() { return 'off'; }, set designMode(v) {},
  get dir() { const d = this.documentElement; return d ? d.dir : ''; },
  get lastModified() { return new Date().toLocaleString(); },
  get forms() { return this.querySelectorAll('form'); }, get images() { return this.querySelectorAll('img'); },
  get links() { return this.querySelectorAll('a[href],area[href]'); }, get scripts() { return this.querySelectorAll('script'); },
  get anchors() { return this.querySelectorAll('a[name]'); }, get embeds() { return this.querySelectorAll('embed'); },
  get plugins() { return this.querySelectorAll('embed'); }, get styleSheets() { const out = []; for (const n of Array.from(this.querySelectorAll('style,link[rel~=stylesheet]'))) { const sh = n.sheet; if (sh) out.push(sh); } return nl(out); },
  get fonts() { return fonts; }, get timeline() { return { currentTime: G.now() }; },
  get implementation() { return implementation; },
  createElement(t) { const C = ceRegistry.get(String(t).toLowerCase()); if (C) { try { return new C(); } catch (e) { report(e); } } return G.createElement(String(t)); },
  createElementNS(ns, q) { return G.createElement(String(q).replace(/^.*:/, '')); },
  createTextNode(s) { return G.createText(String(s)); },
  createComment(s) { return G.createComment(String(s)); },
  createDocumentFragment() { return G.createFragment(); },
  createCDATASection(s) { return G.createText(String(s)); },
  createProcessingInstruction() { return G.createComment(''); },
  createAttribute(n) { return { name: String(n).toLowerCase(), value: '' }; },
  createEvent(t) { const C = ctorFor(t); return new C(''); },
  createRange() { return new Range(); },
  createTreeWalker(root, what, filter) { return new TreeWalker(root, what, filter); },
  createNodeIterator(root, what, filter) { return new NodeIterator(root, what, filter); },
  getElementsByName(n) { return nl([...this.querySelectorAll('[name]')].filter(e => e.getAttribute('name') === String(n))); },
  elementFromPoint() { return null; }, elementsFromPoint() { return []; }, caretRangeFromPoint() { return null; },
  getSelection() { return selection; },
  hasFocus() { return true; },
  execCommand() { return false; }, queryCommandSupported() { return false; }, queryCommandState() { return false; }, queryCommandEnabled() { return false; },
  open() { return this; }, close() {},
  write(...a) { if (this === doc) G.write(a.join('')); },
  writeln(...a) { if (this === doc) G.write(a.join('') + '\n'); },
  adoptNode(n) { if (n.parentNode) n.parentNode.removeChild(n); return n; },
  importNode(n, deep) { return n.cloneNode(!!deep); },
  exitFullscreen() { return Promise.resolve(); }, exitPointerLock() {},
  startViewTransition(cb) { const p = new NativePromise((res) => micro(() => { try { cb && cb(); } catch (e) { report(e); } res(); })); return { finished: p, ready: p, updateCallbackDone: p, skipTransition() {} }; },
  hasStorageAccess() { return Promise.resolve(false); }, requestStorageAccess() { return Promise.reject(new DOMException('denied', 'NotAllowedError')); },
});
const implementation = {
  createHTMLDocument(t) { return G.parseDocument('<!DOCTYPE html><html><head><title>' + ESC(t === undefined ? '' : t) + '</title></head><body></body></html>'); },
  createDocument() { return G.parseDocument(''); },
  createDocumentType() { return null; },
  hasFeature() { return true; },
};
const fonts = { ready: Promise.resolve(), status: 'loaded', size: 0, load() { return Promise.resolve([]); }, check() { return true; },
  add() {}, delete() {}, clear() {}, forEach() {}, has() { return false; }, addEventListener() {}, removeEventListener() {}, onloadingdone: null };
const selection = { rangeCount: 0, isCollapsed: true, type: 'None', anchorNode: null, focusNode: null, anchorOffset: 0, focusOffset: 0,
  removeAllRanges() {}, addRange() {}, getRangeAt() { return new Range(); }, collapse() {}, extend() {}, selectAllChildren() {},
  collapseToEnd() {}, collapseToStart() {}, containsNode() { return false; }, deleteFromDocument() {}, empty() {}, toString() { return ''; } };
class Range {
  constructor() { this.startContainer = doc; this.endContainer = doc; this.startOffset = 0; this.endOffset = 0; this.collapsed = true; this.commonAncestorContainer = doc; }
  setStart(n, o) { this.startContainer = n; this.startOffset = o; } setEnd(n, o) { this.endContainer = n; this.endOffset = o; }
  setStartBefore(n) { this.startContainer = n; } setStartAfter(n) { this.startContainer = n; } setEndBefore(n) { this.endContainer = n; } setEndAfter(n) { this.endContainer = n; }
  selectNode(n) { this.startContainer = this.endContainer = this.commonAncestorContainer = n; } selectNodeContents(n) { this.selectNode(n); }
  collapse() {} cloneRange() { const r = new Range(); Object.assign(r, this); return r; } detach() {}
  cloneContents() { return G.createFragment(); } extractContents() { return G.createFragment(); } deleteContents() {}
  insertNode(n) { const c = this.startContainer; if (c && c.nodeType === 1) c.insertBefore(n, c.childNodes[this.startOffset] || null); }
  surroundContents() {} compareBoundaryPoints() { return 0; } comparePoint() { return 0; } isPointInRange() { return false; }
  createContextualFragment(html) { const f = G.createFragment(); ihtml.set.call(f, String(html)); return f; }
  getBoundingClientRect() { return new DOMRect(); } getClientRects() { return []; } toString() { return ''; }
}
const NodeFilter = { FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3, SHOW_ALL: 0xFFFFFFFF, SHOW_ELEMENT: 1, SHOW_ATTRIBUTE: 2,
  SHOW_TEXT: 4, SHOW_CDATA_SECTION: 8, SHOW_PROCESSING_INSTRUCTION: 64, SHOW_COMMENT: 128, SHOW_DOCUMENT: 256, SHOW_DOCUMENT_TYPE: 512, SHOW_DOCUMENT_FRAGMENT: 1024 };
class TreeWalker {
  constructor(root, what, filter) { this.root = root; this.whatToShow = what === undefined ? 0xFFFFFFFF : what >>> 0; this.filter = filter || null; this.currentNode = root; }
  _ok(n) {
    if (!(this.whatToShow & (1 << (n.nodeType - 1)))) return 3;
    const f = this.filter; if (!f) return 1;
    return typeof f === 'function' ? f(n) : f.acceptNode(n);
  }
  _next(n, skipKids) {
    let nx = skipKids ? null : n.firstChild;
    if (nx) return nx;
    for (let c = n; c && c !== this.root; c = c.parentNode) { if (c.nextSibling) return c.nextSibling; }
    return null;
  }
  nextNode() {
    let n = this.currentNode, skip = false;
    for (;;) {
      n = this._next(n, skip); if (!n) return null;
      const r = this._ok(n);
      if (r === 1) { this.currentNode = n; return n; }
      skip = r === 2;
    }
  }
  previousNode() {
    let n = this.currentNode;
    while (n && n !== this.root) {
      let p = n.previousSibling;
      if (p) { while (p.lastChild) p = p.lastChild; n = p; } else n = n.parentNode;
      if (n && this._ok(n) === 1) { this.currentNode = n; return n; }
    }
    return null;
  }
  parentNode() { let n = this.currentNode; while (n && n !== this.root) { n = n.parentNode; if (n && this._ok(n) === 1) { this.currentNode = n; return n; } } return null; }
  firstChild() { for (let c = this.currentNode.firstChild; c; c = c.nextSibling) if (this._ok(c) === 1) { this.currentNode = c; return c; } return null; }
  lastChild() { for (let c = this.currentNode.lastChild; c; c = c.previousSibling) if (this._ok(c) === 1) { this.currentNode = c; return c; } return null; }
  nextSibling() { for (let c = this.currentNode.nextSibling; c; c = c.nextSibling) if (this._ok(c) === 1) { this.currentNode = c; return c; } return null; }
  previousSibling() { for (let c = this.currentNode.previousSibling; c; c = c.previousSibling) if (this._ok(c) === 1) { this.currentNode = c; return c; } return null; }
}
class NodeIterator {
  constructor(root, what, filter) { this._w = new TreeWalker(root, what, filter); this.root = root; this._started = false; }
  get referenceNode() { return this._w.currentNode; }
  nextNode() { if (!this._started) { this._started = true; if (this._w._ok(this.root) === 1) return this.root; } return this._w.nextNode(); }
  previousNode() { return this._w.previousNode(); }
  detach() {}
}

// ------------------------------------------------------------ URL
const special = { http: 80, https: 443, ftp: 21, ws: 80, wss: 443, file: -2, gm: -2 };
const dec = (s) => { try { return decodeURIComponent(s.replace(/\+/g, ' ')); } catch (e) { return s; } };
const enc = (s) => encodeURIComponent(s).replace(/%20/g, '+').replace(/[!'()~]/g, c => '%' + c.charCodeAt(0).toString(16).toUpperCase());
class URLSearchParams {
  constructor(init) {
    this._l = []; this._u = null;
    if (init == null) return;
    if (init instanceof URLSearchParams) this._l = init._l.map(p => [p[0], p[1]]);
    else if (typeof init === 'object') {
      if (typeof init[Symbol.iterator] === 'function') for (const p of init) this._l.push([String(p[0]), String(p[1])]);
      else for (const k of Object.keys(init)) this._l.push([k, String(init[k])]);
    } else this._parse(String(init));
  }
  _parse(s) { this._l = []; if (s[0] === '?') s = s.slice(1); for (const part of s.split('&')) { if (!part) continue; const i = part.indexOf('='); this._l.push(i < 0 ? [dec(part), ''] : [dec(part.slice(0, i)), dec(part.slice(i + 1))]); } }
  _upd() { if (this._u) this._u._q = this.toString(); }
  append(k, v) { this._l.push([String(k), String(v)]); this._upd(); }
  delete(k, v) { k = String(k); this._l = this._l.filter(p => !(p[0] === k && (v === undefined || p[1] === String(v)))); this._upd(); }
  get(k) { k = String(k); const p = this._l.find(p => p[0] === k); return p ? p[1] : null; }
  getAll(k) { k = String(k); return this._l.filter(p => p[0] === k).map(p => p[1]); }
  has(k, v) { k = String(k); return this._l.some(p => p[0] === k && (v === undefined || p[1] === String(v))); }
  set(k, v) {
    k = String(k); v = String(v);
    const i = this._l.findIndex(p => p[0] === k);
    if (i < 0) this._l.push([k, v]); else { this._l[i][1] = v; this._l = this._l.filter((p, j) => j <= i || p[0] !== k); }
    this._upd();
  }
  sort() { this._l.sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); this._upd(); }
  forEach(cb, t) { for (const [k, v] of this._l) cb.call(t, v, k, this); }
  keys() { return this._l.map(p => p[0])[Symbol.iterator](); }
  values() { return this._l.map(p => p[1])[Symbol.iterator](); }
  entries() { return this._l.map(p => [p[0], p[1]])[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
  get size() { return this._l.length; }
  toString() { return this._l.map(p => enc(p[0]) + '=' + enc(p[1])).join('&'); }
}
const blobs = new Map();
class URL {
  constructor(url, base) {
    url = String(url);
    let abs = url;
    if (base !== undefined) {
      const b = String(base);
      if (!G.parseUrl(b)) throw new TypeError("Failed to construct 'URL': Invalid base URL");
      abs = G.resolve(url, b);
    }
    const p = abs ? G.parseUrl(abs) : null;
    if (!p) throw new TypeError("Failed to construct 'URL': Invalid URL");
    this._set(p, abs);
  }
  _set(p, raw) {
    this._s = p[0]; this._h = p[1]; this._p = p[2]; this._path = p[3]; this._q = p[4]; this._f = p[5];
    this._op = !(p[0] in special) && !p[1];
    if (this._op) {
      let r = String(raw).trim(); r = r.slice(r.indexOf(':') + 1);
      const hi = r.indexOf('#'); this._f = hi >= 0 ? r.slice(hi + 1) : ''; if (hi >= 0) r = r.slice(0, hi);
      const qi = r.indexOf('?'); this._q = qi >= 0 ? r.slice(qi + 1) : ''; this._path = qi >= 0 ? r.slice(0, qi) : r;
    }
    if (this._sp) this._sp._parse(this._q);
  }
  get href() {
    const tail = (this._q ? '?' + this._q : '') + (this._f ? '#' + this._f : '');
    if (this._op) return this._s + ':' + this._path + tail;
    return this._s + '://' + this.host + (this._path || '/') + tail;
  }
  set href(v) { const p = G.parseUrl(String(v)); if (!p) throw new TypeError('Invalid URL'); this._set(p, v); }
  get protocol() { return this._s + ':'; }
  set protocol(v) { v = String(v).replace(/:.*$/, '').toLowerCase(); if (/^[a-z][a-z0-9+.-]*$/.test(v)) this._s = v; }
  get host() { const pt = this.port; return this._h + (pt ? ':' + pt : ''); }
  set host(v) { const m = /^([^:/?#]*)(?::(\d*))?/.exec(String(v)); if (!m || this._op) return; this._h = m[1].toLowerCase(); if (m[2] !== undefined) this._p = m[2] === '' ? -1 : +m[2]; }
  get hostname() { return this._h; } set hostname(v) { if (!this._op) this._h = String(v).toLowerCase(); }
  get port() { return (this._p < 0 || this._p === special[this._s]) ? '' : String(this._p); }
  set port(v) { v = String(v); if (v === '') this._p = -1; else if (/^\d+$/.test(v)) this._p = +v; }
  get pathname() { return this._op ? this._path : (this._path || '/'); }
  set pathname(v) { if (this._op) return; v = String(v).replace(/[ "<>`#?{}]/g, c => '%' + c.charCodeAt(0).toString(16).toUpperCase()); this._path = v[0] === '/' ? v : '/' + v; }
  get search() { return this._q ? '?' + this._q : ''; }
  set search(v) { v = String(v); if (v[0] === '?') v = v.slice(1); this._q = v; if (this._sp) this._sp._parse(v); }
  get hash() { return this._f ? '#' + this._f : ''; }
  set hash(v) { v = String(v); if (v[0] === '#') v = v.slice(1); this._f = v; }
  get origin() { return (this._s in special && special[this._s] !== -2) ? this._s + '://' + this.host : 'null'; }
  get username() { return ''; } set username(v) {}
  get password() { return ''; } set password(v) {}
  get searchParams() { if (!this._sp) { this._sp = new URLSearchParams(this._q); this._sp._u = this; } return this._sp; }
  toString() { return this.href; }
  toJSON() { return this.href; }
  static canParse(u, b) { try { new URL(u, b); return true; } catch (e) { return false; } }
  static parse(u, b) { try { return new URL(u, b); } catch (e) { return null; } }
  static createObjectURL(b) { const id = 'blob:' + location.origin + '/' + crypto.randomUUID(); blobs.set(id, b); return id; }
  static revokeObjectURL(u) { blobs.delete(String(u)); }
}

// ------------------------------------------------------------ location / history
let curUrl = G.docUrl();
const scrollToFragment = (hash) => {
  let id = hash.replace(/^#/, '');
  try { id = decodeURIComponent(id); } catch (e) {}
  if (id === '' || id.toLowerCase() === 'top') { G.scrollTo(0); return; }
  const el = doc.getElementById(id) || [...doc.querySelectorAll('a[name]')].find(a => a.getAttribute('name') === id);
  if (el) el.scrollIntoView();
};
const sameDoc = (a, b) => a.split('#')[0] === b.split('#')[0];
function navigateTo(u, replace) {
  u = String(u);
  if (/^\s*javascript:/i.test(u)) { runJsUrl(u); return; }
  const abs = G.resolve(u);
  if (!abs) return;
  if (sameDoc(abs, curUrl) && abs.indexOf('#') >= 0) {
    const old = curUrl; curUrl = abs;
    scrollToFragment(new URL(abs).hash);
    if (old !== abs) setTimeout(() => fireTrusted(g, 'hashchange', HashChangeEvent, { oldURL: old, newURL: abs }), 0);
    return;
  }
  G.navigate(abs, !!replace, false);
}
const location = {};
def(location, {
  get href() { return curUrl; }, set href(v) { navigateTo(v, false); },
  assign(u) { navigateTo(u, false); }, replace(u) { navigateTo(u, true); },
  reload() { G.navigate(curUrl, true, false); },
  toString() { return curUrl; }, valueOf() { return this; },
  get ancestorOrigins() { return nl([]); },
});
for (const p of ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin']) {
  Object.defineProperty(location, p, {
    get() { try { return new URL(curUrl)[p]; } catch (e) { return ''; } },
    set(v) { if (p === 'origin') return; const u = new URL(curUrl); u[p] = v; navigateTo(u.href, false); },
    enumerable: true });
}
let histLen = 1, histState = null;
const pushUrl = (url, push) => {
  if (url === undefined || url === null) return;
  const abs = G.resolve(String(url), curUrl);
  const a = abs && G.parseUrl(abs), c = G.parseUrl(curUrl);
  if (!a || !c || a[7] !== c[7]) throw new DOMException('Nie można zmienić adresu na inne źródło', 'SecurityError');
  curUrl = abs;
};
const history = {};
def(history, {
  get length() { return histLen; }, get state() { return histState; },
  scrollRestoration: 'auto',
  pushState(s, t, url) { pushUrl(url, true); histState = s === undefined ? null : s; histLen++; },
  replaceState(s, t, url) { pushUrl(url, false); histState = s === undefined ? null : s; },
  back() { G.navigate('czo://action/back', false, true); },
  forward() { G.navigate('czo://action/forward', false, true); },
  go(n) { n = +n || 0; if (n < 0) this.back(); else if (n > 0) this.forward(); else location.reload(); },
});

// ------------------------------------------------------------ okno
const lang = G.language();
const ua = G.userAgent();
const denied = new Set(['notifications', 'push', 'geolocation', 'camera', 'microphone', 'midi', 'clipboard-read', 'clipboard-write',
  'persistent-storage', 'background-sync', 'periodic-background-sync', 'accelerometer', 'gyroscope', 'magnetometer', 'screen-wake-lock',
  'idle-detection', 'storage-access', 'local-fonts', 'window-management', 'display-capture', 'nfc', 'bluetooth']);
const navigator = {
  userAgent: ua, appVersion: ua.replace(/^Mozilla\//, ''), appName: 'Netscape', appCodeName: 'Mozilla', product: 'Gecko',
  productSub: '20030107', vendor: 'Google Inc.', vendorSub: '', platform: 'Win32', oscpu: undefined,
  language: lang, languages: Object.freeze([lang, lang.split('-')[0]]), cookieEnabled: true, onLine: true,
  hardwareConcurrency: 4, deviceMemory: 4, maxTouchPoints: 0, doNotTrack: '1', globalPrivacyControl: true, webdriver: false,
  pdfViewerEnabled: false, plugins: Object.freeze(nl([])), mimeTypes: Object.freeze(nl([])),
  permissions: { query(d) { const n = d && d.name; return Promise.resolve({ name: n, state: denied.has(n) ? 'denied' : 'prompt', onchange: null, addEventListener() {}, removeEventListener() {} }); } },
  sendBeacon() { return true; },   // NIC nie jest wysyłane (śledzenie)
  geolocation: {
    getCurrentPosition(ok, err) { if (typeof err === 'function') setTimeout(() => err({ code: 1, message: 'User denied Geolocation', PERMISSION_DENIED: 1, POSITION_UNAVAILABLE: 2, TIMEOUT: 3 }), 0); },
    watchPosition(ok, err) { this.getCurrentPosition(ok, err); return 0; }, clearWatch() {},
  },
  javaEnabled() { return false; }, vibrate() { return false; }, canShare() { return false; },
  registerProtocolHandler() {}, unregisterProtocolHandler() {},
  storage: { estimate() { return Promise.resolve({ quota: 0, usage: 0 }); }, persist() { return Promise.resolve(false); }, persisted() { return Promise.resolve(false); } },
};
const report2 = report;
const fmt = (a) => {
  if (typeof a === 'string') return a;
  if (a instanceof Error) return a.stack ? a + '\n' + a.stack : String(a);
  if (a instanceof Node) return '<' + (a.nodeName || '').toLowerCase() + '>';
  if (a && typeof a === 'object') { try { return JSON.stringify(a); } catch (e) { return Object.prototype.toString.call(a); } }
  return String(a);
};
const fmtArgs = (args) => {
  if (typeof args[0] === 'string' && /%[sdifoOc]/.test(args[0])) {
    let i = 1;
    const s = args[0].replace(/%([sdifoOc%])/g, (m, c) => { if (c === '%') return '%'; if (i >= args.length) return m; const v = args[i++]; return c === 'c' ? '' : c === 'd' || c === 'i' ? String(parseInt(v, 10)) : c === 'f' ? String(+v) : fmt(v); });
    return [s].concat(args.slice(i).map(fmt)).join(' ');
  }
  return args.map(fmt).join(' ');
};
const timersCon = new Map(), counts = new Map();
let grp = '';
const out = (lvl) => (...a) => G.console(lvl, grp + fmtArgs(a));
const console = {
  log: out(1), info: out(1), warn: out(2), error: out(3), debug: out(0), trace: out(0), dir: out(1), dirxml: out(1), table: out(1),
  group: (...a) => { if (a.length) out(1)(...a); grp += '  '; }, groupCollapsed: (...a) => { if (a.length) out(1)(...a); grp += '  '; },
  groupEnd: () => { grp = grp.slice(2); },
  time: (l = 'default') => { timersCon.set(l, G.now()); },
  timeEnd: (l = 'default') => { const t = timersCon.get(l); if (t !== undefined) { out(1)(l + ': ' + (G.now() - t).toFixed(1) + ' ms'); timersCon.delete(l); } },
  timeLog: (l = 'default') => { const t = timersCon.get(l); if (t !== undefined) out(1)(l + ': ' + (G.now() - t).toFixed(1) + ' ms'); },
  count: (l = 'default') => { const n = (counts.get(l) || 0) + 1; counts.set(l, n); out(1)(l + ': ' + n); },
  countReset: (l = 'default') => { counts.delete(l); },
  assert: (c, ...a) => { if (!c) out(3)('Assertion failed:', ...a); },
  clear() {}, profile() {}, profileEnd() {}, timeStamp() {},
};

const evalMQ = (q) => {
  q = String(q).toLowerCase().trim();
  if (!q) return true;
  return q.split(',').some(part => {
    let p = part.trim(), neg = false;
    if (p.startsWith('not ')) { neg = true; p = p.slice(4); }
    if (p.startsWith('only ')) p = p.slice(5);
    const r = p.split(/\s+and\s+/).every(t => {
      t = t.trim();
      if (t === 'all' || t === 'screen') return true;
      if (t === 'print' || t === 'speech' || t === 'tv' || t === 'handheld') return false;
      const m = /^\(\s*([a-z-]+)\s*(?::\s*([^)]+))?\)$/.exec(t);
      if (!m) return false;
      const f = m[1], v = (m[2] || '').trim(), [w, h] = vp();
      const px = (s) => { const n = parseFloat(s); return /r?em$/.test(s) ? n * 16 : n; };
      switch (f) {
        case 'min-width': return w >= px(v);
        case 'max-width': return w <= px(v);
        case 'width': return w === px(v);
        case 'min-height': return h >= px(v);
        case 'max-height': return h <= px(v);
        case 'height': return h === px(v);
        case 'orientation': return v === (w >= h ? 'landscape' : 'portrait');
        case 'prefers-color-scheme': return v === 'light';
        case 'prefers-reduced-motion': return !v || v === 'reduce';   // CZO does not animate
        case 'prefers-reduced-transparency': case 'prefers-reduced-data': case 'prefers-contrast':
          return v === 'no-preference';
        case 'hover': case 'any-hover': return !v || v === 'hover';
        case 'pointer': case 'any-pointer': return !v || v === 'fine';
        case 'min-resolution': case '-webkit-min-device-pixel-ratio': case 'min-device-pixel-ratio': return parseFloat(v) <= 1;
        case 'max-resolution': case '-webkit-max-device-pixel-ratio': case 'max-device-pixel-ratio': return parseFloat(v) >= 1;
        case 'display-mode': return v === 'browser';
        case 'forced-colors': return v === 'none';
        case 'scripting': return v === 'enabled';
        case 'update': return v === 'fast';
        case 'color': return true;
        case 'min-aspect-ratio': { const [a, b] = v.split('/').map(Number); return w / h >= a / (b || 1); }
        case 'max-aspect-ratio': { const [a, b] = v.split('/').map(Number); return w / h <= a / (b || 1); }
        default: return false;
      }
    });
    return neg ? !r : r;
  });
};
const mqls = [];
class MediaQueryList extends EventTarget {
  constructor(q) { super(); this.media = String(q); this.onchange = null; this._m = evalMQ(q); }
  get matches() { return evalMQ(this.media); }
  addListener(cb) { this.addEventListener('change', cb); }
  removeListener(cb) { this.removeEventListener('change', cb); }
  addEventListener(t, cb, o) { super.addEventListener(t, cb, o); if (!mqls.includes(this)) mqls.push(this); }
}
const getComputedStyle = (el, pseudo) => {
  if (!(el instanceof Element)) throw new TypeError("parameter 1 is not of type 'Element'");
  const get = (p) => {
    p = kebab(String(p));
    if (pseudo) return p === 'content' ? 'none' : '';
    const v = G.computed(el, p);
    if (v !== undefined) return v;
    return el.style ? el.style.getPropertyValue(p) : '';
  };
  return new Proxy({}, {
    get(t, k) {
      if (typeof k === 'symbol') return undefined;
      if (k === 'getPropertyValue') return get;
      if (k === 'getPropertyPriority') return () => '';
      if (k === 'length') return 0;
      if (k === 'item') return () => '';
      if (k === 'cssText') return '';
      if (k === 'setProperty' || k === 'removeProperty') return () => { throw new DOMException('read-only', 'NoModificationAllowedError'); };
      return get(k);
    },
    set() { return false; },
  });
};

// --- timery
const setTimeout = (fn, d, ...args) => typeof fn === 'function' ? G.setTimer(fn, d, false, args) : 0;
const setInterval = (fn, d, ...args) => typeof fn === 'function' ? G.setTimer(fn, d, true, args) : 0;
const clearTimeout = (id) => { if (id) G.clearTimer(id); };
const queueMicrotask = (cb) => { if (typeof cb !== 'function') throw new TypeError('callback is not a function'); micro(() => { try { cb(); } catch (e) { report(e); } }); };

// --- Storage (tylko w pamięci, czyszczone z kartą)
class Storage { constructor() { illegal(); } }
const makeStorage = () => {
  const m = new Map(); let bytes = 0;
  const api = Object.create(Storage.prototype);
  def(api, {
    getItem(k) { k = String(k); return m.has(k) ? m.get(k) : null; },
    setItem(k, v) { k = String(k); v = String(v); const old = m.get(k); const nb = bytes - (old ? old.length + k.length : 0) + k.length + v.length;
      if (nb > 5 * 1024 * 1024) throw new DOMException('Przekroczono limit pamięci', 'QuotaExceededError'); bytes = nb; m.set(k, v); },
    removeItem(k) { k = String(k); const o = m.get(k); if (o !== undefined) { bytes -= o.length + k.length; m.delete(k); } },
    clear() { m.clear(); bytes = 0; },
    key(i) { const k = [...m.keys()][i]; return k === undefined ? null : k; },
    get length() { return m.size; },
  });
  return new Proxy(api, {
    get(t, k) { if (typeof k === 'symbol' || k in t) return Reflect.get(t, k); return m.has(k) ? m.get(k) : undefined; },
    set(t, k, v) { if (typeof k === 'symbol') return false; t.setItem(k, v); return true; },
    deleteProperty(t, k) { t.removeItem(k); return true; },
    has(t, k) { return k in t || m.has(String(k)); },
    ownKeys() { return [...m.keys()]; },
    getOwnPropertyDescriptor(t, k) { k = String(k); return m.has(k) ? { value: m.get(k), writable: true, enumerable: true, configurable: true } : undefined; },
  });
};
const localStorage = makeStorage(), sessionStorage = makeStorage();

// --- kodowanie, losowość
class TextEncoder {
  get encoding() { return 'utf-8'; }
  encode(s) { return G.utf8Encode(s === undefined ? '' : String(s)); }
  encodeInto(s, dst) { const b = this.encode(s); const n = Math.min(b.length, dst.length); dst.set(b.subarray(0, n)); return { read: String(s).length, written: n }; }
}
class TextDecoder {
  constructor(label, o) {
    let l = String(label === undefined ? 'utf-8' : label).toLowerCase().trim();
    if (l === 'utf8' || l === 'unicode-1-1-utf-8') l = 'utf-8';
    if (l === 'latin1' || l === 'ascii' || l === 'us-ascii') l = 'windows-1252';
    if (!/^(utf-8|utf-16le|utf-16be|utf-16|iso-8859-1|iso-8859-2|windows-1250|windows-1252)$/.test(l)) throw new RangeError("The encoding label provided ('" + label + "') is invalid.");
    this.encoding = l; this.fatal = !!(o && o.fatal); this.ignoreBOM = !!(o && o.ignoreBOM);
  }
  decode(b) { if (b === undefined || b === null) return ''; return G.utf8Decode(b, this.encoding); }
}
const hex = (b) => Array.prototype.map.call(b, x => (x < 16 ? '0' : '') + x.toString(16)).join('');
const crypto = {
  getRandomValues(a) {
    if (!ArrayBuffer.isView(a) || a instanceof Float32Array || a instanceof Float64Array || a instanceof DataView) throw new TypeError('TypeMismatchError');
    return G.fillRandom(a);
  },
  randomUUID() {
    const b = new Uint8Array(16); G.fillRandom(b); b[6] = (b[6] & 15) | 64; b[8] = (b[8] & 63) | 128;
    const h = hex(b); return h.slice(0, 8) + '-' + h.slice(8, 12) + '-' + h.slice(12, 16) + '-' + h.slice(16, 20) + '-' + h.slice(20);
  },
  // SubtleCrypto: digest (SHA-1/256/384/512) via the system BCrypt; other operations are not available.
  subtle: {
    digest(alg, data) {
      const name = String(typeof alg === 'object' && alg ? alg.name : alg).toUpperCase().replace(/^SHA(\d)/, 'SHA-$1');
      try {
        const bytes = data instanceof ArrayBuffer ? new Uint8Array(data) : ArrayBuffer.isView(data) ? new Uint8Array(data.buffer, data.byteOffset, data.byteLength) : null;
        if (!bytes) throw new TypeError('digest: data must be a BufferSource');
        const out = G.digest(name, bytes);
        if (!out) throw new DOMException('Unsupported algorithm: ' + name, 'NotSupportedError');
        return NativePromise.resolve(out);
      } catch (e) { return NativePromise.reject(e); }
    },
    importKey() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
    encrypt() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
    decrypt() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
    sign() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
    verify() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
    generateKey() { return NativePromise.reject(new DOMException('Not supported', 'NotSupportedError')); },
  },
};
const b64 = (u8) => { let s = ''; for (let i = 0; i < u8.length; i += 8192) s += String.fromCharCode.apply(null, u8.subarray(i, i + 8192)); return btoa(s); };

// --- Blob / File / FormData
const toBytes = (p) => {
  if (p instanceof Blob) return p._b;
  if (p instanceof ArrayBuffer) return new Uint8Array(p);
  if (ArrayBuffer.isView(p)) return new Uint8Array(p.buffer, p.byteOffset, p.byteLength);
  return G.utf8Encode(String(p));
};
class Blob {
  constructor(parts, o) {
    const ch = []; let n = 0;
    for (const p of (parts || [])) { const u = toBytes(p); ch.push(u); n += u.length; }
    const b = new Uint8Array(n); let off = 0;
    for (const c of ch) { b.set(c, off); off += c.length; }
    this._b = b; this.type = String((o && o.type) || '').toLowerCase();
  }
  get size() { return this._b.length; }
  text() { return Promise.resolve(G.utf8Decode(this._b)); }
  arrayBuffer() { return Promise.resolve(this._b.slice().buffer); }
  bytes() { return Promise.resolve(this._b.slice()); }
  slice(s, e, t) { const r = new Blob([], { type: t }); r._b = this._b.slice(s, e); return r; }
}
class File extends Blob {
  constructor(parts, name, o) { super(parts, o); this.name = String(name); this.lastModified = (o && o.lastModified) || Date.now(); this.webkitRelativePath = ''; }
}
class FileReader extends EventTarget {
  constructor() { super(); this.result = null; this.error = null; this.readyState = 0; }
  _done(r) { this.readyState = 1; setTimeout(() => { this.result = r; this.readyState = 2; fire(this, 'load', ProgressEvent); fire(this, 'loadend', ProgressEvent); }, 0); }
  readAsText(b) { this._done(G.utf8Decode(b._b)); }
  readAsArrayBuffer(b) { this._done(b._b.slice().buffer); }
  readAsBinaryString(b) { let s = ''; for (const x of b._b) s += String.fromCharCode(x); this._done(s); }
  readAsDataURL(b) { this._done('data:' + (b.type || 'application/octet-stream') + ';base64,' + b64(b._b)); }
  abort() {}
}
class FormData {
  constructor(form, submitter) {
    this._l = [];
    if (!form) return;
    if (!(form instanceof HTMLFormElement)) throw new TypeError("parameter 1 is not of type 'HTMLFormElement'");
    for (const el of form.elements) {
      const n = el.getAttribute('name');
      if (!n || el.disabled || el.closest('datalist')) continue;
      const t = el.type;
      if (el.tagName === 'INPUT') {
        if (t === 'checkbox' || t === 'radio') { if (el.checked) this.append(n, el.value); }
        else if (t === 'submit' || t === 'image') { if (el === submitter) this.append(n, el.value); }
        else if (t === 'button' || t === 'reset') continue;
        else if (t === 'file') this.append(n, new File([], '', { type: 'application/octet-stream' }));
        else this.append(n, el.value);
      } else if (el.tagName === 'SELECT') { for (const o of el.selectedOptions) this.append(n, o.value); }
      else if (el.tagName === 'TEXTAREA') this.append(n, el.value);
      else if (el.tagName === 'BUTTON') { if (el === submitter) this.append(n, el.value); }
    }
  }
  append(k, v, fn) { this._l.push([String(k), v instanceof Blob ? v : String(v)]); }
  delete(k) { k = String(k); this._l = this._l.filter(p => p[0] !== k); }
  get(k) { k = String(k); const p = this._l.find(p => p[0] === k); return p ? p[1] : null; }
  getAll(k) { k = String(k); return this._l.filter(p => p[0] === k).map(p => p[1]); }
  has(k) { k = String(k); return this._l.some(p => p[0] === k); }
  set(k, v) { k = String(k); const i = this._l.findIndex(p => p[0] === k); const e = [k, v instanceof Blob ? v : String(v)]; if (i < 0) this._l.push(e); else { this._l[i] = e; this._l = this._l.filter((p, j) => j <= i || p[0] !== k); } }
  forEach(cb, t) { for (const [k, v] of this._l) cb.call(t, v, k, this); }
  keys() { return this._l.map(p => p[0])[Symbol.iterator](); }
  values() { return this._l.map(p => p[1])[Symbol.iterator](); }
  entries() { return this._l.map(p => [p[0], p[1]])[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
}
const serializeBody = (b) => {
  if (b === undefined || b === null) return [undefined, null];
  if (typeof b === 'string') return [b, 'text/plain;charset=UTF-8'];
  if (b instanceof URLSearchParams) return [b.toString(), 'application/x-www-form-urlencoded;charset=UTF-8'];
  if (b instanceof FormData) return [b._l.map(p => enc(p[0]) + '=' + enc(typeof p[1] === 'string' ? p[1] : '')).join('&'), 'application/x-www-form-urlencoded'];
  if (b instanceof Blob) return [b._b, b.type || null];
  if (b instanceof ArrayBuffer) return [b, null];
  if (ArrayBuffer.isView(b)) return [new Uint8Array(b.buffer, b.byteOffset, b.byteLength), null];
  if (b instanceof Document) return [b.documentElement ? b.documentElement.outerHTML : '', 'text/html;charset=UTF-8'];
  return [String(b), 'text/plain;charset=UTF-8'];
};

// --- fetch
const statusTexts = { 200: 'OK', 201: 'Created', 202: 'Accepted', 204: 'No Content', 206: 'Partial Content', 301: 'Moved Permanently', 302: 'Found',
  303: 'See Other', 304: 'Not Modified', 307: 'Temporary Redirect', 308: 'Permanent Redirect', 400: 'Bad Request', 401: 'Unauthorized',
  403: 'Forbidden', 404: 'Not Found', 405: 'Method Not Allowed', 409: 'Conflict', 410: 'Gone', 422: 'Unprocessable Entity',
  429: 'Too Many Requests', 500: 'Internal Server Error', 502: 'Bad Gateway', 503: 'Service Unavailable', 504: 'Gateway Timeout' };
const charsetOf = (ct) => { const m = /charset=["']?([^;"'\s]+)/i.exec(ct || ''); return m ? m[1].toLowerCase() : 'utf-8'; };
class Headers {
  constructor(init) {
    this._m = new Map();
    if (init instanceof Headers) init.forEach((v, k) => this.append(k, v));
    else if (init && typeof init === 'object') {
      if (typeof init[Symbol.iterator] === 'function') for (const p of init) this.append(p[0], p[1]);
      else for (const k of Object.keys(init)) this.append(k, init[k]);
    }
  }
  append(k, v) { k = String(k).toLowerCase(); v = String(v).trim(); const o = this._m.get(k); this._m.set(k, o !== undefined ? o + ', ' + v : v); }
  set(k, v) { this._m.set(String(k).toLowerCase(), String(v).trim()); }
  get(k) { const v = this._m.get(String(k).toLowerCase()); return v === undefined ? null : v; }
  has(k) { return this._m.has(String(k).toLowerCase()); }
  delete(k) { this._m.delete(String(k).toLowerCase()); }
  forEach(cb, t) { for (const [k, v] of this.entries()) cb.call(t, v, k, this); }
  entries() { return [...this._m.entries()].sort((a, b) => a[0] < b[0] ? -1 : 1)[Symbol.iterator](); }
  keys() { return [...this._m.keys()].sort()[Symbol.iterator](); }
  values() { return [...this.entries()].map(p => p[1])[Symbol.iterator](); }
  [Symbol.iterator]() { return this.entries(); }
  getSetCookie() { return []; }
}
class Body {
  _take() {
    if (this.bodyUsed) return Promise.reject(new TypeError('Body has already been consumed.'));
    this.bodyUsed = true;
    return Promise.resolve(this._b || new Uint8Array(0));
  }
  text() { return this._take().then(b => G.utf8Decode(b, charsetOf(this.headers.get('content-type')))); }
  json() { return this.text().then(t => JSON.parse(t)); }
  arrayBuffer() { return this._take().then(b => b.slice().buffer); }
  bytes() { return this._take().then(b => b.slice()); }
  blob() { return this._take().then(b => { const r = new Blob([], { type: this.headers.get('content-type') || '' }); r._b = b; return r; }); }
  formData() { return this.text().then(t => { const f = new FormData(); for (const [k, v] of new URLSearchParams(t)) f.append(k, v); return f; }); }
  get body() { return null; }
}
class Request extends Body {
  constructor(input, init) {
    super(); init = init || {};
    if (input instanceof Request) { Object.assign(this, { url: input.url, method: input.method, headers: new Headers(input.headers), _body: input._body, signal: input.signal, credentials: input.credentials, mode: input.mode }); }
    else { const u = G.resolve(String(input instanceof URL ? input.href : input)); if (!u) throw new TypeError('Failed to parse URL from ' + input); this.url = u; this.method = 'GET'; this.headers = new Headers(); this._body = undefined; this.signal = null; this.credentials = 'same-origin'; this.mode = 'cors'; }
    if (init.method) this.method = String(init.method).toUpperCase();
    if (init.headers) this.headers = new Headers(init.headers);
    if (init.body !== undefined) this._body = init.body;
    if (init.signal !== undefined) this.signal = init.signal;
    if (init.credentials) this.credentials = init.credentials;
    if (init.mode) this.mode = init.mode;
    this.cache = init.cache || 'default'; this.redirect = init.redirect || 'follow'; this.referrer = 'about:client';
    this.integrity = init.integrity || ''; this.keepalive = !!init.keepalive; this.bodyUsed = false;
    const sb = serializeBody(this._body); this._b = typeof sb[0] === 'string' ? G.utf8Encode(sb[0]) : sb[0] ? toBytes(sb[0]) : null;
    if ((this.method === 'GET' || this.method === 'HEAD') && this._body != null) throw new TypeError('Request with GET/HEAD method cannot have body.');
  }
  clone() { return new Request(this); }
}
class Response extends Body {
  constructor(body, init) {
    super(); init = init || {};
    const sb = serializeBody(body);
    this._b = sb[0] === undefined ? null : typeof sb[0] === 'string' ? G.utf8Encode(sb[0]) : toBytes(sb[0]);
    this.status = init.status === undefined ? 200 : init.status | 0;
    this.statusText = init.statusText === undefined ? (statusTexts[this.status] || '') : String(init.statusText);
    this.headers = new Headers(init.headers);
    if (sb[1] && !this.headers.has('content-type')) this.headers.set('content-type', sb[1]);
    this.url = ''; this.redirected = false; this.type = 'basic'; this.bodyUsed = false;
  }
  get ok() { return this.status >= 200 && this.status < 300; }
  clone() { const r = new Response(null, { status: this.status, statusText: this.statusText, headers: this.headers }); r._b = this._b; r.url = this.url; return r; }
  static json(d, init) { const r = new Response(JSON.stringify(d), init); r.headers.set('content-type', 'application/json'); return r; }
  static error() { const r = new Response(null, { status: 0 }); r.type = 'error'; return r; }
  static redirect(u, s) { return new Response(null, { status: s || 302, headers: { location: String(u) } }); }
}
const fetch = (input, init) => new Promise((resolve, reject) => {
  let req;
  try { req = new Request(input, init); } catch (e) { reject(e); return; }
  const sig = req.signal;
  if (sig && sig.aborted) { reject(sig.reason); return; }
  const hdrs = [];
  req.headers.forEach((v, k) => hdrs.push([k, v]));
  const sb = serializeBody(req._body);
  if (sb[1] && !req.headers.has('content-type')) hdrs.push(['content-type', sb[1]]);
  let done = false;
  const id = G.fetch(req.method, req.url, hdrs, sb[0], (status, url, headers, buf, err) => {
    if (done) return; done = true;
    if (err !== null) { reject(new TypeError('Failed to fetch')); return; }
    const r = new Response(null, { status, headers });
    r._b = new Uint8Array(buf); r.url = url || req.url; r.redirected = !!url && url !== req.url;
    resolve(r);
  });
  if (id < 0) { done = true; reject(new TypeError('Failed to fetch')); return; }
  if (sig) sig.addEventListener('abort', () => { if (done) return; done = true; G.abortFetch(id); reject(sig.reason); }, { once: true });
});

// --- XMLHttpRequest (zawsze asynchroniczny)
class XMLHttpRequestEventTarget extends EventTarget {}
class XMLHttpRequest extends XMLHttpRequestEventTarget {
  constructor() {
    super();
    Object.assign(this, { readyState: 0, status: 0, statusText: '', responseText: '', response: '', responseType: '', responseURL: '',
      responseXML: null, timeout: 0, withCredentials: false, upload: new XMLHttpRequestEventTarget(), _h: [], _rh: null, _id: 0 });
  }
  _set(s) { this.readyState = s; fire(this, 'readystatechange'); }
  _end(type) { if (this._tt) { clearTimeout(this._tt); this._tt = 0; } this._set(4); fire(this, type, ProgressEvent); fire(this, 'loadend', ProgressEvent); }
  open(m, u) {
    if (this._id) { G.abortFetch(this._id); this._id = 0; }
    const abs = G.resolve(String(u)); if (!abs) throw new DOMException('Invalid URL', 'SyntaxError');
    this._m = String(m).toUpperCase(); this._u = abs; this._h = []; this._rh = null;
    this.status = 0; this.response = ''; this.responseText = ''; this._sent = false;
    this._set(1);
  }
  setRequestHeader(k, v) {
    if (this.readyState !== 1 || this._sent) throw new DOMException('The object\'s state must be OPENED.', 'InvalidStateError');
    this._h.push([String(k), String(v)]);
  }
  send(body) {
    if (this.readyState !== 1 || this._sent) throw new DOMException('The object\'s state must be OPENED.', 'InvalidStateError');
    this._sent = true;
    const sb = serializeBody(this._m === 'GET' || this._m === 'HEAD' ? null : body);
    if (sb[1] && !this._h.some(h => h[0].toLowerCase() === 'content-type')) this._h.push(['content-type', sb[1]]);
    fire(this, 'loadstart', ProgressEvent);
    this._id = G.fetch(this._m, this._u, this._h, sb[0], (status, url, headers, buf, err) => {
      this._id = 0;
      if (err !== null) { this.status = 0; this._end('error'); return; }
      this.status = status; this.statusText = statusTexts[status] || ''; this.responseURL = url || this._u; this._rh = headers;
      this._set(2);
      const ct = this.getResponseHeader('content-type') || '';
      const rt = this.responseType;
      if (rt === 'arraybuffer') this.response = buf;
      else if (rt === 'blob') { const b = new Blob([], { type: ct }); b._b = new Uint8Array(buf); this.response = b; }
      else {
        const text = G.utf8Decode(buf, charsetOf(ct));
        if (rt === 'json') { try { this.response = JSON.parse(text); } catch (e) { this.response = null; } }
        else if (rt === 'document') { this.response = this.responseXML = G.parseDocument(text); }
        else { this.responseText = text; this.response = text; }
      }
      this._set(3);
      this._end('load');
    });
    if (this._id < 0) { this._id = 0; setTimeout(() => { this.status = 0; this._end('error'); }, 0); return; }
    if (this.timeout > 0) this._tt = setTimeout(() => { if (this._id) { G.abortFetch(this._id); this._id = 0; this._end('timeout'); } }, this.timeout);
  }
  abort() {
    if (this._id) { G.abortFetch(this._id); this._id = 0; this.status = 0; this._end('abort'); }
    this.readyState = 0;
  }
  getResponseHeader(n) {
    if (!this._rh) return null;
    n = String(n).toLowerCase();
    const v = this._rh.filter(h => h[0] === n).map(h => h[1]);
    return v.length ? v.join(', ') : null;
  }
  getAllResponseHeaders() { return this._rh ? this._rh.map(h => h[0] + ': ' + h[1] + '\r\n').join('') : ''; }
  overrideMimeType() {}
}
def(XMLHttpRequest, { UNSENT: 0, OPENED: 1, HEADERS_RECEIVED: 2, LOADING: 3, DONE: 4 });

// --- AbortController
class AbortSignal extends EventTarget {
  constructor() { super(); this.aborted = false; this.reason = undefined; this.onabort = null; }
  throwIfAborted() { if (this.aborted) throw this.reason; }
  static abort(r) { const c = new AbortController(); c.abort(r); return c.signal; }
  static timeout(ms) { const c = new AbortController(); setTimeout(() => c.abort(new DOMException('signal timed out', 'TimeoutError')), ms); return c.signal; }
  static any(list) { const c = new AbortController(); for (const s of list) { if (s.aborted) { c.abort(s.reason); break; } s.addEventListener('abort', () => c.abort(s.reason)); } return c.signal; }
}
class AbortController {
  constructor() { this.signal = new AbortSignal(); }
  abort(r) {
    const s = this.signal; if (s.aborted) return;
    s.aborted = true; s.reason = r === undefined ? new DOMException('signal is aborted without reason', 'AbortError') : r;
    fire(s, 'abort');
  }
}

// --- obserwatory
let moRegs = [];
class MutationObserver {
  constructor(cb) { if (typeof cb !== 'function') throw new TypeError("parameter 1 is not of type 'MutationCallback'"); this._cb = cb; this._q = []; this._s = false; }
  observe(t, o) {
    if (!(t instanceof Node)) throw new TypeError("parameter 1 is not of type 'Node'");
    o = Object.assign({}, o);
    if ((o.attributeOldValue || o.attributeFilter) && o.attributes === undefined) o.attributes = true;
    if (o.characterDataOldValue && o.characterData === undefined) o.characterData = true;
    if (!o.childList && !o.attributes && !o.characterData) throw new TypeError("The options object must set at least one of 'attributes', 'characterData', or 'childList' to true.");
    const ex = moRegs.find(r => r.mo === this && r.target === t);
    if (ex) ex.opt = o; else moRegs.push({ mo: this, target: t, opt: o });
    G.setMO(moRegs.length);
  }
  disconnect() { moRegs = moRegs.filter(r => r.mo !== this); this._q = []; G.setMO(moRegs.length); }
  takeRecords() { const q = this._q; this._q = []; return q; }
}
const mut = (type, target, name, oldValue, added, removed, prev, next) => {
  const seen = new Set();
  for (const r of moRegs) {
    const o = r.opt, mo = r.mo;
    if (seen.has(mo)) continue;
    if (r.target !== target && !(o.subtree && r.target.contains(target))) continue;
    if (type === 'childList' && !o.childList) continue;
    if (type === 'attributes' && (!o.attributes || (o.attributeFilter && !o.attributeFilter.includes(name)))) continue;
    if (type === 'characterData' && !o.characterData) continue;
    seen.add(mo);
    mo._q.push({ type, target, attributeName: name, attributeNamespace: null,
      oldValue: (type === 'attributes' && o.attributeOldValue) || (type === 'characterData' && o.characterDataOldValue) ? oldValue : null,
      addedNodes: nl(added || []), removedNodes: nl(removed || []), previousSibling: prev, nextSibling: next });
    if (!mo._s) {
      mo._s = true;
      micro(() => { mo._s = false; const q = mo.takeRecords(); if (q.length) { try { mo._cb.call(mo, q, mo); } catch (e) { report(e); } } });
    }
  }
};
const entryFor = (el, extra) => { const r = el.getBoundingClientRect(); return Object.assign({ target: el, boundingClientRect: r, time: G.now() }, extra(r)); };
class IntersectionObserver {
  constructor(cb, o) { this._cb = cb; this._t = new Set(); o = o || {}; this.root = o.root || null; this.rootMargin = o.rootMargin || '0px'; this.thresholds = [].concat(o.threshold === undefined ? 0 : o.threshold); }
  observe(el) {
    if (this._t.has(el)) return; this._t.add(el);
    setTimeout(() => {
      if (!this._t.has(el)) return;
      try { this._cb([entryFor(el, r => ({ isIntersecting: true, intersectionRatio: 1, intersectionRect: r, rootBounds: null, isVisible: true }))], this); } catch (e) { report(e); }
    }, 0);
  }
  unobserve(el) { this._t.delete(el); } disconnect() { this._t.clear(); } takeRecords() { return []; }
}
class ResizeObserver {
  constructor(cb) { this._cb = cb; this._t = new Set(); }
  observe(el) {
    if (this._t.has(el)) return; this._t.add(el);
    setTimeout(() => {
      if (!this._t.has(el)) return;
      try { this._cb([entryFor(el, r => { const s = [{ inlineSize: r.width, blockSize: r.height }]; return { contentRect: new DOMRect(0, 0, r.width, r.height), borderBoxSize: s, contentBoxSize: s, devicePixelContentBoxSize: s }; })], this); } catch (e) { report(e); }
    }, 0);
  }
  unobserve(el) { this._t.delete(el); } disconnect() { this._t.clear(); }
}
class PerformanceObserver { constructor(cb) {} observe() {} disconnect() {} takeRecords() { return []; } }
PerformanceObserver.supportedEntryTypes = [];

class DOMParser {
  parseFromString(s, type) { return G.parseDocument(String(s)); }
}
class XMLSerializer {
  serializeToString(n) { if (n.nodeType === 9) return n.documentElement ? n.documentElement.outerHTML : ''; return n.nodeType === 1 ? n.outerHTML : n.textContent; }
}
const CSS = {
  supports() { return false; },
  escape(s) {
    s = String(s); let r = '';
    for (let i = 0; i < s.length; i++) {
      const c = s[i], code = s.charCodeAt(i);
      if (code === 0) r += '�';
      else if ((code >= 1 && code <= 31) || code === 127 || (i === 0 && code >= 48 && code <= 57) || (i === 1 && code >= 48 && code <= 57 && s[0] === '-')) r += '\\' + code.toString(16) + ' ';
      else if (i === 0 && c === '-' && s.length === 1) r += '\\-';
      else if (code >= 128 || c === '-' || c === '_' || /[0-9A-Za-z]/.test(c)) r += c;
      else r += '\\' + c;
    }
    return r;
  },
};
const ceRegistry = new Map(), ceWaiting = new Map();
let ceSelCache = null;
const ceSel = () => ceSelCache || (ceSelCache = Array.from(ceRegistry.keys()).join(','));
function ceUpgrade(el) {
  const C = ceRegistry.get(String(el.tagName || '').toLowerCase());
  if (!C || el[CE_DONE]) return;
  el[CE_DONE] = true;
  ceUpgrading = el;
  try { new C(); } catch (e) { report(e); } finally { ceUpgrading = null; }
  const obs = C.observedAttributes;
  if (obs && typeof el.attributeChangedCallback === 'function')
    for (const a of Array.from(obs)) { const v = el.getAttribute(a); if (v !== null) { try { el.attributeChangedCallback(a, null, v); } catch (e) { report(e); } } }
  if (el.isConnected && typeof el.connectedCallback === 'function') { el[CE_CONN] = true; try { el.connectedCallback(); } catch (e) { report(e); } }
}
function ceVisit(el) {
  if (!el[CE_DONE]) { ceUpgrade(el); return; }
  if (!el[CE_CONN] && el.isConnected && typeof el.connectedCallback === 'function') { el[CE_CONN] = true; try { el.connectedCallback(); } catch (e) { report(e); } }
}
function ceScan(root) {
  if (!ceRegistry.size || !root || !root.isConnected) return;
  if (root.nodeType === 1 && ceRegistry.has(String(root.tagName).toLowerCase())) ceVisit(root);
  if (root.querySelectorAll) for (const el of Array.from(root.querySelectorAll(ceSel()))) ceVisit(el);
}
function ceUnscan(root) {
  if (!ceRegistry.size || !root || root.nodeType !== 1) return;
  const list = [root].concat(Array.from(root.querySelectorAll ? root.querySelectorAll(ceSel()) : []));
  for (const el of list) if (el[CE_CONN]) { el[CE_CONN] = false; if (typeof el.disconnectedCallback === 'function') { try { el.disconnectedCallback(); } catch (e) { report(e); } } }
}
const customElements = {
  define(n, c, opts) {
    n = String(n);
    if (ceRegistry.has(n)) throw new DOMException('already defined', 'NotSupportedError');
    if (typeof c !== 'function') throw new TypeError('not a constructor');
    if (opts && opts.extends) return;   // customized built-ins (is="...") are not supported
    ceRegistry.set(n, c); ceSelCache = null;
    G.setProto(n, c.prototype);
    const d = doc || G.doc(); if (d) for (const el of Array.from(d.querySelectorAll(n))) ceUpgrade(el);
    const w = ceWaiting.get(n); if (w) { w(c); ceWaiting.delete(n); }
  },
  get(n) { return ceRegistry.get(String(n)); },
  getName(c) { for (const [k, v] of ceRegistry) if (v === c) return k; return null; },
  whenDefined(n) { n = String(n); if (ceRegistry.has(n)) return NativePromise.resolve(ceRegistry.get(n)); return new NativePromise(r => ceWaiting.set(n, r)); },
  upgrade(root) { if (root && root.querySelectorAll) { if (root.nodeType === 1) ceUpgrade(root); for (const el of Array.from(root.querySelectorAll(ceSel() || 'czo-none'))) ceUpgrade(el); } },
};
// connected/disconnected/attributeChanged callbacks: wrap the DOM mutation methods
(() => {
  const owner = (proto, name) => { let p = proto; while (p && !Object.prototype.hasOwnProperty.call(p, name)) p = Object.getPrototypeOf(p); return p; };
  const wrap = (proto, name, after) => {
    const p = owner(proto, name); if (!p) return;
    const orig = p[name]; if (typeof orig !== 'function') return;
    Object.defineProperty(p, name, { value: function (...a) { const r = orig.apply(this, a); if (ceRegistry.size) after(this, a, r); return r; }, writable: true, configurable: true });
  };
  for (const m of ['appendChild', 'insertBefore', 'replaceChild']) wrap(Element.prototype, m, (self, a) => ceScan(a[0] && a[0].nodeType === 11 ? self : a[0]));
  for (const m of ['append', 'prepend', 'replaceChildren', 'insertAdjacentElement', 'insertAdjacentHTML']) wrap(Element.prototype, m, (self) => ceScan(self));
  for (const m of ['before', 'after', 'replaceWith']) wrap(Element.prototype, m, (self) => ceScan(self.parentNode));
  wrap(Element.prototype, 'removeChild', (self, a) => ceUnscan(a[0]));
  const rem = owner(Element.prototype, 'remove');
  if (rem) { const o = rem.remove; Object.defineProperty(rem, 'remove', { value: function () { const was = this.isConnected; const r = o.call(this); if (was && ceRegistry.size) ceUnscan(this); return r; }, writable: true, configurable: true }); }
  const ih = owner(Element.prototype, 'innerHTML');
  if (ih) { const d = Object.getOwnPropertyDescriptor(ih, 'innerHTML'); if (d && d.set) Object.defineProperty(ih, 'innerHTML', { get: d.get, set(v) { d.set.call(this, v); if (ceRegistry.size) ceScan(this); }, configurable: true }); }
  const attrCb = (self, name, old) => {
    if (!self[CE_DONE] || typeof self.attributeChangedCallback !== 'function') return;
    const C = ceRegistry.get(String(self.tagName).toLowerCase()); const obs = C && C.observedAttributes;
    if (!obs || !Array.from(obs).includes(name)) return;
    const nv = self.getAttribute(name);
    if (nv !== old) { try { self.attributeChangedCallback(name, old, nv); } catch (e) { report(e); } }
  };
  for (const m of ['setAttribute', 'removeAttribute', 'toggleAttribute']) {
    const p = owner(Element.prototype, m); if (!p) continue;
    const orig = p[m];
    Object.defineProperty(p, m, { value: function (n, ...rest) {
      if (!ceRegistry.size || !this[CE_DONE]) return orig.call(this, n, ...rest);
      const name = String(n).toLowerCase(), old = this.getAttribute(name);
      const r = orig.call(this, n, ...rest); attrCb(this, name, old); return r;
    }, writable: true, configurable: true });
  }
})();
class Notification extends EventTarget {
  constructor() { super(); throw new TypeError('Powiadomienia są zablokowane w CZO'); }
  static get permission() { return 'denied'; }
  static requestPermission(cb) { if (typeof cb === 'function') setTimeout(() => cb('denied'), 0); return Promise.resolve('denied'); }
}
Notification.maxActions = 0;
class WebSocket extends EventTarget { constructor() { super(); throw new DOMException('WebSocket nie jest obsługiwany w CZO', 'NotSupportedError'); } }
def(WebSocket, { CONNECTING: 0, OPEN: 1, CLOSING: 2, CLOSED: 3 });

if (typeof g.Intl === 'undefined') {
  const nf = (loc, o) => { o = o || {}; return {
    format(n) {
      n = Number(n); if (!isFinite(n)) return String(n);
      const maxF = o.maximumFractionDigits !== undefined ? o.maximumFractionDigits : (o.style === 'currency' ? 2 : 3);
      const minF = o.minimumFractionDigits !== undefined ? o.minimumFractionDigits : (o.style === 'currency' ? 2 : 0);
      let s = (o.style === 'percent' ? n * 100 : n).toFixed(maxF);
      if (s.indexOf('.') >= 0) { s = s.replace(/0+$/, ''); const fr = s.split('.')[1] || ''; if (fr.length < minF) s += '0'.repeat(minF - fr.length); s = s.replace(/\.$/, ''); }
      let [ip, fp] = s.split('.');
      if (o.useGrouping !== false) ip = ip.replace(/\B(?=(\d{3})+(?!\d))/g, ' ');
      s = fp ? ip + ',' + fp : ip;
      if (o.style === 'percent') s += ' %';
      if (o.style === 'currency') s += ' ' + (o.currency === 'PLN' || !o.currency ? 'zł' : o.currency);
      return s;
    },
    formatToParts(n) { return [{ type: 'integer', value: this.format(n) }]; },
    resolvedOptions() { return Object.assign({ locale: lang, numberingSystem: 'latn' }, o); },
  }; };
  const dtf = (loc, o) => ({
    format(d) { d = d === undefined ? new Date() : new Date(d); return o && (o.hour || o.timeStyle) && !(o.year || o.dateStyle) ? d.toLocaleTimeString() : (o && (o.hour || o.timeStyle) ? d.toLocaleString() : d.toLocaleDateString()); },
    formatToParts(d) { return [{ type: 'literal', value: this.format(d) }]; },
    formatRange(a, b) { return this.format(a) + ' – ' + this.format(b); },
    resolvedOptions() { return { locale: lang, calendar: 'gregory', numberingSystem: 'latn', timeZone: 'Europe/Warsaw' }; },
  });
  const wrapC = (f) => { const C = function (l, o) { return f(l, o); }; C.supportedLocalesOf = (l) => [].concat(l || []); return C; };
  g.Intl = {
    NumberFormat: wrapC(nf), DateTimeFormat: wrapC(dtf),
    Collator: wrapC((l, o) => ({ compare: (a, b) => String(a).localeCompare(String(b)), resolvedOptions: () => ({ locale: lang }) })),
    PluralRules: wrapC((l, o) => ({ select: (n) => (n === 1 ? 'one' : (n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 12 || n % 100 > 14)) ? 'few' : 'many'), resolvedOptions: () => ({ locale: lang }) })),
    RelativeTimeFormat: wrapC((l, o) => ({ format: (v, u) => v + ' ' + u, formatToParts: (v, u) => [{ type: 'literal', value: v + ' ' + u }] })),
    ListFormat: wrapC((l, o) => ({ format: (a) => [...a].join(', ') })),
    DisplayNames: wrapC((l, o) => ({ of: (c) => c })),
    Locale: function (t) { this.baseName = String(t); this.language = String(t).split('-')[0]; this.toString = () => String(t); },
    getCanonicalLocales: (l) => [].concat(l || []),
    supportedValuesOf: () => [],
  };
}

// ------------------------------------------------------------ globalne
doc = G.doc();
const performance = g.performance || {};
// Navigation Timing entry (web-vitals and analytics read getEntriesByType('navigation')[0])
const marks = [{ name: 'document', entryType: 'navigation', startTime: 0, duration: 0, initiatorType: 'navigation',
  type: 'navigate', redirectCount: 0, activationStart: 0, workerStart: 0, redirectStart: 0, redirectEnd: 0, fetchStart: 0,
  domainLookupStart: 0, domainLookupEnd: 0, connectStart: 0, connectEnd: 0, secureConnectionStart: 0, requestStart: 0,
  responseStart: 0, responseEnd: 0, domInteractive: 0, domContentLoadedEventStart: 0, domContentLoadedEventEnd: 0,
  domComplete: 0, loadEventStart: 0, loadEventEnd: 0, transferSize: 0, encodedBodySize: 0, decodedBodySize: 0,
  nextHopProtocol: 'h2', serverTiming: [], toJSON() { return Object.assign({}, this); } }];
def(performance, {
  mark(n, o) { const e = { name: String(n), entryType: 'mark', startTime: G.now(), duration: 0, detail: o && o.detail }; marks.push(e); return e; },
  measure(n, a, b) { const e = { name: String(n), entryType: 'measure', startTime: 0, duration: G.now(), detail: null }; marks.push(e); return e; },
  getEntries() { return marks.slice(); },
  getEntriesByType(t) { return marks.filter(m => m.entryType === t); },
  getEntriesByName(n, t) { return marks.filter(m => m.name === n && (!t || m.entryType === t)); },
  clearMarks(n) { for (let i = marks.length - 1; i >= 0; i--) if (marks[i].entryType === 'mark' && (n === undefined || marks[i].name === n)) marks.splice(i, 1); },
  clearMeasures() { for (let i = marks.length - 1; i >= 0; i--) if (marks[i].entryType === 'measure') marks.splice(i, 1); },
  clearResourceTimings() {}, setResourceTimingBufferSize() {},
  toJSON() { return { timeOrigin: this.timeOrigin }; },
  addEventListener() {}, removeEventListener() {},
});
if (!performance.now) performance.now = () => G.now();
if (!performance.timing) { const t0 = Date.now() - G.now(); performance.timing = { navigationStart: t0, fetchStart: t0, domLoading: t0, domInteractive: t0, domContentLoadedEventStart: t0, domContentLoadedEventEnd: t0, domComplete: t0, loadEventStart: t0, loadEventEnd: t0, responseStart: t0, responseEnd: t0, requestStart: t0, connectStart: t0, connectEnd: t0 }; }
if (!performance.navigation) performance.navigation = { type: 0, redirectCount: 0 };
const screenObj = {};
def(screenObj, {
  get width() { return Math.round(vp()[0]); }, get height() { return Math.round(vp()[1]); },
  get availWidth() { return Math.round(vp()[0]); }, get availHeight() { return Math.round(vp()[1]); },
  availLeft: 0, availTop: 0, colorDepth: 24, pixelDepth: 24, isExtended: false,
  orientation: { type: 'landscape-primary', angle: 0, addEventListener() {}, removeEventListener() {}, lock() { return Promise.reject(new DOMException('', 'NotSupportedError')); }, unlock() {} },
});
const visualViewport = { offsetLeft: 0, offsetTop: 0, pageLeft: 0, scale: 1, addEventListener() {}, removeEventListener() {} };
def(visualViewport, { get width() { return vp()[0]; }, get height() { return vp()[1]; }, get pageTop() { return vp()[2]; } });
const scrollToImpl = (x, y) => {
  if (x && typeof x === 'object') y = x.top;
  if (y === undefined || y === null || isNaN(+y)) return;
  G.scrollTo(+y);
};
const globals = {
  window: g, self: g, top: g, parent: g, frames: g, opener: null, closed: false, length: 0, frameElement: null, name: '', status: '',
  navigator, screen: screenObj, history, localStorage, sessionStorage, console, crypto, performance, visualViewport, customElements, CSS,
  devicePixelRatio: 1, isSecureContext: /^https:/.test(curUrl), crossOriginIsolated: false, origin: location.origin,
  EventTarget, Event, UIEvent, MouseEvent, PointerEvent, WheelEvent, KeyboardEvent, FocusEvent, InputEvent, CustomEvent, SubmitEvent,
  HashChangeEvent, PopStateEvent, ErrorEvent, ProgressEvent, MessageEvent, PageTransitionEvent, AnimationEvent, TransitionEvent,
  StorageEvent, ClipboardEvent,
  Animation, KeyframeEffect, Node, CharacterData, Text, Comment, DocumentFragment, DocumentType, CSSStyleSheet, CSSRule, CSSRuleList, Element, HTMLElement, SVGElement, Document, HTMLDocument, NodeList,
  HTMLCollection: NodeList, NamedNodeMap: NodeList, DOMTokenList, CSSStyleDeclaration, DOMRect, DOMRectReadOnly: DOMRect, Range,
  TreeWalker, NodeIterator, NodeFilter, Option, Image, Audio, Storage, MediaQueryList,
  URL, URLSearchParams, TextEncoder, TextDecoder, Blob, File, FileReader, FormData, Headers, Request, Response, fetch,
  XMLHttpRequest, XMLHttpRequestEventTarget, AbortController, AbortSignal, MutationObserver, IntersectionObserver, ResizeObserver,
  PerformanceObserver, DOMParser, XMLSerializer, Notification, WebSocket,
  setTimeout, setInterval, clearTimeout, clearInterval: clearTimeout, queueMicrotask,
  requestAnimationFrame: (cb) => G.raf(cb), cancelAnimationFrame: (id) => G.cancelRaf(id),
  requestIdleCallback: (cb, o) => setTimeout(() => { const t0 = G.now(); cb({ didTimeout: false, timeRemaining: () => Math.max(0, 50 - (G.now() - t0)) }); }, 1),
  cancelIdleCallback: clearTimeout,
  getComputedStyle, matchMedia: (q) => new MediaQueryList(q),
  alert: (m) => { G.alert(m === undefined ? '' : String(m)); },
  confirm: (m) => G.confirm(m === undefined ? '' : String(m)),
  prompt: () => null, print() {}, stop() {}, focus() {}, blur() {}, close() {}, moveTo() {}, resizeTo() {}, moveBy() {}, resizeBy() {},
  open: (u) => { if (u !== undefined && u !== '') G.open(String(u)); return null; },
  postMessage: (data, o) => { setTimeout(() => fireTrusted(g, 'message', MessageEvent, { data, origin: location.origin, source: g }), 0); },
  getSelection: () => selection,
  scrollTo: scrollToImpl, scroll: scrollToImpl,
  scrollBy: (x, y) => { if (x && typeof x === 'object') y = x.top; G.scrollTo(vp()[2] + (+y || 0)); },
  structuredClone: (v) => v === undefined ? undefined : JSON.parse(JSON.stringify(v)),
  reportError: report2,
  event: undefined,
  onload: null, onerror: null,
};
for (const n of Object.keys(elementClasses)) globals[n] = elementClasses[n];
for (const k of Object.keys(globals)) Object.defineProperty(g, k, { value: globals[k], writable: true, configurable: true, enumerable: false });
for (const k of ['addEventListener', 'removeEventListener', 'dispatchEvent'])
  Object.defineProperty(g, k, { value: EventTarget.prototype[k], writable: true, configurable: true });
const ro = { document: doc };
Object.defineProperty(g, 'document', { get() { return doc; }, configurable: false });
Object.defineProperty(g, 'location', { get() { return location; }, set(v) { location.href = v; }, configurable: false });
const dims = { innerWidth: () => vp()[0], innerHeight: () => vp()[1], outerWidth: () => vp()[0], outerHeight: () => vp()[1] + 80,
  scrollX: () => 0, scrollY: () => vp()[2], pageXOffset: () => 0, pageYOffset: () => vp()[2], screenX: () => 0, screenY: () => 0,
  screenLeft: () => 0, screenTop: () => 0 };
for (const k of Object.keys(dims)) Object.defineProperty(g, k, { get: dims[k], set(v) {}, configurable: true });
Object.defineProperty(g, Symbol.toStringTag, { value: 'Window', configurable: true });
delete g.WebAssembly;

// ------------------------------------------------------------ haki dla C++
let lastW = vp()[0], lastH = vp()[1];
return {
  fire(target, type, ctor, init) {
    if (type === '__pendingChange') { if (pendingChange && pendingChange !== target) flushChange(target); pendingChange = target; return false; }
    if (type === 'submit') flushChange(null);
    if (type === 'keydown' || type === 'keyup' || type === 'keypress') { init.keyCode = init.which = keyCodes[init.key] || (init.key && init.key.length === 1 ? init.key.toUpperCase().charCodeAt(0) : 0); init.code = init.key && init.key.length === 1 ? 'Key' + init.key.toUpperCase() : init.key; }
    if (type === 'resize' && target === g) {
      const [w, h] = vp();
      if (w !== lastW || h !== lastH) { lastW = w; lastH = h; for (const m of mqls) { const now = m.matches; if (now !== m._m) { m._m = now; fireTrusted(m, 'change', Event, { matches: now, media: m.media }); } } }
    }
    const C = evCtors[ctor] || Event;
    const ev = new C(type, init);
    if (type === 'change' && C === Event) { ev.matches = init.matches; }
    ev.isTrusted = true;
    return dispatch(target, ev);
  },
  mut,
  ready(state) {
    readyState = state;
    fireTrusted(doc, 'readystatechange');
    if (state === 'interactive') fireTrusted(doc, 'DOMContentLoaded', Event, { bubbles: true });
    if (state === 'complete') {
      fireTrusted(g, 'load');
      fireTrusted(g, 'pageshow', PageTransitionEvent, { persisted: false });
      if (/#./.test(curUrl)) scrollToFragment(new URL(curUrl).hash);
    }
  },
  click(t, x, y) {
    const el = t.nodeType === 1 ? t : t.parentElement || t;
    flushChange(el);
    const sy = vp()[2];
    const base = { bubbles: true, cancelable: true, composed: true, clientX: x, clientY: y, pageX: x, pageY: y + sy, screenX: x, screenY: y, button: 0, buttons: 1, detail: 1, view: g };
    fireTrusted(t, 'pointerdown', PointerEvent, base);
    fireTrusted(t, 'mousedown', MouseEvent, base);
    const f = el.closest ? el.closest('a[href],button,input,select,textarea,[tabindex],label') : null;
    focusEl(f && f.isConnected ? f : null);
    const up = Object.assign({}, base, { buttons: 0 });
    fireTrusted(t, 'pointerup', PointerEvent, up);
    fireTrusted(t, 'mouseup', MouseEvent, up);
    const prevented = fireTrusted(t, 'click', MouseEvent, up);
    if (!prevented && el.closest) {
      const a = el.closest('a[href]');
      if (a && /^\s*javascript:/i.test(a.getAttribute('href'))) { runJsUrl(a.getAttribute('href')); return true; }
    }
    return prevented;
  },
};
}))JS";

}  // namespace jsi
}  // namespace gm
