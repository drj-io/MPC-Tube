#!/usr/bin/env node
// Draws the Neon Night loop to neon-night.mp4 (upright, 30 fps). Needs Google Chrome, ffmpeg and puppeteer-core.
// Usage: node render.mjs [output.mp4]     then: player/convert.sh neon-night.mp4 neon-night.mpc.mp4
import { createRequire } from 'node:module';
import { readFileSync } from 'node:fs';
import { spawn } from 'node:child_process';
const puppeteer = createRequire(process.env.PUPPETEER_FROM || import.meta.url)('puppeteer-core');
const out = process.argv[2] || 'neon-night.mp4', here = new URL('./', import.meta.url), FPS = 30, N = 8 * FPS, PAGES = 4;
const logo = JSON.parse(readFileSync(new URL('../../brand/logo-paths.json', here)));
const b = await puppeteer.launch({ headless: true, executablePath: process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' });
const shots = new Array(N);
await Promise.all(Array.from({ length: PAGES }, async (_, k) => {
  const p = await b.newPage();
  p.on('pageerror', (e) => { console.error(e.message); process.exit(1); });
  await p.goto(new URL('index.html', here).href);
  await p.evaluate((l) => { LOGO = l; }, logo);
  for (let i = k; i < N; i += PAGES) shots[i] = Buffer.from((await p.evaluate((t) => { frame(t); return c.toDataURL('image/jpeg', 0.98); }, i / FPS)).split(',')[1], 'base64');
}));
await b.close();
const ff = spawn('ffmpeg', ['-hide_banner', '-v', 'error', '-y', '-f', 'image2pipe', '-c:v', 'mjpeg', '-framerate', FPS, '-i', '-', '-vf', 'scale=out_color_matrix=bt709:out_range=tv,format=yuv420p', '-c:v', 'libx264', '-crf', '14', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-movflags', '+faststart', out], { stdio: ['pipe', 'inherit', 'inherit'] });
for (const s of shots) if (!ff.stdin.write(s)) await new Promise((r) => ff.stdin.once('drain', r));
ff.stdin.end();
process.exitCode = await new Promise((r) => ff.on('close', r));
if (!process.exitCode) console.log(`wrote ${out}: ${N} frames`);
