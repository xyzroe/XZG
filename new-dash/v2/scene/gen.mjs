// Scene generator: emits <svg id="scene"> between <!--scene:start--> / <!--scene:end--> in web/html/dash.html
import fs from 'fs';
const FILE = process.argv[2] || new URL('../web/html/dash.html', import.meta.url);
let seed = 7; const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
const r1 = v => Math.round(v * 10) / 10;
const pts = a => a.map(p => r1(p[0]) + ',' + r1(p[1])).join(' ');
const poly = (a, f, x = '') => `<polygon points="${pts(a)}" fill="${f}"${x}/>`;
const R = (x, y, w, h, f, x2 = '') => `<rect x="${r1(x)}" y="${r1(y)}" width="${r1(w)}" height="${r1(h)}" fill="${f}"${x2}/>`;
const OL = '#070a14';
const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
// palettes [top, front, side]
const P = {
  metal: ['#c9cfdb', '#8a93a6', '#5b6377'], dark: ['#47526e', '#2b3346', '#1a2030'], navy: ['#4f6590', '#34446a', '#212c47'],
  wood: ['#eab06c', '#b8743c', '#7f4724'], dwood: ['#b8743c', '#8a4f28', '#5a3420'], beige: ['#efe6cc', '#cfc3a2', '#9d9174'],
  red: ['#ff8a7a', '#d8413f', '#8f2330'], blk: ['#3a3f4c', '#22262f', '#14171d'], teal: ['#6fe3d0', '#2aa595', '#18665e'],
};
// shaded box: front face x,y,w,h; depth d; dir +1 right side visible, -1 left side, 0 centred (top only)
function box(x, y, w, h, d, dir, pal, o = {}) {
  const [T, F, S] = typeof pal === 'string' ? P[pal] : pal; const t = d * 0.55, s = dir * d * 0.8;
  let top, side = null, hull;
  if (dir === 0) { top = [[x, y], [x + w, y], [x + w - d * .4, y - t], [x + d * .4, y - t]]; hull = [[x, y + h], [x, y], top[3], top[2], [x + w, y], [x + w, y + h]]; }
  else if (dir > 0) { top = [[x, y], [x + w, y], [x + w + s, y - t], [x + s, y - t]]; side = [[x + w, y], [x + w + s, y - t], [x + w + s, y + h - t], [x + w, y + h]]; hull = [[x, y + h], [x, y], [x + s, y - t], [x + w + s, y - t], [x + w + s, y + h - t], [x + w, y + h]]; }
  else { top = [[x, y], [x + w, y], [x + w + s, y - t], [x + s, y - t]]; side = [[x, y], [x + s, y - t], [x + s, y + h - t], [x, y + h]]; hull = [[x + s, y + h - t], [x + s, y - t], [x + w + s, y - t], [x + w, y], [x + w, y + h], [x, y + h]]; }
  let g = '';
  if (o.shadow !== false) g += `<ellipse cx="${r1(x + w / 2 + s / 2)}" cy="${r1(y + h - t / 3)}" rx="${r1(w / 2 + Math.abs(s) / 2 + 3)}" ry="${r1(Math.max(2, t / 2 + 1.5))}" fill="#000" opacity=".42"/>`;
  g += poly(hull, OL, ` stroke="${OL}" stroke-width="1.6" stroke-linejoin="round"`);
  g += poly(top, T) + R(x, y, w, h, F) + (side ? poly(side, S) : '');
  g += R(x, y, w, .6, '#ffffff', ' opacity=".18"'); // rim light
  if (o.bottom !== false) g += R(x, y + h - 1, w, 1, '#000', ' opacity=".28"');
  return g;
}
const sym = (id, w, h, body) => `<symbol id="${id}" viewBox="0 0 ${w} ${h}" overflow="visible">${body}</symbol>`;
const use = (id, x, y, w, h, x2 = '') => `<use href="#${id}" x="${r1(x)}" y="${r1(y)}" width="${w}" height="${h}"${x2}/>`;
const shadow = (cx, cy, rx, ry = 2, o = .42) => `<ellipse cx="${r1(cx)}" cy="${r1(cy)}" rx="${rx}" ry="${ry}" fill="#000" opacity="${o}"/>`;

// ---------- room geometry ----------
const BL = 96, BR = 384, BT = 22, BF = 150, FL = 20, FR = 460, FT = 2, FF = 232;
const lw = (u, v) => lerp(lerp([FL, FT], [BL, BT], u), lerp([FL, FF], [BL, BF], u), v);   // left wall, u 0 front..1 back
const rw = (u, v) => lerp(lerp([BR, BT], [FR, FT], u), lerp([BR, BF], [FR, FF], u), v);   // right wall, u 0 back..1 front
const fl = (u, v) => lerp(lerp([BL, BF], [BR, BF], u), lerp([FL, FF], [FR, FF], u), v);   // floor, u left..right, v back..front
const quad = (m, u0, v0, u1, v1) => [m(u0, v0), m(u1, v0), m(u1, v1), m(u0, v1)];

// ---------- symbols ----------
const S = [];
S.push(sym('crt', 30, 28, box(1, 4, 24, 19, 6, 1, 'beige', { shadow: false }) +
  R(4, 6.5, 18, 13, '#141a22') + R(5, 7.5, 16, 11, '#1d6b3c') + R(5, 7.5, 16, 11, 'url(#sl)') +
  R(7, 10, 8, 1, '#8dffb5') + R(7, 12.5, 11, 1, '#8dffb5') + R(7, 15, 5, 1, '#8dffb5', ' class="bl"') + R(5, 7.5, 16, 1.5, '#fff', ' opacity=".18"') +
  R(19, 20.5, 2, 1.2, '#4dff88') + R(8, 23, 12, 2, '#9d9174') + R(5, 25, 18, 2.5, '#cfc3a2')));
