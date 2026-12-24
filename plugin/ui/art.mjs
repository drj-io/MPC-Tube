#!/usr/bin/env node
// Draws the plugin page's pictures into ../skins and the browser tile into ../browser_images.
// Needs Google Chrome, ffmpeg, puppeteer-core (PUPPETEER_FROM, as in clips/neon-night/render.mjs) and neon-night.mp4.
import { createRequire } from 'node:module';
import { readFileSync, mkdirSync } from 'node:fs';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
const puppeteer = createRequire(process.env.PUPPETEER_FROM || import.meta.url)('puppeteer-core');
const at = (p) => fileURLToPath(new URL(p, import.meta.url));
const L = JSON.parse(readFileSync(at('layout.json')));
const skins = at('../skins/'), tiles = at('../browser_images/');
mkdirSync(skins, { recursive: true }); mkdirSync(tiles, { recursive: true });
const stills = L.stills.map((t) => 'data:image/png;base64,' + execFileSync('ffmpeg', ['-v', 'error', '-ss', String(t), '-i', at('../../clips/neon-night/neon-night.mp4'), '-frames:v', '1', '-vf', 'scale=572:-1', '-f', 'image2pipe', '-c:v', 'png', '-'], { maxBuffer: 1 << 26 }).toString('base64'));
const b = await puppeteer.launch({ headless: true, executablePath: process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' });
const p = await b.newPage();
await p.setViewport({ width: 1280, height: 760 });
await p.goto(new URL('page.html', import.meta.url).href);
await p.evaluate((L, stills) => {
  const page = document.querySelector('#page'), c = L.cards;
  const add = (id, x, y, html) => { const e = document.createElement('div'); e.dataset.b = id; e.style.cssText = `left:${x}px;top:${y}px`; e.innerHTML = html; page.append(e); return e; };
  L.scenes.forEach((s, i) => { const e = add('scene' + (i + 1), c.x + i * c.step, c.y, `<div class="card"><i></i><b>${s}</b><span></span></div>`); e.querySelector('i').style.backgroundImage = `url(${stills[i]})`; });
  for (const k of L.buttons) {
    const [x, y, w] = k.box, kind = k.id.replace(/\d/, '');
    add(k.id, x, y, `<div class="btn ${kind === 'after' ? 'seg' : kind}" style="width:${w}px">${kind === 'video' ? '<div class="lamp"></div><span></span>' : k.text}</div>`);
  }
}, L, stills);
await p.evaluate(() => document.fonts.ready);
const shot = (path, x, y, width, height) => p.screenshot({ path, clip: { x, y, width, height }, omitBackground: true });
const state = (on) => p.evaluate((on) => document.querySelectorAll('[data-b]').forEach((e) => {
  e.classList.toggle('on', on); e.style.visibility = on === null ? 'hidden' : 'visible';
  const s = e.querySelector('span'); if (s) s.textContent = e.dataset.b === 'video' ? (on ? 'Video on' : 'Video off') : on ? 'Now hit a pad' : 'Set pad';
}), on);
const c = L.cards, g = c.glow;
for (const on of [false, true]) {
  await state(on);
  const n = on ? 'on' : 'off';
  for (let i = 0; i < 4; i++) await shot(`${skins}scene${i + 1}_${n}.png`, c.x + i * c.step - g, c.y - g, c.w + 2 * g, c.h + 2 * g);
  for (const k of L.buttons) await shot(`${skins}${k.id}_${n}.png`, ...k.box);
}
await state(null);
await shot(`${skins}page.png`, 0, 0, 1280, 628);
await (await p.$('#tile')).screenshot({ path: `${tiles}soundsmode.png`, omitBackground: true });
await b.close();
console.log('drew the page and the tile');
