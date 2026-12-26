// An app's waveform, drawn as its page does it: on every frame while a
// hit flashes, which at 16ths is always. With 32 steps and a moving light.
const $ = (id) => document.getElementById(id);
const CSS = { '--hot': '#ff6b3d', '--lit': 'rgba(255, 107, 61, 0.14)', '--wave': '#1c8ea3', '--wave-peak': '#a6f1f8',
  '--wave-hit': '#ff6b3d', '--wave-hit-peak': '#ffc2a8', '--flash': '#ffc2a8' };

// Made-up audio: 40 decaying hits.
const ONCE = globalThis.WAVE_ONCE ?? true;   // false: as main.ts does it
const COLS = 1024, ROWS = 48, SLICES = 40, LENGTH = 355968;
let seed = 1;
const random = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
const kit = { length: LENGTH, specRows: ROWS, peaks: [], spec: new Uint8Array(COLS * ROWS),
  slices: Array.from({ length: SLICES }, (_, i) => [Math.floor(i * LENGTH / SLICES), Math.floor((i + 1) * LENGTH / SLICES)]) };
for (let c = 0; c < COLS; c++) {
  const level = Math.exp(-(c * SLICES / COLS % 1) * 3) * (0.6 + 0.4 * random());
  kit.peaks.push(-level * (0.7 + 0.3 * random()), level);
  for (let r = 0; r < ROWS; r++) kit.spec[c * ROWS + r] = Math.max(0, 255 * level * (1 - r / ROWS) * (0.6 + 0.4 * random()));
}
const viz = { slice: -1, step: -1 };
const FLASH_MS = 180;
let hitAt = 0;

// From web/jungle/main.ts, less its types and page state.
let spectrumCache = null;
const SPECTRUM_PALETTE = [[13, 19, 54], [24, 90, 140], [63, 214, 232], [220, 240, 255], [255, 140, 80]];

function spectrogram(k, w, h) {
    if (!k.spec || !k.specRows) return null;
    if (spectrumCache && spectrumCache.kit === k && spectrumCache.w === w && spectrumCache.h === h) return spectrumCache.canvas;
    const rows = k.specRows, bytes = k.spec;
    const cols = bytes.length / rows;
    if (cols !== k.peaks.length / 2) return null;
    const palette = Array.from({ length: 256 }, (_, v) => {
        const x = v / 255 * (SPECTRUM_PALETTE.length - 1), i = Math.min(SPECTRUM_PALETTE.length - 2, Math.floor(x)), f = x - i;
        return SPECTRUM_PALETTE[i].map((c, ch) => Math.round(c + (SPECTRUM_PALETTE[i + 1][ch] - c) * f));
    });
    const canvas = document.createElement('canvas');
    canvas.width = w;
    canvas.height = h;
    const g = canvas.getContext('2d');
    const image = g.createImageData(w, h), px = image.data, mid = h / 2;
    for (let x = 0; x < w; x++) {
        const c = Math.min(cols - 1, Math.floor(x / w * cols));
        const reach = Math.max(Math.abs(k.peaks[c * 2]), k.peaks[c * 2 + 1]) * mid || 1;
        for (let y = 0; y < h; y++) {
            const r = Math.min(rows - 1, Math.floor(Math.abs(y + 0.5 - mid) / reach * rows));
            const [cr, cg, cb] = palette[bytes[c * rows + r]];
            const o = (y * w + x) * 4;
            px[o] = cr;
            px[o + 1] = cg;
            px[o + 2] = cb;
            px[o + 3] = 255;
        }
    }
    g.putImageData(image, 0, 0);
    spectrumCache = { kit: k, w, h, canvas };
    return canvas;
}

// The outline costs the same however it is filled, so do it once: the whole wave
// and the lit one go to canvases of their own, and a frame only copies them.
let waves = null;
function drawnWaves(w, h, wave, lit) {
    if (waves && waves.w === w && waves.h === h) return waves;
    const cols = kit.peaks.length / 2;
    const outline = new Path2D();
    const px = (c) => (c + 0.5) / cols * w;
    const py = (v) => h / 2 - v * h / 2;
    const half = devicePixelRatio / 2; // silence still shows a hairline
    outline.moveTo(0, py(kit.peaks[1]) - half);
    for (let c = 0; c < cols; c++) outline.lineTo(px(c), py(kit.peaks[c * 2 + 1]) - half);
    outline.lineTo(w, py(kit.peaks[cols * 2 - 1]) - half);
    outline.lineTo(w, py(kit.peaks[cols * 2 - 2]) + half);
    for (let c = cols - 1; c >= 0; c--) outline.lineTo(px(c), py(kit.peaks[c * 2]) + half);
    outline.lineTo(0, py(kit.peaks[0]) + half);
    outline.closePath();
    const spectrum = spectrogram(kit, w, h);
    const make = (isLit) => {
        const canvas = document.createElement('canvas');
        canvas.width = w;
        canvas.height = h;
        const g = canvas.getContext('2d');
        g.clip(outline);
        g.drawImage(spectrum, 0, 0);
        if (isLit) {
            g.globalAlpha = 0.35;
            g.fillStyle = lit;
            g.fillRect(0, 0, w, h);
        }
        return canvas;
    };
    return waves = { w, h, plain: make(false), lit: make(true) };
}