S.push(sym('gb', 16, 26, box(1, 2, 13, 23, 3, 1, ['#e9e6dc', '#cfcbbd', '#9e9a8c'], { shadow: false }) +
  R(3, 4, 9, 9, '#4a4f5e') + R(4, 5, 7, 7, '#8fbf3f') + R(5, 6.5, 3, 1, '#355f1b') + R(5, 9, 5, 1, '#355f1b') +
  R(3, 17, 4, 1.5, '#1a1d24') + R(4.2, 15.8, 1.5, 4, '#1a1d24') + R(9.5, 16, 2, 2, '#c22b55') + R(11.5, 18, 2, 2, '#c22b55') + R(6, 22, 2, .8, '#777') + R(8.5, 22, 2, .8, '#777')));
S.push(sym('cas', 16, 8, box(1, 2, 13, 5, 2, 1, ['#3e3f4a', '#2a2b33', '#17181d'], { shadow: false }) + R(3, 3, 9, 3, '#e8a964') + R(4.5, 4, 2, 1, '#2a2b33') + R(8.5, 4, 2, 1, '#2a2b33')));
S.push(sym('flop', 12, 12, box(1, 2, 9, 9, 2, 1, ['#5a8fe6', '#2f5fb8', '#1d3c78'], { shadow: false }) + R(3, 2.5, 5, 3, '#c9cfdb') + R(3, 7, 5, 3.5, '#eef3ff')));
S.push(sym('mug', 10, 12, box(1, 4, 6, 7, 2, 1, ['#ffb0a0', '#d8413f', '#8f2330'], { shadow: false }) + R(7.6, 6, 2, 1, '#d8413f') + R(9, 6, 1, 3.5, '#d8413f') + R(7.6, 9, 2, 1, '#d8413f') + R(1.8, 3.6, 4.6, 1, '#4a2a18') +
  `<g class="stm"><rect x="3" y="-3" width="1" height="2" fill="#fff" opacity=".5"/><rect x="4" y="-5" width="1" height="2" fill="#fff" opacity=".35"/><rect x="5" y="-1" width="1" height="2" fill="#fff" opacity=".4"/></g>`));
S.push(sym('plant', 16, 22, box(3, 14, 9, 7, 3, 1, ['#e3895a', '#c05c34', '#7f3a20'], { shadow: false }) +
  poly([[7, 14], [2, 6], [5, 7], [8, 13]], '#3e9a52') + poly([[8, 14], [8, 1], [10, 2], [9, 14]], '#2f7a46') + poly([[9, 14], [14, 5], [15, 7], [10, 14]], '#4fbf66') + poly([[6, 14], [0, 11], [1, 10], [7, 13]], '#2f7a46') + R(8, 2, 1, 6, '#6fe08a', ' opacity=".6"')));
