// The page as three files in dist/ (or the folder given): index.html, index.css
// and index.js. With --serve: in a browser, reloading on each change.
import * as esbuild from 'esbuild';
import { cpSync, mkdirSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const serve = process.argv.includes('--serve');
const out = resolve(process.argv.slice(2).find((a) => !a.startsWith('--')) ?? join(here, 'dist'));
const copy = () => {
  mkdirSync(out, { recursive: true });
  cpSync(join(here, 'index.html'), join(out, 'index.html'));
};

const options = {
  entryPoints: [join(here, 'src/index.ts'), join(here, 'index.css')],
  entryNames: '[name]',
  bundle: true,
  format: 'iife',
  target: 'es2022',
  outdir: out,
  define: { DEV: String(serve) },
  minifySyntax: true,   // drops the mock host from the plugin's build
  plugins: [{ name: 'page', setup: (b) => b.onEnd(copy) }],
};

if (serve) {
  const ctx = await esbuild.context(options);
  await ctx.watch();
  const { port } = await ctx.serve({ servedir: out });
  console.log(`http://localhost:${port}`);
} else {
  await esbuild.build(options);
}
