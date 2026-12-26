import { Param, type ParamInfo } from './host';

/** Stands in for the plugin in a browser: the same calls, a test tone always on. */
export function installMock(): void {
  const infos: Omit<ParamInfo, 'id'>[] = [
    { name: 'Drive', type: 'float', min: 0, max: 36, default: 12 },
    { name: 'Cutoff', type: 'float', min: 40, max: 18000, default: 8000 },
    { name: 'Resonance', type: 'float', min: 0, max: 100, default: 20 },
    { name: 'Mix', type: 'float', min: 0, max: 100, default: 100 },
    { name: 'Output', type: 'float', min: -36, max: 6, default: -6 },
    { name: 'Mode', type: 'enum', min: 0, max: 2, default: 0 },
    { name: 'Test tone', type: 'bool', min: 0, max: 1, default: 1 },
  ];
  const values = infos.map((p) => (p.default - p.min) / (p.max - p.min));
  values[Param.Cutoff] = Math.log(8000 / 40) / Math.log(18000 / 40);

  window.IPlugSendMsg = (m) => {
    console.log(m);
    if (m.msg === 'SPVFUI') values[m.paramIdx] = m.value;
  };
  const json = JSON.stringify({ id: 'params', params: infos.map((p, id) => ({ id, ...p })) });
  window.SAMFD(-1, json.length, btoa(json));
  values.forEach((v, i) => window.SPVFD(i, v));

  const shapes = [Math.tanh, (x: number) => Math.max(-1, Math.min(1, x)), Math.sin];
  setInterval(() => {
    const amp = (db: number) => 10 ** (db / 20);
    const data = new Float32Array(256);
    for (let i = 0; i < 128; i++) {
      const x = values[Param.Tone] > 0.5 ? 0.5 * Math.sin((i / 128) * Math.PI * 4.4) : 0;
      const wet = shapes[Math.round(values[Param.Mode] * 2)](x * amp(values[Param.Drive] * 36));
      data[i] = x;
      data[128 + i] = (x + values[Param.Mix] * (wet - x)) * amp(values[Param.Output] * 42 - 36);
    }
    window.SAMFD(0, data.byteLength, btoa(String.fromCharCode(...new Uint8Array(data.buffer))));
  }, 33);

  new EventSource('/esbuild').addEventListener('change', () => location.reload());
}