S.push(sym('spk', 14, 22, box(1, 3, 10, 18, 3, 1, 'blk', { shadow: false }) + `<circle cx="6" cy="8" r="2.4" fill="#0b0d12"/><circle cx="6" cy="8" r="1" fill="#5b6377"/><circle cx="6" cy="15.5" r="3.6" fill="#0b0d12"/><circle cx="6" cy="15.5" r="1.5" fill="#5b6377"/>`));
S.push(sym('pad', 18, 9, `<path d="M2 3h14l2 4-3 2-3-2H6L3 9 0 7z" fill="${OL}"/><path d="M2.6 3.6h12.8l1.6 3.2-2 1.3-2.4-1.6H5.4L3 8.1 1.1 6.8z" fill="#5b6377"/>` + R(3, 3.6, 12, 1, '#8a93a6') + R(4, 4.6, 3, 1, '#14171d') + R(5, 3.8, 1, 2.8, '#14171d') + R(12, 4.4, 1.4, 1.2, '#ff5a5a') + R(13.6, 5.4, 1.4, 1.2, '#5ab0ff')));
S.push(sym('radio', 22, 14, box(1, 4, 18, 9, 3, 1, ['#d9a46a', '#a5683a', '#6e4122'], { shadow: false }) + R(3, 6, 7, 5, '#3a2a1e') + R(3, 6, 7, 5, 'url(#gr)') + R(11.5, 6, 6, 2, '#efe6cc') + R(13.5, 6.4, .8, 1.2, '#ff5a5a') + `<circle cx="13" cy="10.5" r="1.2" fill="#2a1a10"/><circle cx="16.5" cy="10.5" r="1.2" fill="#2a1a10"/>` + R(16, -3, .7, 8, '#c9cfdb') + R(15.7, -3.6, 1.3, 1, '#ff5a5a')));
S.push(sym('books', 20, 16, [['#d8413f', 3, 13], ['#2f5fb8', 3, 11], ['#e8a964', 2, 14], ['#3e9a52', 3, 12], ['#b77bff', 2, 10]].reduce((a, [c, w, h], i, arr) => { const x = 1 + arr.slice(0, i).reduce((s, b) => s + b[1] + .4, 0); return a + R(x - .4, 15 - h - .4, w + .8, h + .4, OL) + R(x, 15 - h, w, h, c) + R(x, 15 - h + 2, w, .7, '#fff', ' opacity=".35"') + R(x + w - .6, 15 - h, .6, h, '#000', ' opacity=".25"'); }, '') + poly([[15, 15], [19, 4], [20.5, 4.6], [16.6, 15]], '#5ab0ff') + R(1, 15, 18, 1, '#000', ' opacity=".35"')));
S.push(sym('joy', 16, 22, box(1, 14, 13, 6, 4, 1, 'blk', { shadow: false }) + R(6.5, 3, 2, 11, '#14171d') + R(7, 3, .8, 11, '#5b6377') + `<circle cx="7.5" cy="4" r="3.6" fill="${OL}"/><circle cx="7.5" cy="4" r="3" fill="#e53a3a"/><rect x="6" y="2" width="1.5" height="1.2" fill="#ffb0a0"/>` + R(11, 15.5, 2, 1.2, '#ffd84a')));
S.push(sym('clock', 18, 18, `<circle cx="9" cy="9" r="8.6" fill="${OL}"/><circle cx="9" cy="9" r="7.8" fill="#c27a40"/><circle cx="9" cy="9" r="6.2" fill="#efe6cc"/>` + R(8.5, 4, 1, 5, '#22262f') + R(9, 8.5, 4, 1, '#22262f') + R(8.6, 3.2, .8, 1, '#7f4724') + R(8.6, 14, .8, 1, '#7f4724') + R(3.2, 8.6, 1, .8, '#7f4724') + R(14, 8.6, 1, .8, '#7f4724') + `<rect x="8.7" y="9" width=".6" height="4" fill="#d8413f" class="pend"/>`));
S.push(sym('lamp', 18, 24, shadow(7, 22.5, 7, 1.6) + box(2, 19, 10, 3, 3, 1, 'blk', { shadow: false }) + R(6, 9, 1.6, 10, '#5b6377') + poly([[6, 9.6], [12, 3.6], [13, 4.8], [7.4, 10.6]], '#5b6377') + poly([[9, 1], [16, 1], [18, 7], [7, 7]], OL) + poly([[9.6, 1.6], [15.5, 1.6], [17.1, 6.4], [8, 6.4]], '#ffd84a') + R(9.6, 1.6, 6, 1, '#fff6c0') + R(9, 6.4, 8, 1.1, '#fff6c0')));
S.push(sym('frame1', 30, 22, R(0, 0, 30, 22, OL) + R(1, 1, 28, 20, '#7f4724') + R(1, 1, 28, 1, '#b8743c') + R(3, 3, 24, 16, '#4f6590') + R(18, 5, 4, 4, '#ffd84a') + poly([[3, 19], [3, 13], [10, 9], [17, 14], [22, 11], [27, 15], [27, 19]], '#2f7a46') + poly([[3, 19], [3, 16], [12, 13], [20, 17], [27, 16], [27, 19]], '#3e9a52')));
S.push(sym('frame2', 16, 20, R(0, 0, 16, 20, OL) + R(1, 1, 14, 18, '#c9cfdb') + R(3, 3, 10, 14, '#212c47') + R(5, 5, 6, 6, '#b77bff') + R(6, 6, 4, 4, '#ffd84a') + R(4, 13, 8, 1, '#5ab0ff') + R(4, 15, 5, 1, '#5ab0ff')));
S.push(sym('cons', 34, 16, box(1, 6, 28, 9, 5, 1, 'metal', { shadow: false }) + R(4, 4.6, 12, 2, '#2b3346') + R(5, 8, 10, 1, '#5b6377') + R(22, 9, 3, 2, '#ff5a5a') + R(3, 12, 2, 1.2, '#4dff88', ' class="bl"') + R(18, 9, 2, 2, '#8a93a6')));

