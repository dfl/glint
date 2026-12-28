import { connect, host, Param, type ParamInfo } from './host';
import { Knob, type Display } from './knob';
import { installMock } from './mock';
import { Scope } from './scope';

declare const DEV: boolean;

const MODES = ['Soft', 'Clip', 'Fold'];

const linear = (n: number, p: ParamInfo) => p.min + n * (p.max - p.min);
const db: Display = { value: linear, text: (v) => `${v.toFixed(1)} dB` };
const percent: Display = { value: linear, text: (v) => `${Math.round(v)} %` };
const hertz: Display = {
  value: (n, p) => p.min * (p.max / p.min) ** n,   // as IParam's InitFrequency
  text: (v) => (v < 1000 ? `${Math.round(v)} Hz` : `${(v / 1000).toFixed(v < 10000 ? 2 : 1)} kHz`),
};
const KNOBS: [Param, Display][] = [
  [Param.Drive, db], [Param.Cutoff, hertz], [Param.Resonance, percent], [Param.Mix, percent], [Param.Output, db],
];

const byId = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
const scope = new Scope(byId<HTMLCanvasElement>('scope'));
const knobs = new Map<Param, Knob>();

const modes = MODES.map((name, i) => {
  const button = document.createElement('button');
  button.id = `mode-${i}`;
  button.textContent = name;
  button.setAttribute('role', 'radio');
  button.tabIndex = 0;   // glint only stops at buttons that say so
  button.addEventListener('click', () => {
    showMode(i);
    host.change(Param.Mode, i / (MODES.length - 1));
  });
  return button;
});
byId('modes').append(...modes);

const tone = byId<HTMLButtonElement>('tone');
tone.addEventListener('click', () => {
  const on = tone.getAttribute('aria-pressed') !== 'true';
  showTone(on);
  host.change(Param.Tone, on ? 1 : 0);
});

function showMode(mode: number): void {
  modes.forEach((b, i) => b.setAttribute('aria-checked', String(i === mode)));
}
function showTone(on: boolean): void {
  tone.setAttribute('aria-pressed', String(on));
}

connect({
  params(infos) {
    knobs.clear();
    for (const [param, display] of KNOBS) {
      const info = infos[param];
      const initial = display === hertz
        ? Math.log(info.default / info.min) / Math.log(info.max / info.min)
        : (info.default - info.min) / (info.max - info.min);
      const knob = new Knob(param, info, display, initial);
      knob.show(initial);
      knobs.set(param, knob);
    }
    byId('knobs').replaceChildren(...[...knobs.values()].map((k) => k.el));
  },
  value(param, normalized) {
    if (param === Param.Mode) showMode(Math.round(normalized * (MODES.length - 1)));
    else if (param === Param.Tone) showTone(normalized > 0.5);
    else knobs.get(param)?.show(normalized);
  },
  scope: (input, output) => scope.show(input, output),
});

window.addEventListener('resize', () => scope.redraw());
scope.redraw();

if (DEV && !window.IPlugSendMsg) installMock();