function drawWave() {
    const canvas = $('wave');
    const w = canvas.width = canvas.clientWidth * devicePixelRatio;
    const h = canvas.height = canvas.clientHeight * devicePixelRatio;
    const g = canvas.getContext('2d');
    g.clearRect(0, 0, w, h);
    const cols = kit.peaks.length / 2;
    // The playing slice, lit, with a tape head at its start trailing into it
    const s = viz.slice >= 0 && viz.slice < kit.slices.length ? kit.slices[viz.slice] : null;
    const hot = CSS['--hot'];
    if (s) {
        const x0 = s[0] / kit.length * w, sw = (s[1] - s[0]) / kit.length * w;
        g.fillStyle = CSS['--lit'];
        g.fillRect(x0, 0, sw, h);
        const trail = Math.min(sw, 24 * devicePixelRatio);
        const fade = g.createLinearGradient(x0, 0, x0 + trail, 0);
        fade.addColorStop(0, hot);
        fade.addColorStop(1, 'transparent');
        g.globalAlpha = 0.45;
        g.fillStyle = fade;
        g.fillRect(x0, 0, trail, h);
        g.globalAlpha = 1;
    }
    // Lighter toward the peaks; the playing slice in the 'now' color
    const shade = (center, peak) => {
        const grad = g.createLinearGradient(0, 0, 0, h);
        grad.addColorStop(0, peak);
        grad.addColorStop(0.5, center);
        grad.addColorStop(1, peak);
        return grad;
    };
    const wave = shade(CSS['--wave'], CSS['--wave-peak']);
    const lit = shade(CSS['--wave-hit'], CSS['--wave-hit-peak']);
    // One filled outline through the columns' centres, out along the peaks and
    // back along the troughs, so the canvas antialiases its edges (bars per
    // column stair-step); the playing slice drawn again over it, clipped
    if (ONCE) {
        const drawn = drawnWaves(w, h, wave, lit);
        g.drawImage(drawn.plain, 0, 0);
        if (s) {
            const x0 = Math.round(s[0] / kit.length * w), sw = Math.round(s[1] / kit.length * w) - x0;
            g.drawImage(drawn.lit, x0, 0, sw, h, x0, 0, sw, h);
        }
    } else {
        const outline = new Path2D();
        const px = (c) => (c + 0.5) / cols * w;
        const py = (v) => h / 2 - v * h / 2;
        const half = devicePixelRatio / 2; // silence still shows a hairline
        outline.moveTo(0, py(kit.peaks[1]) - half);
        for (let c = 0; c < cols; c++) outline.lineTo(px(c), py(kit.peaks[c * 2 + 1]) - half);
        outline.lineTo(w, py(kit.peaks[cols * 2 - 1]) - half);
        outline.lineTo(w, py(kit.peaks[cols * 2 - 2]) + half);
        for (let c = cols - 1; c >= 0; c--) outline.lineTo(px(c), py(kit.peaks[c * 2]) + half);
        outline.lineTo(0, py(kit.peaks[0]) + half);
        outline.closePath();
        const spectrum = spectrogram(kit, w, h);
        g.save();
        g.clip(outline);
        if (spectrum) {
            g.drawImage(spectrum, 0, 0);
        } else {
            g.fillStyle = wave;
            g.fillRect(0, 0, w, h);
        }
        if (s) {
            // The playing slice: its wave lit (the spectrogram under a wash of it)
            g.beginPath();
            g.rect(s[0] / kit.length * w, 0, (s[1] - s[0]) / kit.length * w, h);
            g.clip();
            g.globalAlpha = spectrum ? 0.35 : 1;
            g.fillStyle = lit;
            g.fillRect(0, 0, w, h);
        }
        g.restore();
    }

    g.font = `${10 * devicePixelRatio}px DSEG14, monospace`;
    kit.slices.forEach(([start], i) => {
        const x = start / kit.length * w;
        g.fillStyle = hot;
        g.fillText(String(i + 1), x + 3 * devicePixelRatio, 12 * devicePixelRatio);
        g.fillRect(x, 0, devicePixelRatio, h);
        if (i === viz.slice) {
            // The hit flashes its cut line yellow, fading over FLASH_MS
            const flash = 1 - (performance.now() - hitAt) / FLASH_MS;
            g.fillStyle = CSS['--flash'];
            g.globalAlpha = Math.max(0.6, flash);
            g.fillRect(x - devicePixelRatio / 2, 0, 2 * devicePixelRatio, h);
            g.globalAlpha = 1;
        }
    });
}


const cells = Array.from({ length: 32 }, (_, i) => {
  const cell = document.createElement('div');
  cell.className = 'step' + (i % 3 ? ' on' : '');
  cell.textContent = i % 3 ? String(i + 1) : '';
  $(i < 16 ? 'row1' : 'row2').appendChild(cell);
  return cell;
});
let next = 0;
function frame(now) {
  if (now >= next) {
    next = Math.max(next + 93.75, now);
    cells[viz.step]?.classList.remove('now');
    viz.step = (viz.step + 1) % 32;
    viz.slice = viz.step;
    cells[viz.step].classList.add('now');
    hitAt = performance.now();
  }
  drawWave();
  requestAnimationFrame(frame);
}
function toggle() { requestAnimationFrame(frame); }
