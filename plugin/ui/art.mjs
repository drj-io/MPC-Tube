#!/usr/bin/env node
// Draws the plugin pages' pictures into ../skins and the browser tile into ../browser_images.
// Needs Google Chrome and puppeteer-core (PUPPETEER_FROM, as in clips/neon-night/render.mjs).
import { createRequire } from 'node:module';
import { readFileSync, mkdirSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
const puppeteer = createRequire(process.env.PUPPETEER_FROM || import.meta.url)('puppeteer-core');
const at = (p) => fileURLToPath(new URL(p, import.meta.url));
const L = JSON.parse(readFileSync(at('layout.json')));
// a slider that comes and goes has a caption picture of its own, named for the kind of key or for the setting it follows
const capId = (param, when) => `cap-${param}`.replace(/ /g, '').toLowerCase() + '-' + (typeof when === 'string' ? when : 'when');
const pages = ['pads', 'videos', 'play', 'look', 'layer', 'sound'];
const skins = at('../skins/'), tiles = at('../browser_images/');
mkdirSync(skins, { recursive: true }); mkdirSync(tiles, { recursive: true });
const b = await puppeteer.launch({ headless: true, executablePath: process.env.CHROME || '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome' });
const p = await b.newPage();
await p.setViewport({ width: 1280, height: 4100 });
await p.goto(new URL('page.html', import.meta.url).href);
await p.evaluate((L, pages) => {
  const capId = (param, when) => `cap-${param}`.replace(/ /g, '').toLowerCase() + '-' + (typeof when === 'string' ? when : 'when');
  const put = (page, cls, box, html = '', id) => {
    const e = document.createElement('div'); e.className = cls; e.innerHTML = html;
    e.style.cssText = `left:${box[0]}px;top:${box[1]}px;width:${box[2]}px;height:${box[3]}px`;
    if (id) e.dataset.b = id;
    document.getElementById(page).append(e);
  };
  const c = L.pads.cards, r = L.videos.rows, ring = L.videos.ring;
  for (let i = 0; i < c.cols * c.rows; i++) put('pads', 'slot', [c.x + (i % c.cols) * c.dx, c.y + Math.floor(i / c.cols) * c.dy, c.w, c.h]);
  for (let i = 0; i < r.count; i++) put('videos', 'line', [r.x, r.y + i * r.dy, r.w, r.h]);
  put('pads', '', [c.x, c.y, c.w, c.h], '<div class="mark"></div>', 'card');
  put('pads', '', [c.x + c.play[0], c.y + c.play[1], c.play[2], c.play[3]], '<div class="try"><i></i></div>', 'play');   // mostly clear, so it's big enough to tap, and for the MPC to draw
  put('videos', '', [r.x, r.y, r.w, r.h], '<div class="mark"></div>', 'row');
  put('videos', '', [r.x, r.y, r.w, r.h], '<div class="point"></div>', 'point');   // the wheel's pointer: a row, or a ring round a button
  put('videos', '', [ring.x, ring.upper, ring.w, ring.h], '<div class="round"></div>', 'ring');
  put('pads', '', L.where.ring, '<div class="round"></div>', 'padring');   // round the selected pad while it holds the wheel
  for (const page of ['play', 'look', 'layer', 'sound']) put(page, 'slot', L.card.box);
  const w = L.where, cell = (n) => [w.x + (n % 4) * w.step, w.y + (3 - Math.floor(n / 4)) * w.step, w.cell, w.cell];   // A01 at the bottom left
  for (let n = 0; n < 16; n++) { for (const page of pages) put(page, 'cell', cell(n)); put('pads', 'cell lit', cell(n), '', 'place' + (n + 1)); }
  const [px, py, pw, ph] = L.preview;
  for (const page of pages) {
    put(page, 'tv', [px - 4, py - 4, pw + 8, ph + 8], '');
    for (const [text, ...box] of L[page].captions) put(page, 'cap', box, text);
    for (const w of L[page].words || []) put(page, 'cap word', w.box, `<span>${w.text}</span>`, page + '-' + w.id);   // words that come and go: a picture of their own
    for (const n of L[page].notes || []) put(page, 'note', n.box, n.text);
    for (const k of L[page].buttons) {
      const kind = k.id.replace(/\d/, '');
      put(page, '', k.box, `<div class="btn ${kind} ${/back|next/.test(kind) ? 'arrow' : ''}"><span>${k.text}</span></div>`, page + '-' + k.id);
    }
  }
  put('pads', '', L.preview, '<div class="window"><i></i><b class="go">Tap to preview</b><b class="end">Tap to stop</b></div>', 'preview');
  const q = L.corners;
  for (let i = 0; i < 4; i++) put('pads', '', [px + (i % 2) * (pw - q.w), py + Math.floor(i / 2) * (ph - q.h), q.w, q.h], `<div class="corner c${i}"><i></i></div>`, 'corner' + i);
  const s = L.sliders;
  for (const page of ['play', 'look', 'layer', 'sound']) for (const [param, text, , y, when] of L[page].sliders) {
    if (when) { put(page, 'cap', [s.caption[0], y, s.caption[1], s.h], text, capId(param, when)); continue; }   // comes and goes: a picture of its own
    put(page, 'cap', [s.caption[0], y, s.caption[1], s.h], text);
    put(page, param === L[page].rainbow ? 'bar rainbow' : 'bar', [s.bar[0], y, s.bar[1], s.h]);
  }
  const z = L.look.short;
  put('look', 'bar', [z.bar[0], z.y, z.bar[1], s.h]);
  for (const [param, , y, , , , , when] of L.play.steppers) put('play', 'cap', [when.x, y, s.caption[1], s.h], when.caption, 'cap-' + param.toLowerCase());
  for (const id of ['bar', 'bar-luma']) put('layer', '', [s.bar[0], L.layer.sliders[0][3], s.bar[1], s.h], `<div class="${id}"></div>`, id);
  for (const [id, sign, at] of [['less', '\u2212', s.less], ['more', '+', s.more]]) put('play', '', [at[0], L.play.sliders[0][3], at[1], s.h], `<div class="btn ${id}"><span>${sign}</span></div>`, id);
  put('look', 'slot', L.look.position);
  put('look', 'note', L.look.note, 'Zoom in, then drag to move the picture.');
  for (const [id, box] of [['track', L.videos.slider], ['thumb', L.videos.slider]]) {
    const e = document.getElementById(id); e.style.width = box[2] + 'px'; if (id !== 'thumb') e.style.height = box[3] + 'px';
  }
}, L, pages);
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
await p.addStyleTag({ content: '.alone .page{background:none}.alone .slot,.alone .cell:not(.lit),.alone .line,.alone .page>.bar,.alone .note,.alone .page>.cap,.alone .tv,.alone .hair,.alone .logo{visibility:hidden}' });
for (const page of pages) {
  await show('', false);
  await shot(`${skins}${page}.png`, page, 0, 0, 1280, 628);
  for (const w of L[page].words || []) { await show(`${page}-${w.id}`, false); await shot(`${skins}${page}_${w.id}.png`, page, ...w.box, true); }
  for (const k of L[page].buttons) for (const on of [false, true]) {
    await show(`${page}-${k.id}`, on);
    await shot(`${skins}${page}_${k.id}_${on ? 'on' : 'off'}.png`, page, ...k.box, true);
  }
}
for (const [id, page, k] of [['card', 'pads', L.pads.cards], ['row', 'videos', L.videos.rows]]) for (const on of [false, true]) {
  await show(id, on);
  await shot(`${skins}${id}_${on ? 'on' : 'off'}.png`, page, k.x - k.glow, k.y - k.glow, k.w + 2 * k.glow, k.h + 2 * k.glow, true);
}
{ const q = L.corners, [px, py, pw, ph] = L.preview;
  for (let i = 0; i < 4; i++) for (const on of [false, true]) {
    await show('corner' + i, on);
    await shot(`${skins}corner${i}_${on ? 'on' : 'off'}.png`, 'pads', px + (i % 2) * (pw - q.w), py + Math.floor(i / 2) * (ph - q.h), q.w, q.h, true);
  } }
for (const on of [false, true]) {
  const k = L.pads.cards;
  await show('preview', on);
  await shot(`${skins}preview_${on ? 'on' : 'off'}.png`, 'pads', ...L.preview, true);
  await show('play', on);
  await shot(`${skins}play_${on ? 'on' : 'off'}.png`, 'pads', k.x + k.play[0], k.y + k.play[1], k.play[2], k.play[3], true);
}
for (const [id, x, y, k] of [['point', L.videos.rows.x, L.videos.rows.y, L.videos.rows], ['ring', L.videos.ring.x, L.videos.ring.upper, L.videos.ring]]) {
  await show(id, true);
  await shot(`${skins}${id}.png`, 'videos', x - k.glow, y - k.glow, k.w + 2 * k.glow, k.h + 2 * k.glow, true);
}
{ const [x, y, w, h] = L.where.ring, g = L.where.glow;
  await show('padring', true);
  await shot(`${skins}padring.png`, 'pads', x - g, y - g, w + 2 * g, h + 2 * g, true); }
for (const page of ['play', 'look', 'layer', 'sound']) for (const [param, , , y, when] of L[page].sliders) {
  if (!when) continue;
  const id = capId(param, when); await show(id, false);
  await shot(`${skins}${id}.png`, page, L.sliders.caption[0], y, L.sliders.caption[1], L.sliders.h, true);
}
for (const [param, , y, , , , , when] of L.play.steppers) { const id = 'cap-' + param.toLowerCase(); await show(id, false); await shot(`${skins}${id}.png`, 'play', when.x, y, L.sliders.caption[1], L.sliders.h, true); }
for (const id of ['bar', 'bar-luma']) { await show(id, false); await shot(`${skins}${id}.png`, 'layer', L.sliders.bar[0], L.layer.sliders[0][3], L.sliders.bar[1], L.sliders.h, true); }
for (let n = 1; n <= 16; n++) { await show('place' + n, true); await shot(`${skins}place${n}.png`, 'pads', L.where.x, L.where.y, L.where.size, L.where.size, true); }
for (const [id, at] of [['less', L.sliders.less], ['more', L.sliders.more]]) for (const on of [false, true]) {
  await show(id, on);
  await shot(`${skins}${id}_${on ? 'on' : 'off'}.png`, 'play', at[0], L.play.sliders[0][3], at[1], L.sliders.h, true);
}
const ICON = { folder: 136, film: 136, up: 136 };
for (const id of ['folder', 'film', 'up', 'track', 'thumb', 'grip', 'puck', 'nib']) {
  await p.evaluate((id) => { const e = document.getElementById(id); Object.assign(e.style, { left: '0', top: '3330px' }); document.querySelectorAll('.icon,.part').forEach((o) => (o.style.visibility = o === e ? 'visible' : 'hidden')); }, id);
  // The MPC draws no picture of fewer than 4096 pixels (seen on the Live III), so the 32 x 32 icons get clear room on their right
  if (ICON[id]) await p.screenshot({ path: `${skins}${id}.png`, omitBackground: true, clip: { x: 0, y: 3330, width: ICON[id], height: 32 } });
  else await (await p.$('#' + id)).screenshot({ path: `${skins}${id}.png`, omitBackground: true });
}
await p.evaluate(() => { document.querySelectorAll('.icon,.part').forEach((o) => (o.style.visibility = 'hidden')); document.getElementById('tile').style.visibility = 'visible'; });
await (await p.$('#tile')).screenshot({ path: `${tiles}soundsmode.png`, omitBackground: true });
await b.close();
console.log('drew the pages and the tile');