// external props (cheaper-model symbols), copied to props/ after review
for (const f of ['sw', 'boombox', 'cat', 'duck', 'escboard', 'fairy', 'dog']) { const fp = new URL('props/' + f + '.svg', import.meta.url); if (fs.existsSync(fp)) S.push(fs.readFileSync(fp, 'utf8').replace(/\n\s*/g, '')); }
// ---------- body ----------
const B = [];
B.push(R(-40, -20, 560, 310, 'url(#bg)'));
// floating room base shadow
B.push(`<ellipse cx="240" cy="252" rx="250" ry="18" fill="#000" opacity=".55"/>`);
// back wall
B.push(R(BL, BT, BR - BL, BF - BT, '#31507e') + R(BL, BT, BR - BL, 104, 'url(#wp)'));
B.push(R(BL, 118, BR - BL, 32, '#263a5e') + R(BL, 118, BR - BL, 32, 'url(#wn)') + R(BL, 117, BR - BL, 2, '#4f73a6') + R(BL, 119, BR - BL, 1, '#1b2740') + R(BL, 145, BR - BL, 5, '#1b2740') + R(BL, 145, BR - BL, 1, '#3f6699'));
B.push(R(BL, BT, BR - BL, 20, 'url(#tsh)'));
// LED strip under ceiling
B.push(R(BL, BT + 1, BR - BL, 2, '#141a2a'));
for (let x = BL + 4, i = 0; x < BR - 2; x += 7, i++) { const c = ['#ff5a9a', '#b77bff', '#5ab0ff', '#4de3ff'][i % 4]; B.push(R(x, BT + 1.5, 2, 1, c, i % 5 === 0 ? ' class="bl2"' : '')); }
B.push(R(BL, BT + 3, BR - BL, 8, 'url(#ledg)'));
// left wall
B.push(poly([[FL, FT], [BL, BT], [BL, BF], [FL, FF]], '#263a5e'));
for (let u = .12; u < 1; u += .16) B.push(poly([lw(u, 0), lw(u + .006, 0), lw(u + .006, 1), lw(u, 1)], '#1b2740', ' opacity=".6"'));
B.push(poly(quad(lw, 0, .74, 1, 1), '#1e3050') + poly(quad(lw, 0, .735, 1, .75), '#3f6699'));
B.push(poly([[FL, FT], [BL, BT], [BL, BF], [FL, FF]], 'url(#lwsh)'));
// right wall
B.push(poly([[BR, BT], [FR, FT], [FR, FF], [BR, BF]], '#3a5c8f'));
for (let u = .16; u < 1; u += .16) B.push(poly([rw(u, 0), rw(u + .006, 0), rw(u + .006, 1), rw(u, 1)], '#263a5e', ' opacity=".55"'));
B.push(poly(quad(rw, 0, .74, 1, 1), '#2b4670') + poly(quad(rw, 0, .735, 1, .75), '#5a82bb'));
B.push(poly([[BR, BT], [FR, FT], [FR, FF], [BR, BF]], 'url(#rwsh)'));
// corner AO
B.push(R(BL, BT, 6, BF - BT, 'url(#aoL)') + R(BR - 6, BT, 6, BF - BT, 'url(#aoR)'));
// window on right wall
const W = quad(rw, .22, .2, .7, .6), Wi = quad(rw, .26, .25, .66, .56);
B.push(poly([rw(.2, .18), rw(.72, .18), rw(.72, .63), rw(.2, .63)], OL) + poly(W, '#95582e') + poly([rw(.22, .2), rw(.7, .2), rw(.7, .23), rw(.22, .23)], '#e8a964'));
B.push(`<clipPath id="gw"><polygon points="${pts(Wi)}"/></clipPath><g clip-path="url(#gw)">` + R(380, 0, 90, 160, 'url(#sky)') +
  `<circle cx="438" cy="52" r="6" fill="#fff6c0"/><circle cx="441" cy="50" r="5" fill="#2a3a6a" opacity=".9"/><circle cx="438" cy="52" r="14" fill="url(#moon)"/>` +
  [[402, 40], [412, 60], [424, 36], [432, 74], [448, 66], [408, 80], [420, 52]].map(([x, y], i) => R(x, y, 1, 1, i % 2 ? '#fff6c0' : '#c9d8ff', i % 3 ? '' : ' class="bl2"')).join('') +
  poly([[380, 112], [396, 92], [410, 100], [424, 84], [440, 96], [470, 82], [470, 170], [380, 170]], '#1f4a4a') + poly([[380, 125], [400, 108], [418, 116], [436, 102], [470, 112], [470, 170], [380, 170]], '#18383a') +
  R(414, 104, 1.4, 1.4, '#ffd84a') + R(430, 110, 1.4, 1.4, '#ffd84a', ' class="bl"') + `</g>`);
B.push(poly([rw(.455, .25), rw(.475, .25), rw(.475, .56), rw(.455, .56)], '#95582e') + poly([rw(.26, .395), rw(.66, .395), rw(.66, .415), rw(.26, .415)], '#95582e'));
B.push(poly([rw(.18, .6), rw(.74, .6), rw(.78, .64), rw(.16, .64)], '#e8a964', ` stroke="${OL}" stroke-width=".8"`));
// window light cone on floor
B.push(poly([rw(.26, .56), rw(.66, .56), fl(.78, .95), fl(.52, .72)], 'url(#cone)'));
// right wall shelf + wall screen
// left wall: pinned poster + two stacked wall shelves
B.push(poly(quad(lw, .55, .14, .86, .36), OL) + poly(quad(lw, .57, .16, .84, .34), '#b77bff') + poly(quad(lw, .6, .2, .8, .25), '#ffd84a') + poly(quad(lw, .6, .28, .74, .31), '#eef3ff'));
const shelfL = v => poly([lw(.38, v), lw(.98, v), [lw(.98, v)[0] + 8, lw(.98, v)[1] + 1], [lw(.38, v)[0] + 10, lw(.38, v)[1] + 3]], '#e8a964', ` stroke="${OL}" stroke-width=".7"`) + poly([lw(.38, v), [lw(.38, v)[0] + 10, lw(.38, v)[1] + 3], [lw(.38, v)[0] + 10, lw(.38, v)[1] + 5], lw(.38, v + .012)], '#95582e');
// back wall: picture, frames, clock, wall shelf, desk
B.push(use('frame1', 104, 32, 30, 22) + use('frame2', 140, 36, 16, 20) + use('clock', 292, 38, 18, 18));
B.push(use('frame2', 162, 33, 12, 15));
if (S.some(x => x.includes('id="fairy"'))) B.push(R(295, 27, 2, 2, OL) + R(355, 27, 2, 2, OL) + use('fairy', 296, 28, 60, 14, ' style="filter:drop-shadow(0 0 1.6px #ffd84a)"'));
// rack cabinet (back right)
B.push(box(322, 60, 46, 90, 8, -1, 'dark'));
for (let i = 0; i < 7; i++) { const y = 64 + i * 12; B.push(R(325, y, 40, 9, '#0f131c') + R(325, y, 40, 1, '#3d4760') + R(327, y + 3, 2, 2, i % 3 ? '#4dff88' : '#ffa23a', i % 2 ? ' class="bl"' : (i % 3 ? '' : ' class="bl2"')) + R(331, y + 3, 2, 2, i === 4 ? '#ff5a5a' : '#5ab0ff', i === 4 ? ' class="bl"' : '') + R(336, y + 3, 2, 2, '#4dff88') + R(342, y + 3.5, 20, 1, '#3f6699') + R(342, y + 5.5, 14, 1, '#263a5e')); }
B.push(R(348, 56, 22, 4, '#000', ' opacity=".2"'));

