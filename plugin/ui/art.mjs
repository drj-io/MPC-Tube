#!/usr/bin/env node
// Draws the plugin pages' pictures into ../skins and the browser tile into ../browser_images.
// Needs Google Chrome and puppeteer-core (PUPPETEER_FROM, as in clips/neon-night/render.mjs).
import { createRequire } from 'node:module';
import { readFileSync, mkdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
const puppeteer = createRequire(process.env.PUPPETEER_FROM || import.meta.url)('puppeteer-core');
const at = (p) => fileURLToPath(new URL(p, import.meta.url));
const L = JSON.parse(readFileSync(at('layout.json')));
for (const page of ['pads', 'videos']) L[page].buttons.push(...L.both.buttons);
const skins = at('../skins/'), tiles = at('../browser_images/');
mkdirSync(skins, { recursive: true }); mkdirSync(tiles, { recursive: true });
const b = await puppeteer.launch({ headless: true, executablePath: process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' });
const p = await b.newPage();
await p.setViewport({ width: 1280, height: 1900 });
await p.goto(new URL('page.html', import.meta.url).href);
await p.evaluate((L) => {
  const put = (page, cls, box, html = '', id) => {
    const e = document.createElement('div'); e.className = cls; e.innerHTML = html;
    e.style.cssText = `left:${box[0]}px;top:${box[1]}px;width:${box[2]}px;height:${box[3]}px`;
    if (id) e.dataset.b = id;
    document.getElementById(page).append(e);
  };
  const c = L.pads.cards, r = L.videos.rows;
  for (let i = 0; i < c.cols * c.rows; i++) put('pads', 'slot', [c.x + (i % c.cols) * c.dx, c.y + Math.floor(i / c.cols) * c.dy, c.w, c.h]);
  for (let i = 0; i < r.count; i++) put('videos', 'line', [r.x, r.y + i * r.dy, r.w, r.h]);
  put('pads', '', [c.x, c.y, c.w, c.h], '<div class="mark"></div>', 'card');
  put('videos', '', [r.x, r.y, r.w, r.h], '<div class="mark"></div>', 'row');
  const [px, py, pw, ph] = L.preview;
  for (const page of ['pads', 'videos']) {
    put(page, 'tv', [px - 4, py - 4, pw + 8, ph + 8], 'Preview shows here');
    for (const [text, ...box] of [...L.both.captions, ...L[page].captions]) put(page, 'cap', box, text);
    for (const k of L[page].buttons) {
      const kind = k.id.replace(/\d/, '');
      put(page, '', k.box, `<div class="btn ${kind} ${/back|next/.test(kind) ? 'arrow' : ''}"><span>${k.text}</span></div>`, page + '-' + k.id);
    }
  }
  for (const [id, box] of [['hint', L.videos.hint], ['track', L.videos.slider], ['thumb', L.videos.slider]]) {
    const e = document.getElementById(id); e.style.width = box[2] + 'px'; if (id !== 'thumb') e.style.height = box[3] + 'px';
  }
}, L);
await p.evaluate(() => document.fonts.ready);
const show = (id, on) => p.evaluate((id, on) => document.querySelectorAll('[data-b]').forEach((e) => {
  e.style.visibility = e.dataset.b === id ? 'visible' : 'hidden'; e.classList.toggle('on', on);
}), id, on);
const shot = async (path, page, x, y, width, height, alone) => {
  const top = await p.evaluate((page) => document.getElementById(page).getBoundingClientRect().top, page);
  if (alone) await p.evaluate(() => document.body.classList.add('alone'));
  await p.screenshot({ path, clip: { x, y: y + top, width, height }, omitBackground: true });
  if (alone) await p.evaluate(() => document.body.classList.remove('alone'));
};
await p.addStyleTag({ content: '.alone .page{background:none}.alone .slot,.alone .line,.alone .page>.cap,.alone .tv,.alone .hair,.alone .logo{visibility:hidden}' });
for (const page of ['pads', 'videos']) {
  await show('', false);
  await shot(`${skins}${page}.png`, page, 0, 0, 1280, 628);
  for (const k of L[page].buttons) for (const on of [false, true]) {
    await show(`${page}-${k.id}`, on);
    await shot(`${skins}${page}_${k.id}_${on ? 'on' : 'off'}.png`, page, ...k.box, true);
  }
}
for (const [id, page, k] of [['card', 'pads', L.pads.cards], ['row', 'videos', L.videos.rows]]) for (const on of [false, true]) {
  await show(id, on);
  await shot(`${skins}${id}_${on ? 'on' : 'off'}.png`, page, k.x - k.glow, k.y - k.glow, k.w + 2 * k.glow, k.h + 2 * k.glow, true);
}
for (const id of ['hint', 'folder', 'film', 'up', 'track', 'thumb']) {
  await p.evaluate((id) => { const e = document.getElementById(id); Object.assign(e.style, { left: '0', top: '1450px' }); document.querySelectorAll('#hint,.icon,#track,#thumb').forEach((o) => (o.style.visibility = o === e ? 'visible' : 'hidden')); }, id);
  await (await p.$('#' + id)).screenshot({ path: `${skins}${id}.png`, omitBackground: true });
}
await p.evaluate(() => { document.querySelectorAll('#hint,.icon,#track,#thumb').forEach((o) => (o.style.visibility = 'hidden')); document.getElementById('tile').style.visibility = 'visible'; });
await (await p.$('#tile')).screenshot({ path: `${tiles}soundsmode.png`, omitBackground: true });
await b.close();
console.log('drew the pages and the tile');
