import { host, Param, type ParamInfo } from './host';

const START = Math.PI * 0.75, SWEEP = Math.PI * 1.5;
const css = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

export interface Display {
  /** 0 to 1 in, the parameter's own value out */
  value(normalized: number, info: ParamInfo): number;
  text(value: number): string;
}

/** A knob for one parameter: drag up and down (Shift: fine), wheel, arrow
 *  keys, Home and End; a double click goes back to the default. */
export class Knob {
  readonly el = document.createElement('div');
  private canvas = document.createElement('canvas');
  private readout = document.createElement('div');
  private at = 0;
  private drag: { y: number; from: number } | null = null;

  constructor(private param: Param, private info: ParamInfo, private display: Display, private initial: number) {
    this.el.className = 'knob';
    this.el.id = `knob-${param}`;
    this.el.tabIndex = 0;
    this.el.setAttribute('role', 'slider');
    this.el.setAttribute('aria-label', info.name);
    this.el.setAttribute('aria-valuemin', String(info.min));
    this.el.setAttribute('aria-valuemax', String(info.max));
    const name = document.createElement('div');
    name.className = 'name';
    name.textContent = info.name;
    this.readout.className = 'value';
    this.el.append(name, this.canvas, this.readout);

    this.el.addEventListener('pointerdown', (e) => {
      this.el.setPointerCapture(e.pointerId);
      this.drag = { y: e.clientY, from: this.at };
      host.begin(this.param);
    });
    this.el.addEventListener('pointermove', (e) => {
      if (!this.drag) return;
      const range = e.shiftKey ? 1200 : 180;   // px for the whole way
      this.move(this.drag.from + (this.drag.y - e.clientY) / range);
      this.drag = { y: e.clientY, from: this.at };
    });
    this.el.addEventListener('lostpointercapture', () => {
      if (!this.drag) return;
      this.drag = null;
      host.end(this.param);
    });
    this.el.addEventListener('dblclick', () => this.jump(this.initial));
    this.el.addEventListener('wheel', (e) => {
      e.preventDefault();
      this.jump(this.at - Math.sign(e.deltaY) * 0.02);
    });
    this.el.addEventListener('keydown', (e) => {
      const to = ({
        ArrowUp: this.at + 0.02, ArrowRight: this.at + 0.02, ArrowDown: this.at - 0.02, ArrowLeft: this.at - 0.02,
        Home: 0, End: 1,
      } as Record<string, number>)[e.key];
      if (to === undefined) return;
      e.preventDefault();
      this.jump(to);
    });
  }

  /** From the host: shown, not sent back. */
  show(normalized: number): void {
    this.at = normalized;
    const value = this.display.value(normalized, this.info);
    this.readout.textContent = this.display.text(value);
    this.el.setAttribute('aria-valuenow', String(value));
    this.el.setAttribute('aria-valuetext', this.display.text(value));
    this.draw();
  }

  draw(): void {
    const size = 56, scale = window.devicePixelRatio || 1;
    this.canvas.width = this.canvas.height = Math.round(size * scale);
    const g = this.canvas.getContext('2d')!;
    g.scale(scale, scale);
    const c = size / 2, angle = START + SWEEP * this.at;
    const arc = (from: number, to: number, color: string) => {
      g.beginPath();
      g.arc(c, c, c - 4, from, to);
      g.strokeStyle = color;
      g.stroke();
    };
    g.lineCap = 'round';
    g.lineWidth = 4;
    arc(START, START + SWEEP, css('--line'));
    if (this.at > 0.001) arc(START, angle, css('--accent'));
    g.beginPath();
    g.arc(c, c, c - 11, 0, Math.PI * 2);
    g.fillStyle = css('--panel');
    g.fill();
    g.beginPath();
    g.moveTo(c + Math.cos(angle) * 7, c + Math.sin(angle) * 7);
    g.lineTo(c + Math.cos(angle) * (c - 14), c + Math.sin(angle) * (c - 14));
    g.lineWidth = 3;
    g.strokeStyle = css('--text');
    g.stroke();
  }

  private move(normalized: number): void {
    const to = Math.min(1, Math.max(0, normalized));
    if (to === this.at) return;
    this.show(to);
    host.set(this.param, to);
  }

  private jump(normalized: number): void {
    host.begin(this.param);
    this.move(normalized);
    host.end(this.param);
  }
}