// desk back-left
B.push(shadow(150, 150, 46, 3, .5));
B.push(box(108, 116, 82, 4, 8, 1, 'wood', { shadow: false }) + R(110, 120, 4, 30, '#5a3420') + R(110, 120, 1, 30, '#95582e') + R(182, 120, 4, 30, '#5a3420') + R(182, 120, 1, 30, '#95582e'));
B.push(box(150, 124, 30, 14, 5, 1, 'dwood', { shadow: false }) + R(162, 129, 6, 1.5, '#e8a964') + R(150, 131, 30, .6, '#3a2010'));
B.push(`<ellipse cx="174" cy="104" rx="38" ry="28" fill="url(#warm)"/>`);
B.push(shadow(124, 115.5, 13, 1.6) + use('crt', 110, 90, 30, 28) + shadow(150, 116, 10, 1.3) + box(141, 113, 18, 3, 3, 1, 'beige', { shadow: false }) + R(142, 113.6, 16, 1.6, 'url(#kb)'));
B.push(shadow(166, 115.4, 4.5, 1.2) + use('mug', 161.5, 104, 10, 12) + use('lamp', 171, 93.5, 18, 24));
// back-wall shelf above desk
B.push(box(116, 76, 70, 3, 6, 1, 'wood', { shadow: false }) + R(124, 79, 2, 5, '#5a3420') + R(176, 79, 2, 5, '#5a3420'));
B.push(use('books', 122, 60, 20, 16) + use('cas', 146, 70, 16, 8) + use('cas', 147, 66, 16, 8) + use('cas', 146, 62, 16, 8) + use('flop', 166, 66, 12, 12));
// floor
B.push(poly([[BL, BF], [BR, BF], [FR, FF], [FL, FF]], '#95582e'));
const rows = 11; let vs = []; for (let i = 0; i <= rows; i++) vs.push(Math.pow(i / rows, 1.15));
const tones = ['#a5643a', '#b0703f', '#9a5c34', '#ad6a3c', '#a26238'];
for (let i = 0; i < rows; i++) {
  const v0 = vs[i], v1 = vs[i + 1]; let u = 0, k = i;
  const cuts = [0]; let c = (i * .137) % .21; while (c < 1) { if (c > .02) cuts.push(c); c += .18 + rnd() * .1; } cuts.push(1);
  for (let j = 0; j < cuts.length - 1; j++) {
    const a = cuts[j], b = cuts[j + 1]; B.push(poly([fl(a, v0), fl(b, v0), fl(b, v1), fl(a, v1)], tones[(i * 3 + j * 2) % 5]));
    B.push(poly([fl(a, v0), fl(b, v0), fl(b, v0 + .012), fl(a, v0 + .012)], '#d18a50', ' opacity=".55"'));
    if (j) B.push(poly([fl(a, v0), fl(a + .002, v0), fl(a + .002, v1), fl(a, v1)], '#5a3420'));
    for (let n = 0; n < 2; n++) { const uu = a + (b - a) * rnd(), vv = v0 + (v1 - v0) * (.3 + .4 * rnd()); const p = fl(uu, vv); B.push(R(p[0], p[1], 3 + rnd() * 6, .6, n ? '#6e3e20' : '#c98a52', ' opacity=".45"')); }
  }
  B.push(poly([fl(0, v1 - .008), fl(1, v1 - .008), fl(1, v1), fl(0, v1)], '#5a3420', ' opacity=".8"'));
}
B.push(poly([[BL, BF], [BR, BF], fl(1, .16), fl(0, .16)], 'url(#fao)'));
// rug
B.push(poly([fl(.32, .32), fl(.68, .32), fl(.7, .74), fl(.3, .74)], OL) + poly([fl(.325, .335), fl(.675, .335), fl(.695, .73), fl(.305, .73)], '#8f2330') + poly([fl(.34, .37), fl(.66, .37), fl(.675, .69), fl(.325, .69)], '#c05c34') + poly([fl(.36, .41), fl(.64, .41), fl(.655, .65), fl(.345, .65)], '#263a5e') + poly([fl(.5, .43), fl(.6, .53), fl(.5, .63), fl(.4, .53)], '#e8a964') + poly([fl(.5, .47), fl(.56, .53), fl(.5, .59), fl(.44, .53)], '#8f2330'));
// moon patch + front slab
B.push(poly([fl(.6, .76), fl(.74, .82), fl(.66, .98), fl(.5, .9)], '#c9d8ff', ' opacity=".07"'));
// side wall thickness (front cut edges) + caps
B.push(poly([[FL - 7, FT - 5], [FL, FT], [FL, FF], [FL - 7, FF + 2]], '#1b2740') + poly([[FL - 7, FT - 5], [FL - 6, FT - 5], [FL - 6, FF + 2], [FL - 7, FF + 2]], '#6a8fc4'));
B.push(poly([[FR + 7, FT - 5], [FR, FT], [FR, FF], [FR + 7, FF + 2]], '#1b2740') + poly([[FR + 6, FT - 5], [FR + 7, FT - 5], [FR + 7, FF + 2], [FR + 6, FF + 2]], '#6a8fc4'));
B.push(poly([[FL - 7, FT - 7], [BL - 3, BT - 8], [BL, BT], [FL, FT]], '#8fb0de') + poly([[BL - 3, BT - 8], [BR + 3, BT - 8], [BR, BT], [BL, BT]], '#6a8fc4') + poly([[BR + 3, BT - 8], [FR + 7, FT - 7], [FR, FT], [BR, BT]], '#8fb0de'));
B.push(poly([[FL - 7, FT - 5], [BL - 2, BT - 6], [BR + 2, BT - 6], [FR + 7, FT - 5], [FR + 7, FT - 4], [FL - 7, FT - 4]], 'none', ` stroke="${OL}" stroke-width=".8" opacity=".0"`));
B.push(R(FL - 7, FF, FR - FL + 14, 3, '#e8a964') + R(FL - 7, FF + 3, FR - FL + 14, 9, '#7f4724') + R(FL - 7, FF + 3, FR - FL + 14, 1, '#5a3420') + R(FL - 7, FF + 12, FR - FL + 14, 2, '#2a160c') + R(FL - 7, FF + 3, 7, 11, '#3f2414') + R(FR, FF + 3, 7, 11, '#3f2414'));
for (let x = FL + 30; x < FR; x += 37) B.push(R(x, FF + 4, 1, 8, '#5a3420'));

