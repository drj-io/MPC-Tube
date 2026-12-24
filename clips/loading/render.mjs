#!/usr/bin/env node
// Draws the 101 loading pictures to loading.mp4 (upright, 30 fps: picture n says n percent). Needs Google Chrome, ffmpeg and puppeteer-core.
// Usage: node render.mjs [output.mp4]. Then plugin/build.sh, which puts it in the plugin's Content folder.
import { createRequire } from 'node:module';
import { spawn } from 'node:child_process';
const puppeteer = createRequire(process.env.PUPPETEER_FROM || import.meta.url)('puppeteer-core');
const out = process.argv[2] || 'loading.mp4', here = new URL('./', import.meta.url), N = 101;
const b = await puppeteer.launch({ headless: true, executablePath: process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' });
const p = await b.newPage();
p.on('pageerror', (e) => { console.error(e.message); process.exit(1); });
await p.goto(new URL('index.html', here).href);
await p.evaluate(() => document.fonts.load('600 88px Outfit'));
const shots = [];
for (let i = 0; i < N; i++) shots.push(Buffer.from((await p.evaluate((n) => { frame(n); return c.toDataURL('image/png'); }, i)).split(',')[1], 'base64'));
await b.close();
// every picture is a whole one (-g 1): each stands for itself, and the first one has to be as good as the rest
const ff = spawn('ffmpeg', ['-hide_banner', '-v', 'error', '-y', '-f', 'image2pipe', '-c:v', 'png', '-framerate', 30, '-i', '-', '-vf', 'scale=out_color_matrix=bt709:out_range=tv,format=yuv420p', '-c:v', 'libx264', '-g', '1', '-crf', '17', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', '-movflags', '+faststart', out], { stdio: ['pipe', 'inherit', 'inherit'] });
for (const s of shots) if (!ff.stdin.write(s)) await new Promise((r) => ff.stdin.once('drain', r));
ff.stdin.end();
process.exitCode = await new Promise((r) => ff.on('close', r));
if (!process.exitCode) console.log(`wrote ${out}: ${N} pictures`);
