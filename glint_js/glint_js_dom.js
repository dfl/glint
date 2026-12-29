// DOM-like classes over the native functions in glint_js.cpp (`N`).
// Nodes are passed as integer handles; 0 means none.
(function (N, host) {
  'use strict';
  const elements = new Map();
  const wrap = (h) => {
    if (!h) return null;
    let e = elements.get(h);
    if (!e) elements.set(h, (e = new (CLASSES[N.tag(h)] ?? Element)(h)));
    return e;
  };
  const wrapAll = (hs) => hs.map(wrap);
  const kebab = (k) => (k.startsWith('--') ? k : k.replace(/[A-Z]/g, (c) => '-' + c.toLowerCase()));

  class Event {
    constructor(type, init = {}) {
      this.type = type;
      this.bubbles = false;
      this.cancelable = false;
      this.defaultPrevented = false;
      this.target = this.currentTarget = null;
      Object.assign(this, init);
    }
    preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
    stopPropagation() { this._stop = true; }
    stopImmediatePropagation() { this._stop = this._stopNow = true; }
  }
  class CustomEvent extends Event {}
  class MouseEvent extends Event {}
  class PointerEvent extends MouseEvent {}
  class KeyboardEvent extends Event {}

  class EventTarget {
    constructor() { Object.defineProperty(this, '_l', { value: new Map() }); }
    addEventListener(type, fn, opt) {
      if (!fn) return;
      const list = this._l.get(type) ?? [];
      if (list.some((l) => l.fn === fn)) return;
      if (!this._l.has(type)) { this._l.set(type, list); this._watch(type); }
      list.push({ fn, once: !!(opt && opt.once) });
    }
    removeEventListener(type, fn) {
      const list = this._l.get(type);
      const i = list ? list.findIndex((l) => l.fn === fn) : -1;
      if (i >= 0) list.splice(i, 1);
    }
    _watch() {}
    _run(ev) {
      ev.currentTarget = this;
      for (const l of [...(this._l.get(ev.type) ?? [])]) {
        if (l.once) this.removeEventListener(ev.type, l.fn);
        try {
          if (typeof l.fn === 'function') l.fn.call(this, ev); else l.fn.handleEvent(ev);
        } catch (err) { report(err); }
        if (ev._stopNow) break;
      }
    }
    _parent() { return null; }
    dispatchEvent(ev) {
      ev.target = this;
      for (let t = this; t; t = ev.bubbles ? t._parent() : null) {
        t._run(ev);
        if (ev._stop) break;
      }
      return !ev.defaultPrevented;
    }
  }

  // glint sends the pressed element every move until release, so its mouse
  // events already behave like captured pointer events.
  const ALIAS = {
    pointerdown: 'mousedown', pointerup: 'mouseup', pointermove: 'mousemove',
    pointerover: 'mouseover', pointerout: 'mouseout', pointerenter: 'mouseenter', pointerleave: 'mouseleave',
  };

  // Body, document and window share the body's native listener.
  const watched = new Set();
  const listen = (h, type) => {
    const key = h + type;
    if (watched.has(key)) return;
    watched.add(key);
    N.listen(h, ALIAS[type] ?? type, type);
  };

  class Element extends EventTarget {
    constructor(h) {
      super();
      Object.defineProperty(this, '_h', { value: h });
    }
    // One native listener per event type; it calls back with this element only,
    // glint does the bubbling.
    _watch(type) { listen(this._h, type); }
    _parent() { return this.parentElement ?? (this === document.body ? document : null); }

    get tagName() { return N.tag(this._h).toUpperCase(); }
    get nodeName() { return this.tagName; }
    get nodeType() { return 1; }
    get id() { return this.getAttribute('id') ?? ''; }
    set id(v) { this.setAttribute('id', v); }
    get className() { return this.getAttribute('class') ?? ''; }
    set className(v) { this.setAttribute('class', v); }
    get classList() {
      const el = this;
      const get = () => el.className.split(/\s+/).filter(Boolean);
      const set = (l) => { const v = l.join(' '); if (v !== el.className) el.className = v; };
      return {
        add: (...c) => set([...new Set([...get(), ...c])]),
        remove: (...c) => set(get().filter((x) => !c.includes(x))),
        contains: (c) => get().includes(c),
        toggle(c, on = !get().includes(c)) { if (on) this.add(c); else this.remove(c); return !!on; },
      };
    }
    get dataset() {
      return new Proxy({}, {
        get: (_, k) => (typeof k === 'string' ? this.getAttribute('data-' + kebab(k)) ?? undefined : undefined),
        set: (_, k, v) => (this.setAttribute('data-' + kebab(k), v), true),
        has: (_, k) => this.hasAttribute('data-' + kebab(k)),
        deleteProperty: (_, k) => (this.removeAttribute('data-' + kebab(k)), true),
      });
    }
    get style() {
      const el = this;
      const write = (k, v) => N.setStyle(el._h, k, v == null ? '' : String(v));
      const api = {
        setProperty: (k, v) => write(k, v),
        getPropertyValue: (k) => N.getStyle(el._h, k),
        removeProperty: (k) => write(k, ''),
      };
      return new Proxy(api, {
        get: (t, k) => (k in t ? t[k] : typeof k === 'string' ? t.getPropertyValue(kebab(k)) : undefined),
        set: (_, k, v) => (write(kebab(k), v), true),
      });
    }

    getAttribute(k) { return N.getAttr(this._h, k); }
    setAttribute(k, v) {
      const old = mutationObservers.size ? this.getAttribute(k) : null;
      N.setAttr(this._h, k, String(v));
      if (mutationObservers.size) attributeChanged(this, k, old);
    }
    // Not in browsers. A shader that `filter: shader(id, name)` gave the element: its params (a number, [x, y] or a
    // colour), and whether it draws frames by itself. False when the element has no shader by that id.
    setShaderParam(id, name, value) { return N.shaderParam(this._h, String(id), String(name), value); }
    setShaderAnimated(id, on) { return N.shaderAnimated(this._h, String(id), !!on); }
    removeAttribute(k) {
      const old = mutationObservers.size ? this.getAttribute(k) : null;
      N.removeAttr(this._h, k);
      if (old !== null) attributeChanged(this, k, old);
    }
    hasAttribute(k) { return this.getAttribute(k) !== null; }
    toggleAttribute(k, on = !this.hasAttribute(k)) { if (on) this.setAttribute(k, ''); else this.removeAttribute(k); return on; }

    get textContent() { return N.getText(this._h); }
    set textContent(v) { N.setText(this._h, v == null ? '' : String(v)); }
    get innerText() { return this.textContent; }
    set innerText(v) { this.textContent = v; }
    set innerHTML(v) { N.setHtml(this._h, String(v)); }

    get value() { return N.getValue(this._h); }
    set value(v) { N.setValue(this._h, String(v)); }
    get valueAsNumber() { return parseFloat(this.value); }
    get checked() { return N.getChecked(this._h); }
    set checked(v) { N.setChecked(this._h, !!v); }
    get hidden() { return this.hasAttribute('hidden'); }
    set hidden(v) { this.toggleAttribute('hidden', !!v); }

    // Vite's preload script stops here: there is nothing to preload.
    get relList() { return { supports: () => true }; }
    get disabled() { return this.hasAttribute('disabled'); }
    set disabled(v) { this.toggleAttribute('disabled', !!v); }
    get tabIndex() { return Number(this.getAttribute('tabindex') ?? -1); }
    set tabIndex(v) { this.setAttribute('tabindex', v); }

    get childElementCount() { return this.children.length; }
    get children() { return wrapAll(N.children(this._h)); }
    get firstElementChild() { return this.children[0] ?? null; }
    get lastElementChild() { return this.children.at(-1) ?? null; }
    get parentElement() { return this === document.body ? null : wrap(N.parent(this._h)); }
    get parentNode() { return this.parentElement; }
    // There are no text nodes: a sibling is the element beside it.
    _sibling(by) {
      const p = N.parent(this._h);
      if (!p) return null;
      const kids = N.children(p), i = kids.indexOf(this._h);
      return i < 0 ? null : wrap(kids[i + by] ?? 0);
    }
    get nextSibling() { return this._sibling(1); }
    get previousSibling() { return this._sibling(-1); }
    get nextElementSibling() { return this._sibling(1); }
    get previousElementSibling() { return this._sibling(-1); }
    get isConnected() { return N.connected(this._h); }
    appendChild(c) { N.insert(this._h, c._h, 0); return c; }
    insertBefore(c, ref) { N.insert(this._h, c._h, ref ? ref._h : 0); return c; }
    prepend(...cs) { for (const c of cs.reverse()) N.insert(this._h, (typeof c === 'string' ? textNode(c) : c)._h, -1); }
    insertAdjacentHTML(at, html) {
      at = at.toLowerCase();
      if (at === 'afterbegin' || at === 'beforeend') N.insertHtml(this._h, String(html), at === 'afterbegin');
      else throw new Error('insertAdjacentHTML: ' + at + ' is not supported');
    }
    append(...cs) { for (const c of cs) this.appendChild(typeof c === 'string' ? textNode(c) : c); }
    removeChild(c) { N.detach(c._h); return c; }
    remove() { N.detach(this._h); }
    replaceChildren(...cs) { for (const c of this.children) c.remove(); this.textContent = ''; this.append(...cs); }
    contains(o) { for (; o; o = o.parentElement) if (o === this) return true; return false; }

    querySelector(s) { return wrap(N.query(this._h, s, false)[0]); }
    querySelectorAll(s) { return wrapAll(N.query(this._h, s, true)); }
    matches(s) { return N.matches(this._h, s); }
    closest(s) { for (let e = this; e; e = e.parentElement) if (e.matches(s)) return e; return null; }

    getBoundingClientRect() {
      const [left, top, right, bottom] = N.rect(this._h);
      return { left, top, right, bottom, x: left, y: top, width: right - left, height: bottom - top };
    }
    get offsetWidth() { return Math.round(this.getBoundingClientRect().width); }
    get offsetHeight() { return Math.round(this.getBoundingClientRect().height); }
    get clientWidth() { return this.offsetWidth; }
    get clientHeight() { return this.offsetHeight; }

    get scrollLeft() { return N.scroll(this._h)[0]; }
    set scrollLeft(v) { N.scroll(this._h, Number(v), this.scrollTop); }
    get scrollTop() { return N.scroll(this._h)[1]; }
    set scrollTop(v) { N.scroll(this._h, this.scrollLeft, Number(v)); }
    get scrollWidth() { return Math.round(N.scroll(this._h)[2]); }
    get scrollHeight() { return Math.round(N.scroll(this._h)[3]); }
    scrollTo(x, y) { if (typeof x === 'object') ({ left: x, top: y } = x); N.scroll(this._h, x ?? this.scrollLeft, y ?? this.scrollTop); }

    // <canvas>; undefined on other elements.
    get width() { return N.canvasSize(this._h, false); }
    get height() { return N.canvasSize(this._h, true); }
    set width(v) { N.resizeCanvas(this._h, v, this.height); }
    set height(v) { N.resizeCanvas(this._h, this.width, v); }
    getContext(type) {
      if (type !== '2d') return null;
      if (!this._context) {
        const g = N.context2d(this._h);
        if (g) Object.defineProperty(g, 'canvas', { value: this });
        Object.defineProperty(this, '_context', { value: g });
      }
      return this._context;
    }

    click() {
      if (!this.disabled && this.dispatchEvent(new MouseEvent('click', { bubbles: true, cancelable: true, detail: 0 }))) N.activate(this._h);
    }
    select() { N.selectText(this._h); }
    focus() { N.focus(this._h, true); }
    blur() { N.focus(this._h, false); }
    // The pressed element gets the moves anyway; this keeps the record, and
    // hears of the release even if the page listens for no pointerup.
    setPointerCapture() { captured = this; listen(this._h, 'pointerup'); listen(N.body, 'pointerup'); }
    releasePointerCapture() { release(this); }
    hasPointerCapture() { return captured === this; }
  }
  // Attributes that are properties too.
  for (const k of ['title', 'type', 'name', 'placeholder', 'min', 'max', 'step', 'href', 'src', 'alt', 'accept'])
    Object.defineProperty(Element.prototype, k, {
      get() { return this.getAttribute(k) ?? ''; }, set(v) { this.setAttribute(k, v); }, configurable: true,
    });
  let captured = null;
  const release = (el) => {
    if (captured !== el) return;
    captured = null;
    el.dispatchEvent(new PointerEvent('lostpointercapture', { bubbles: true, pointerId: 1 }));
  };

  class HTMLInputElement extends Element {}
  class HTMLTextAreaElement extends Element {}
  class HTMLButtonElement extends Element {}
  class HTMLCanvasElement extends Element {}
  // Options are plain objects: glint draws the list itself.
  class HTMLOptionElement {
    constructor(text = '', value = text) {
      Object.defineProperty(this, '_o', { value: { text: String(text), value: String(value), hidden: false, disabled: false } });
    }
    get textContent() { return this.text; }
    set textContent(v) { this.text = v; }
    get label() { return this.text; }
    get index() { return this._list?.options.indexOf(this) ?? 0; }
    get selected() { return !!this._list && this._list.selectedIndex === this.index; }
    getAttribute(k) { return k in this._o ? String(this._o[k]) : null; }
  }
  for (const [k, as] of [['text', String], ['value', String], ['hidden', Boolean], ['disabled', Boolean]])
    Object.defineProperty(HTMLOptionElement.prototype, k, {
      get() { return this._o[k]; },
      set(v) { v = as(v); if (this._o[k] !== v) { this._o[k] = v; this._list?._sync(); } },
    });
  class HTMLOptGroupElement {
    constructor() { this.label = ''; this.children = []; }
    append(...os) { for (const o of os) { o._list = this._list; this.children.push(o); } this._list?._sync(); }
    appendChild(o) { this.append(o); return o; }
  }
  class HTMLSelectElement extends Element {
    // The markup's options, once a script asks for them.
    get _items() {
      if (this._own) return this._own;
      const [labels, values, groups] = N.getOptions(this._h), own = [];
      labels.forEach((l, i) => {
        const o = new HTMLOptionElement(l, values[i]), label = groups[i] ?? '';
        o._list = this;
        if (!label) { own.push(o); return; }
        let g = own.at(-1);
        if (g?.label !== label) { own.push((g = new HTMLOptGroupElement())); g.label = label; g._list = this; }
        g.children.push(o);
      });
      Object.defineProperty(this, '_own', { value: own, writable: true });
      return own;
    }
    _sync() {
      const all = this._items.flatMap((x) => (x.children ? x.children.map((o) => [o, x.label]) : [[x, '']]));
      N.setOptions(this._h, all.map(([o]) => o.text), all.map(([o]) => o.value), all.map(([, g]) => g),
        all.map(([o]) => o.hidden), all.map(([o]) => o.disabled));
    }
    // option, [value="x"] or both.
    querySelectorAll(s) {
      const m = /^\s*(?:option)?\s*(?:\[value=(["']?)(.*?)\1\])?\s*$/.exec(s);
      return m ? this.options.filter((o) => m[2] === undefined || o.value === m[2]) : [];
    }
    querySelector(s) { return this.querySelectorAll(s)[0] ?? null; }
    get selectedOptions() { return this.options.slice(this.selectedIndex).slice(0, this.selectedIndex < 0 ? 0 : 1); }
    get options() { return this._items.flatMap((x) => x.children ?? [x]); }
    get selectedIndex() { return N.getSelected(this._h); }
    set selectedIndex(i) { N.setSelected(this._h, i); }
    get children() { return [...this._items]; }
    append(...xs) {
      for (const x of xs) { x._list = this; for (const o of x.children ?? []) o._list = this; this._items.push(x); }
      this._sync();
    }
    appendChild(x) { this.append(x); return x; }
    add(x) { this.append(x); }
    replaceChildren(...xs) { this._items.length = 0; this.append(...xs); }
  }
  // <dialog>: shown while it has `open`; `glint-modal` marks a modal one for the
  // default style. No top layer and no ::backdrop: a modal dialog is drawn over
  // the page where its styles put it.
  const modals = [];
  class HTMLDialogElement extends Element {
    get open() { return this.hasAttribute('open'); }
    set open(v) { if (v) this.show(); else this.close(); }
    get returnValue() { return this._returnValue ?? ''; }
    set returnValue(v) { Object.defineProperty(this, '_returnValue', { value: String(v), writable: true, configurable: true }); }
    show() { this._open(false); }
    showModal() { this._open(true); }
    close(value) {
      if (!this.open) return;
      if (value !== undefined) this.returnValue = value;
      const i = modals.indexOf(this);
      if (i >= 0) modals.splice(i, 1);
      this.removeAttribute('glint-modal');
      this.removeAttribute('open');
      this.dispatchEvent(new Event('close'));
    }
    _open(modal) {
      if (this.open) return;
      if (!this._forms) {
        Object.defineProperty(this, '_forms', { value: true });
        this.addEventListener('click', (ev) => this._submit(ev));
      }
      if (modal) { this.setAttribute('glint-modal', ''); modals.push(this); }
      this.setAttribute('open', '');
      (this.querySelector('[autofocus]') ?? this.querySelector('input, select, textarea, button'))?.focus();
    }
    // A submit button of a form with method=dialog closes it with its value,
    // once the form's required fields are filled in (unless formnovalidate).
    _submit(ev) {
      const b = ev.target?.closest?.('button');
      const form = b?.closest('form');
      if (ev.defaultPrevented || !form || !this.contains(form) || (form.getAttribute('method') ?? '').toLowerCase() !== 'dialog') return;
      if ((b.getAttribute('type') ?? 'submit').toLowerCase() !== 'submit') return;
      if (!b.hasAttribute('formnovalidate') && !form.hasAttribute('novalidate')) {
        const empty = form.querySelectorAll('input[required], textarea[required], select[required]').find((f) => !f.disabled && !f.value);
        if (empty) { empty.focus(); return; }
      }
      this.close(b.getAttribute('value') ?? '');
    }
  }
  // Escape cancels the modal dialog on top, as a close request.
  const escape = (ev) => {
    const d = modals.at(-1);
    if (ev.key !== 'Escape' || !d) return;
    ev.preventDefault();
    if (d.dispatchEvent(new Event('cancel', { cancelable: true }))) d.close();
  };

  const CLASSES = { input: HTMLInputElement, textarea: HTMLTextAreaElement, button: HTMLButtonElement,
    canvas: HTMLCanvasElement, select: HTMLSelectElement, dialog: HTMLDialogElement };

  class FontFace {
    constructor(family, source) { this.family = family.replace(/^["']|["']$/g, ''); this._source = source; this.status = 'unloaded'; }
    load() {
      return (this.loaded ??= new Promise((resolve) => {
        let data = this._source;
        if (typeof data === 'string') {
          const m = /url\(\s*["']?data:[^,]*;base64,([^"')]+)/.exec(data);
          if (!m) throw new Error('FontFace: only data: URLs and buffers');
          data = Uint8Array.from(atob(m[1]), (c) => c.charCodeAt(0));
        }
        if (!N.addFont(this.family, new Uint8Array(data.buffer ?? data))) throw new Error('FontFace: ' + this.family + ' is not a font');
        this.status = 'loaded';
        resolve(this);
      }));
    }
  }

  class ImageData {
    constructor(a, b, c) {
      [this.data, this.width, this.height] = typeof a === 'number'
        ? [new Uint8ClampedArray(a * b * 4), a, b] : [a, b, c ?? a.length / 4 / b];
    }
  }
  const bytes = (d) => new Uint8Array(d.buffer, d.byteOffset, d.byteLength);
  Object.assign(N.contextProto, {
    createImageData(w, h) { return typeof w === 'number' ? new ImageData(w, h) : new ImageData(w.width, w.height); },
    getImageData(x, y, w, h) { const i = new ImageData(w, h); this._get(bytes(i.data), w, h, x, y); return i; },
    putImageData(i, x, y) { this._put(bytes(i.data), i.width, i.height, x, y); },
    drawImage(source, ...at) { this._drawImage(source._h, ...at); },
  });
  const textNode = (s) => { const e = wrap(N.create('span')); e.textContent = s; return e; };

  class Document extends EventTarget {
    // Document and window listeners hang off the body, the last bubbling stop.
    _watch(type) { listen(N.body, type); }
    get body() { return wrap(N.body); }
    // Scripts run once the document is built: there is no DOMContentLoaded.
    get readyState() { return 'complete'; }
    get documentElement() { return this.body; }
    getElementById(id) { return this.body.id === id ? this.body : this.querySelector('[id="' + id + '"]'); }
    querySelector(s) { return this.body.querySelector(s); }
    querySelectorAll(s) { return this.body.querySelectorAll(s); }
    createElement(t) {
      t = t.toLowerCase();
      if (t === 'option') return new HTMLOptionElement();
      if (t === 'optgroup') return new HTMLOptGroupElement();
      return wrap(N.create(t, false));
    }
    createElementNS(ns, t) { return ns === 'http://www.w3.org/2000/svg' ? wrap(N.create(t, true)) : this.createElement(t); }
    get activeElement() { return wrap(N.focused()) ?? this.body; }
    elementFromPoint(x, y) { return wrap(N.hit(x, y)); }
    createTextNode(s) { return textNode(String(s)); }
    hasFocus() { return N.hasFocus(); }
  }
  const document = new Document();
  document.fonts = { add(f) { f.load().catch(report); return this; }, ready: Promise.resolve() };
  const getComputedStyle = (el) => new Proxy({ getPropertyValue: (k) => N.computed(el._h, k) }, {
    get: (t, k) => t[k] ?? (typeof k === 'string' ? N.computed(el._h, kebab(k)) : undefined),
  });
  // Mouse events of a disabled control go nowhere.
  const isOff = (el) => { for (let i = 0; el && i < 4; i++, el = el.parentElement) if (el.disabled) return true; return false; };
  const win = new EventTarget();
  win._watch = (type) => listen(N.body, type);
  document._parent = () => win;

  // Native entry point for events. Returns bit 1: preventDefault, 2: stop.
  const VK = { 8: 'Backspace', 9: 'Tab', 13: 'Enter', 16: 'Shift', 17: 'Control', 18: 'Alt', 27: 'Escape', 32: ' ',
    33: 'PageUp', 34: 'PageDown', 35: 'End', 36: 'Home', 37: 'ArrowLeft', 38: 'ArrowUp', 39: 'ArrowRight', 40: 'ArrowDown', 46: 'Delete' };
  const codeOf = (vk) => (vk >= 65 && vk <= 90 ? 'Key' + String.fromCharCode(vk)
    : vk >= 48 && vk <= 57 ? 'Digit' + (vk - 48) : vk === 32 ? 'Space' : VK[vk] ?? '');
  const onNative = (h, target, type, f) => {
    const mouse = f.buttons !== undefined;
    if (mouse && f.deltaMode === undefined && isOff(wrap(target))) return 0;
    const ev = new (type.startsWith('pointer') ? PointerEvent : mouse ? MouseEvent : f.vk !== undefined ? KeyboardEvent : Event)(type, f);
    ev.target = wrap(target);
    if (f.vk !== undefined) { ev.key = VK[f.vk] ?? f.text; ev.code ??= codeOf(f.vk); }
    if (type.startsWith('pointer')) { ev.pointerId = 1; ev.pointerType = 'mouse'; ev.isPrimary = true; }
    const el = wrap(h);
    el._run(ev);
    if (h === N.body) {
      if (!ev._stop) document._run(ev);
      if (!ev._stop) win._run(ev);
    }
    if (type === 'pointerup' && captured && (captured === el || h === N.body || ev._stop)) release(captured);
    if (resizeObservers.size) sizesChanged();
    return (ev.defaultPrevented ? 1 : 0) | (ev._stop ? 2 : 0);
  };

  // Timers and frames.
  const timers = new Map();
  let nextId = 1;
  let frames = new Map();
  const addTimer = (fn, ms, args, every) => {
    ms = Math.max(every ? 1 : 0, Number(ms) || 0);
    timers.set(nextId, { fn, args, at: N.now() + ms, every: every ? ms : 0 });
    N.schedule();
    return nextId++;
  };
  const call = (fn, ...args) => { N.restart(); try { fn(...args); } catch (e) { report(e); } };
  const FRAME_MS = 1000 / 60;
  let lastFrame = -Infinity;
  const pump = () => {
    const now = N.now();
    const due = [...timers].filter(([, t]) => t.at <= now).sort((a, b) => a[1].at - b[1].at);
    for (const [id, t] of due) {
      if (!timers.has(id)) continue;
      if (t.every) t.at = Math.max(t.at + t.every, now); else timers.delete(id);
      call(t.fn, ...t.args);
    }
    if (frames.size && now - lastFrame >= FRAME_MS - 1) {
      lastFrame = now;
      const run = frames;
      frames = new Map();
      for (const [id, fn] of run) if (!run.cancelled?.has(id)) call(fn, now);
    }
    if (resizeObservers.size) sizesChanged();
  };
  const nextDelay = () => {
    if (sizesDue && !N.layoutPending()) return 0;
    let at = frames.size ? lastFrame + FRAME_MS : Infinity;
    for (const t of timers.values()) at = Math.min(at, t.at);
    return at === Infinity ? -1 : Math.max(0, at - N.now());
  };

  // The queries whose answer changed say so.
  const queries = new Set();
  class MediaQueryList extends EventTarget {
    constructor(media) { super(); this.media = media; this._was = this.matches; }
    get matches() { return N.media(this.media); }
    _watch() { queries.add(this); }
    addListener(fn) { this.addEventListener('change', fn); }
    removeListener(fn) { this.removeEventListener('change', fn); }
  }
  // The view's size: window resize.
  let viewport = N.viewport();
  const mediaChanged = () => {
    if (viewport !== (viewport = N.viewport())) win._run(new Event('resize'));
    for (const q of queries) {
      const { matches, media } = q;
      if (matches === q._was) continue;
      q._was = matches;
      q.dispatchEvent(new Event('change', { matches, media }));
    }
    if (resizeObservers.size) sizesChanged();
  };

  // ResizeObserver: sizes are compared after each pump, event and resize, once
  // the page is laid out: a layout still due waits for the frame's. The box is
  // the border box for every option (glint has no content box here).
  const resizeObservers = new Set();
  let sizesDue = false;
  class ResizeObserver {
    constructor(fn) { Object.defineProperty(this, '_fn', { value: fn }); Object.defineProperty(this, '_seen', { value: new Map() }); }
    observe(el) {
      if (this._seen.has(el)) return;
      this._seen.set(el, null);
      resizeObservers.add(this);
      sizesDue = true;
      N.schedule();
    }
    unobserve(el) { this._seen.delete(el); }
    disconnect() { this._seen.clear(); resizeObservers.delete(this); }
  }
  const sizesChanged = () => {
    if (N.layoutPending()) { sizesDue = true; return; }
    sizesDue = false;
    for (const o of [...resizeObservers]) {
      const entries = [];
      for (const [el, was] of o._seen) {
        const { width, height } = el.getBoundingClientRect();
        if (was && was.width === width && was.height === height) continue;
        o._seen.set(el, { width, height });
        const box = [{ inlineSize: width, blockSize: height }], ratio = N.pixelRatio();
        entries.push({
          target: el, borderBoxSize: box, contentBoxSize: box,
          devicePixelContentBoxSize: [{ inlineSize: width * ratio, blockSize: height * ratio }],
          contentRect: { x: 0, y: 0, left: 0, top: 0, width, height, right: width, bottom: height },
        });
      }
      if (entries.length) call(o._fn, entries, o);
    }
  };

  // MutationObserver: attribute changes made through this DOM (setAttribute,
  // className, classList, dataset, ...), delivered together after the script
  // that made them. Not childList or characterData, nor changes glint makes itself.
  const mutationObservers = new Set();
  let mutationsQueued = false;
  class MutationObserver {
    constructor(fn) {
      Object.defineProperty(this, '_fn', { value: fn });
      Object.defineProperty(this, '_targets', { value: new Map() });
      Object.defineProperty(this, '_records', { value: [], writable: true });
    }
    observe(target, o = {}) {
      this._targets.set(target, {
        attributes: o.attributes ?? (o.attributeFilter !== undefined || o.attributeOldValue !== undefined),
        filter: o.attributeFilter, old: !!o.attributeOldValue, subtree: !!o.subtree,
      });
      mutationObservers.add(this);
    }
    disconnect() { this._targets.clear(); this._records = []; mutationObservers.delete(this); }
    takeRecords() { const r = this._records; this._records = []; return r; }
  }
  const deliverMutations = () => {
    mutationsQueued = false;
    for (const mo of [...mutationObservers]) {
      const records = mo.takeRecords();
      if (records.length) call(mo._fn, records, mo);
    }
  };
  const attributeChanged = (el, name, oldValue) => {
    for (const mo of mutationObservers)
      for (const [t, o] of mo._targets) {
        if (!o.attributes || (o.filter && !o.filter.includes(name)) || (t !== el && !(o.subtree && t.contains(el)))) continue;
        mo._records.push({ type: 'attributes', target: el, attributeName: name, attributeNamespace: null,
          oldValue: o.old ? oldValue : null, addedNodes: [], removedNodes: [], previousSibling: null, nextSibling: null });
        if (!mutationsQueued) { mutationsQueued = true; Promise.resolve().then(deliverMutations); }
        break;
      }
  };

  const storage = (keys, get, set) => ({
    get length() { return keys().length; },
    key: (i) => keys()[i] ?? null,
    getItem: (k) => get(String(k)),
    setItem: (k, v) => set(String(k), String(v)),
    removeItem: (k) => set(String(k), null),
    clear() { for (const k of keys()) set(k, null); },
  });
  const session = new Map();

  class TextEncoder { get encoding() { return 'utf-8'; } encode(s = '') { return N.utf8(String(s)); } }
  class TextDecoder {
    get encoding() { return 'utf-8'; }
    decode(b) { return b ? N.fromUtf8(b.buffer ? new Uint8Array(b.buffer, b.byteOffset, b.byteLength) : new Uint8Array(b)) : ''; }
  }

  // QuickJS compares code units. This is the root collation's order for Latin
  // text: by letter, then accent, then case, small first; other signs before
  // digits before letters.
  const bare = (s) => s.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();
  const marked = (s) => s.normalize('NFD').toLowerCase();
  const rank = (c) => (c === undefined ? 0 : /\p{L}/u.test(c) ? 3 : /\p{N}/u.test(c) ? 2 : 1);
  const order = (a, b) => {
    const [x, y] = [[...a], [...b]];
    for (let i = 0; i < x.length || i < y.length; i++)
      if (x[i] !== y[i]) return (rank(x[i]) - rank(y[i])) || (x[i] < y[i] ? -1 : 1);
    return 0;
  };
  Object.defineProperty(String.prototype, 'localeCompare', {
    configurable: true, writable: true,
    value: function localeCompare(other, locales, { sensitivity = 'variant' } = {}) {
      const a = String(this), b = String(other);
      const accents = sensitivity === 'accent' || sensitivity === 'variant', cases = sensitivity === 'case' || sensitivity === 'variant';
      return Math.sign(order(bare(a), bare(b)) || (accents && order(marked(a), marked(b)))
        || (cases && -order(a.normalize('NFD'), b.normalize('NFD'))) || 0);
    },
  });

  const show = (v) => {
    if (typeof v === 'string') return v;
    if (v instanceof Error) return v + '\n' + (v.stack ?? '');
    if (v instanceof Element) return '<' + v.tagName.toLowerCase() + (v.id ? '#' + v.id : '') + '>';
    try { return JSON.stringify(v) ?? String(v); } catch { return String(v); }
  };
  const log = (level) => (...a) => N.log(level, a.map(show).join(' '));
  const report = log('error');

  const G = globalThis;
  Object.assign(G, {
    window: G, self: G, document, Event, CustomEvent, EventTarget, Element, HTMLElement: Element, SVGElement: Element, Node: Element, ImageData, host,
    MouseEvent, PointerEvent, KeyboardEvent, HTMLInputElement, HTMLTextAreaElement, HTMLButtonElement, HTMLCanvasElement,
    HTMLSelectElement, HTMLOptionElement, HTMLOptGroupElement, Option: HTMLOptionElement, FontFace, getComputedStyle,
    HTMLDialogElement, ResizeObserver, MutationObserver,
    // Who the page runs in; no device features (vibrate, MIDI, media), so
    // pages that check for them leave them out.
    navigator: { userAgent: 'Mozilla/5.0 (glint)', language: 'en-US', languages: ['en-US'], platform: '', vendor: '',
      onLine: true, cookieEnabled: false, maxTouchPoints: 0, hardwareConcurrency: 1 },
    console: { log: log('log'), info: log('log'), debug: log('log'), warn: log('warn'), error: log('error') },
    setTimeout: (fn, ms, ...a) => addTimer(fn, ms, a, false),
    setInterval: (fn, ms, ...a) => addTimer(fn, ms, a, true),
    clearTimeout: (id) => void timers.delete(id),
    clearInterval: (id) => void timers.delete(id),
    requestAnimationFrame: (fn) => { frames.set(nextId, fn); N.schedule(); return nextId++; },
    cancelAnimationFrame: (id) => void frames.delete(id),
    addEventListener: win.addEventListener.bind(win),
    removeEventListener: win.removeEventListener.bind(win),
    dispatchEvent: win.dispatchEvent.bind(win),
    scrollTo: (x, y) => document.body.scrollTo(x, y),
    matchMedia: (q) => new MediaQueryList(String(q)), TextEncoder, TextDecoder,
    localStorage: storage(() => N.stored(), N.stored, N.store),
    sessionStorage: storage(() => [...session.keys()], (k) => session.get(k) ?? null,
      (k, v) => void (v === null ? session.delete(k) : session.set(k, v))),
  });
  Object.defineProperty(G, 'devicePixelRatio', { get: () => N.pixelRatio(), configurable: true });
  for (const [k, side] of [['innerWidth', 'clientWidth'], ['innerHeight', 'clientHeight']])
    Object.defineProperty(G, k, { get: () => document.body[side], configurable: true });
  for (const [k, side] of [['scrollX', 'scrollLeft'], ['scrollY', 'scrollTop']])
    Object.defineProperty(G, k, { get: () => document.body[side], configurable: true });
  G.performance ??= { now: () => N.now() };
  document.addEventListener('keydown', escape);

  return { onNative, pump, nextDelay, mediaChanged, drop: (hs) => { for (const h of hs) elements.delete(h); } };
})