// ---- left wall shelves + tower ----
const shelfH = (x, y, w) => box(x, y, w, 3, 6, 1, 'wood', { shadow: false }) + R(x + 3, y + 3, 2, 5, '#5a3420') + R(x + w - 6, y + 3, 2, 5, '#5a3420') + R(x, y + 3, w, 3, '#000', ' opacity=".25"');
B.push(shelfH(70, 96, 26) + shelfH(70, 120, 26));
B.push(use('radio', 72, 82.5, 22, 14) + use('books', 72, 104.5, 20, 16));
// wall-mounted screen on left wall
B.push(poly(quad(lw, .1, .18, .4, .42), OL) + poly(quad(lw, .12, .2, .38, .4), '#1d6b3c') + poly(quad(lw, .15, .25, .3, .27), '#8dffb5') + poly(quad(lw, .15, .31, .34, .33), '#8dffb5') + poly(quad(lw, .15, .36, .22, .38), '#8dffb5'));
// tower
B.push(box(28, 136, 40, 86, 9, 1, 'dark'));
for (let i = 0; i < 4; i++) { const y = 142 + i * 11; B.push(R(31, y, 34, 8, '#0f131c') + R(31, y, 34, 1, '#3d4760') + R(33, y + 3, 2, 2, ['#4dff88', '#ffa23a', '#5ab0ff', '#4dff88'][i], i % 2 ? ' class="bl"' : ' class="bl2"') + R(37, y + 3, 2, 2, '#4dff88') + R(43, y + 3.5, 18, 1, '#3f6699')); }
B.push(R(31, 188, 34, 22, '#0f131c') + R(33, 190, 30, 18, '#1d6b3c') + R(33, 190, 30, 18, 'url(#sl)') + R(35, 193, 14, 1, '#8dffb5') + R(35, 197, 20, 1, '#8dffb5') + R(35, 201, 9, 1, '#8dffb5', ' class="bl"') + R(31, 213, 34, 2, '#5b6377') + R(31, 217, 34, 2, '#5b6377'));

// right floor cabinet against right wall + speaker + router-ish modem
B.push(box(362, 160, 40, 30, 8, -1, 'wood') + R(364, 170, 36, .8, '#5a3420') + R(364, 180, 36, .8, '#5a3420') + R(379, 164, 6, 1.6, '#e8a964') + R(379, 174, 6, 1.6, '#e8a964') + R(379, 184, 6, 1.6, '#e8a964'));
B.push(shadow(374, 158.5, 15, 1.6, .5) + use('sw', 360, 147, 28, 12));

