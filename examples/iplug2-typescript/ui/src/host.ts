/**
 * The plugin, as the page sees it: typed calls over the functions that iPlug2
 * has for a WebView. The same with a WebView, glint, or no plugin at all: then
 * mock.ts answers, for `npm run dev`.
 */

/** In the order of EParams in GlintExample.h */
export enum Param { Drive, Cutoff, Resonance, Mix, Output, Mode, Tone }

/** In the order of EMsgTags in GlintExample.h; -1 is iPlug2's own, with JSON */
export enum Msg { Json = -1, Scope = 0 }

/** What iPlug2 tells of a parameter (IParam::GetJSON) */
export interface ParamInfo {
  id: number;
  name: string;
  type: 'bool' | 'int' | 'enum' | 'float';
  min: number;
  max: number;
  default: number;
}

export type ToPlugin =
  | { msg: 'SPVFUI'; paramIdx: number; value: number }
  | { msg: 'BPCFUI' | 'EPCFUI'; paramIdx: number };

declare global {
  interface Window {
    IPlugSendMsg?: (m: ToPlugin) => void;
    SPVFD: (param: number, normalized: number) => void;
    SAMFD: (tag: number, size: number, base64: string) => void;
    SCVFD: (tag: number, normalized: number) => void;
    SCMFD: (tag: number, msg: number, size: number, base64: string) => void;
    SMMFD: (status: number, data1: number, data2: number) => void;
  }
}

export interface Handlers {
  /** Once, before the first values */
  params(infos: ParamInfo[]): void;
  /** A value from the host, 0 to 1 */
  value(param: Param, normalized: number): void;
  scope(input: Float32Array, output: Float32Array): void;
}

function bytes(base64: string): Uint8Array {
  return Uint8Array.from(atob(base64), (c) => c.charCodeAt(0));
}

/** UTF-8; glint::js has no TextDecoder */
function text(data: Uint8Array): string {
  return decodeURIComponent(Array.from(data, (b) => '%' + b.toString(16).padStart(2, '0')).join(''));
}

export function connect(on: Handlers): void {
  window.SPVFD = (param, normalized) => on.value(param, normalized);
  window.SAMFD = (tag, _size, base64) => {
    const data = bytes(base64);
    if (tag === Msg.Json) {
      const json = JSON.parse(text(data)) as { id: string; params: ParamInfo[] };
      if (json.id === 'params') on.params(json.params);
    } else if (tag === Msg.Scope) {
      const all = new Float32Array(data.buffer, 0, data.byteLength / 4);
      on.scope(all.subarray(0, all.length / 2), all.subarray(all.length / 2));
    }
  };
  // Not used by this plugin, but iPlug2 may call them
  window.SCVFD = window.SCMFD = window.SMMFD = () => {};
}

const send = (m: ToPlugin) => window.IPlugSendMsg?.(m);

/** Automation: begin() and end() go around the values of one gesture. */
export const host = {
  begin: (param: Param) => send({ msg: 'BPCFUI', paramIdx: param }),
  set: (param: Param, normalized: number) => send({ msg: 'SPVFUI', paramIdx: param, value: normalized }),
  end: (param: Param) => send({ msg: 'EPCFUI', paramIdx: param }),
  /** A whole gesture with one value */
  change(param: Param, normalized: number) {
    host.begin(param);
    host.set(param, normalized);
    host.end(param);
  },
};