// ---- router (state driven) ----
const ant = (x, y, h) => R(x - .6, y - .6, 4.2, h + 1.2, OL) + R(x, y, 3, h, '#2b3346') + R(x, y, 1, h, '#8a93a6') + R(x + 2.2, y, .8, h, '#14171d') + R(x - 1, y + h - 2, 5, 4, '#1a2030');
let rt = `<g id="rt" data-s="off" data-ant="3"><radialGradient id="hg"><stop offset="0" style="stop-color:var(--a);stop-opacity:.35"/><stop offset="1" style="stop-color:var(--a);stop-opacity:0"/></radialGradient>`;
rt += `<ellipse fill="url(#cy)" cx="240" cy="84" rx="96" ry="66"/><ellipse fill="url(#hg)" cx="240" cy="78" rx="62" ry="46"/>`;
rt += box(190, 124, 100, 26, 10, 0, 'navy') + R(194, 130, 92, 8, '#212c47') + R(194, 140, 92, 8, '#212c47') + R(194, 130, 92, .8, '#4f6590') + R(194, 140, 92, .8, '#4f6590') + R(234, 133, 12, 2, '#8a93a6') + R(234, 143, 12, 2, '#8a93a6');
rt += `<g class="antc">${ant(238.5, 36, 60)}<g class="tips"><rect class="tip" x="238" y="32" width="4" height="4"/></g></g>`;
rt += `<g class="antp">${ant(212, 48, 48)}${ant(265, 48, 48)}<g class="tips"><rect class="tip" x="211.5" y="44" width="4" height="4"/><rect class="tip" x="264.5" y="44" width="4" height="4"/></g></g>`;
rt += box(198, 100, 84, 16, 8, 0, ['#5a6a8e', '#2b3346', '#1a2030']) + R(198, 114, 84, 2, '#1a2030') + R(200, 101, 80, .7, '#8fa6d4') + R(202, 116, 6, 2, '#0b0d12') + R(272, 116, 6, 2, '#0b0d12');
rt += R(203, 109, 20, 4, '#0b0d12') + R(246, 109, 20, 4, '#0b0d12');
rt += `<text class="lg" x="234.5" y="108" text-anchor="middle">xzg</text>`;
rt += [204, 209, 214, 219, 247, 252, 257, 262].map((x, i) => `<rect class="led${i === 1 || i === 6 ? ' k' : ''}" x="${x}" y="110" width="3" height="2"/>`).join('');
// single RJ45 jack (front, right) with link LEDs
rt += R(270.5, 106.5, 9, 7.5, OL) + R(271.5, 107.5, 7, 5.5, '#c9cfdb') + R(272.5, 108.5, 5, 4, '#0b0d12') + R(274, 112, 2, 1, '#0b0d12') + R(271.5, 107.5, 1.2, 1, '#4dff88', ' class="bl"') + R(277.3, 107.5, 1.2, 1, '#ffa23a');
rt += '</g>';
// cables (thick, with floor shadow), starting at router ports
const cab = (d, c) => `<path d="${d}" fill="none" stroke="#000" stroke-opacity=".45" stroke-width="3" transform="translate(.8 1.2)" stroke-linejoin="round"/><path d="${d}" fill="none" stroke="${OL}" stroke-width="3.4" stroke-linejoin="round"/><path d="${d}" fill="none" stroke="${c}" stroke-width="2.2" stroke-linejoin="round"/><path d="${d}" fill="none" stroke="#fff" stroke-opacity=".35" stroke-width=".6" transform="translate(-.5 -.5)" stroke-linejoin="round"/>`;
const C = []; const plug=(x,y)=>R(x-2,y-2,4,4,OL)+R(x-1.4,y-1.4,2.8,2.8,'#8a93a6');
C.push(cab('M275 113 v5 q0 3 3 3 h14 q3 0 3 3 v44 q0 3 3 3 h48 q3 0 3 -3 v-10.6 q0 -3 3 -3 h9', '#5ab0ff'));
C.push(R(272.6, 109.6, 4.8, 4.4, '#eef3ff') + R(273.4, 110.4, 3.2, 1.2, '#5ab0ff'));            // plug in router jack
C.push(R(361.5, 152.6, 4.6, 3.6, OL) + R(362, 153, 3.6, 2.8, '#eef3ff') + R(362.4, 153.4, 2.8, 1, '#5ab0ff')); // plug in switch port 1
C.push(`<path d="M178 216 q-4 8 -10 8" fill="none" stroke="${OL}" stroke-width="1.6"/><path d="M178 216 q-4 8 -10 8" fill="none" stroke="#3d4760" stroke-width=".9"/>`);
// foreground gadgets (bottom row)
const FG = [];
FG.push(use('cons', 152, 208, 34, 16) + shadow(170, 225, 18, 2.4) + use('pad', 160, 222, 18, 9));
FG.push(shadow(207, 232, 10, 2) + use('gb', 199, 206, 16, 26));
FG.push(shadow(306, 230, 11, 2.4) + use('joy', 298, 208, 16, 22) );
FG.push(shadow(118, 229, 9, 2) + use('plant', 110, 207, 16, 22));
if (S.some(x => x.includes('id="cat"'))) FG.push(shadow(92, 223, 14, 2.2) + use('cat', 80, 207, 24, 16));
if (S.some(x => x.includes('id="dog"'))) FG.push(shadow(138, 201.5, 12, 2.2) + use('dog', 123, 168, 30, 34));
if (S.some(x => x.includes('id="boombox"'))) B.push(shadow(316, 194, 16, 2.2) + use('boombox', 301, 176, 30, 18));
const vbOf = id => { const m = S.join('').match(new RegExp('id="' + id + '" viewBox="0 0 ([\\d.]+) ([\\d.]+)"')); return m ? [+m[1], +m[2]] : null; };
const duckVB = vbOf('duck'), escVB = vbOf('escboard');
// duck sits on the CRT top (bottom at y 92), escboard replaces the teal gadget on the floor (bottom at y 226)
if (duckVB) { const h = 9, w = h * duckVB[0] / duckVB[1]; B.push(use('duck', 124 - w / 2, 92 - h, w, h)); }
if (escVB) { const w = 28, h = w * escVB[1] / escVB[0]; FG.push(shadow(259, 226, 15, 2) + use('escboard', 245, 226 - h, w, h)); }
if (!escVB) FG.push(shadow(258, 228, 14, 2) + box(246, 218, 26, 8, 5, -1, 'teal') + R(250, 220, 18, 3, '#0b2a28') + R(252, 221, 3, 1.2, '#4de3ff', ' class="bl2"') + R(257, 221, 8, 1, '#6fe3d0'));

const defs = `<defs>
<radialGradient id="bg" cx="50%" cy="48%" r="65%"><stop offset="0" stop-color="#1a2440"/><stop offset=".6" stop-color="#0f1528"/><stop offset="1" stop-color="#070a14"/></radialGradient>
<pattern id="wp" width="24" height="104" patternUnits="userSpaceOnUse"><rect x="23" width="1" height="104" fill="#263a5e"/><rect x="22" width="1" height="104" fill="#4a72a8" opacity=".45"/></pattern>
<pattern id="wn" width="12" height="32" patternUnits="userSpaceOnUse"><rect x="11" y="3" width="1" height="26" fill="#1b2740"/><rect x="10" y="3" width="1" height="26" fill="#3f6699" opacity=".35"/></pattern>
<pattern id="kb" width="2" height="1.6" patternUnits="userSpaceOnUse"><rect width="2" height="1.6" fill="#9d9174"/><rect width="1.3" height=".9" fill="#efe6cc"/></pattern>
<pattern id="kb2" width="3" height="2" patternUnits="userSpaceOnUse"><rect width="3" height="2" fill="#9d9174"/><rect width="2.2" height="1.3" fill="#efe6cc"/><rect y="1.3" width="2.2" height=".3" fill="#7d725a"/></pattern>
<pattern id="sl" width="2" height="1.5" patternUnits="userSpaceOnUse"><rect width="2" height=".5" fill="#000" opacity=".35"/></pattern>
<pattern id="gr" width="1.5" height="1.5" patternUnits="userSpaceOnUse"><rect width=".7" height=".7" fill="#c27a40"/></pattern>
<linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#0d1430"/><stop offset=".6" stop-color="#2a3a6a"/><stop offset="1" stop-color="#5a5a8a"/></linearGradient>
<radialGradient id="moon"><stop offset="0" stop-color="#fff6c0" stop-opacity=".45"/><stop offset="1" stop-color="#fff6c0" stop-opacity="0"/></radialGradient>
<linearGradient id="cone" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#bcd4ff" stop-opacity=".2"/><stop offset="1" stop-color="#bcd4ff" stop-opacity="0"/></linearGradient>
<linearGradient id="lwsh" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#000" stop-opacity=".35"/><stop offset=".85" stop-color="#000" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity=".3"/></linearGradient>
<linearGradient id="rwsh" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#000" stop-opacity=".3"/><stop offset=".2" stop-color="#000" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity=".25"/></linearGradient>
<linearGradient id="aoL" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#000" stop-opacity=".45"/><stop offset="1" stop-color="#000" stop-opacity="0"/></linearGradient>
<linearGradient id="aoR" x1="1" y1="0" x2="0" y2="0"><stop offset="0" stop-color="#000" stop-opacity=".45"/><stop offset="1" stop-color="#000" stop-opacity="0"/></linearGradient>
<linearGradient id="tsh" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#000" stop-opacity=".35"/><stop offset="1" stop-color="#000" stop-opacity="0"/></linearGradient>
<linearGradient id="fao" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#000" stop-opacity=".5"/><stop offset="1" stop-color="#000" stop-opacity="0"/></linearGradient>
<linearGradient id="ledg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#b77bff" stop-opacity=".35"/><stop offset="1" stop-color="#b77bff" stop-opacity="0"/></linearGradient>
<radialGradient id="warm"><stop offset="0" stop-color="#ffcf7a" stop-opacity=".5"/><stop offset=".5" stop-color="#ffb04a" stop-opacity=".18"/><stop offset="1" stop-color="#ffb04a" stop-opacity="0"/></radialGradient>
<radialGradient id="cy"><stop offset="0" stop-color="#3fe8ff" stop-opacity=".42"/><stop offset=".55" stop-color="#2ab0e8" stop-opacity=".14"/><stop offset="1" stop-color="#2ab0e8" stop-opacity="0"/></radialGradient>
<radialGradient id="vig" cx="50%" cy="45%" r="70%"><stop offset=".55" stop-color="#000" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity=".6"/></radialGradient>
${S.join('\n')}
</defs>`;
const style = `<style>#scene .stm{animation:stm 2.4s steps(3) infinite}@keyframes stm{0%{transform:translateY(1px);opacity:.9}100%{transform:translateY(-2px);opacity:.2}}#scene #rt[data-ant="1"] .antp,#scene #rt[data-ant="2"] .antc{display:none}#scene .pend{transform-origin:9px 9px;animation:tick 60s steps(60) infinite}@keyframes tick{to{transform:rotate(360deg)}}@media(prefers-reduced-motion:reduce){#scene *{animation:none!important}}</style>`;
const svg = `<svg id="scene" viewBox="0 0 480 270" preserveAspectRatio="xMidYMid slice" aria-hidden="true">${style}
${defs}
<!-- room shell -->
${B.join('\n')}
<!-- router -->
${rt}
<!-- cables -->
${C.join('\n')}
<!-- foreground -->
${FG.join('\n')}
<rect fill="url(#vig)" x="-40" y="-20" width="560" height="310"/>
</svg>`;
let html = fs.readFileSync(FILE, 'utf8');
html = html.replace(/<!--scene:start-->[\s\S]*?<!--scene:end-->/, `<!--scene:start-->\n${svg}\n<!--scene:end-->`);
fs.writeFileSync(FILE, html);
console.log('ok', svg.length, 'bytes');
