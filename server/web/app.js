'use strict';
const t = (k, v = {}) => (STRINGS[k] ?? k).replace(/\{(\w+)\}/g, (_, n) => v[n]);
// Builds elements with text only, never HTML, so names from files cannot inject anything.
function el(tag, props = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k in e) e[k] = v; else e.setAttribute(k, v);
  }
  e.append(...kids.flat(Infinity).filter(k => k !== null && k !== undefined && k !== false));
  return e;
}
const main = document.getElementById('main'), top_ = document.getElementById('top');
const show = (narrow, ...kids) => { main.className = narrow ? 'narrow' : ''; main.replaceChildren(...kids.flat(Infinity).filter(k => k !== null && k !== undefined && k !== false)); };
class Fail extends Error { constructor(code) { super(t(STRINGS['error_' + code] ? 'error_' + code : 'error_other')); this.code = code; } }
async function api(path, body) {
  let r;
  try { r = await fetch('/api/' + path, body ? { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-Zest': '1' }, body: JSON.stringify(body) } : {}); }
  catch { throw new Fail('offline'); }
  const j = await r.json();
  if (!r.ok) { if (r.status === 401) start(); throw new Fail(j.error); }
  return j;
}
const notice = () => el('p', { className: 'notice', hidden: true, role: 'alert' });
const tell = (n, e) => { n.textContent = '⚠ ' + e.message; n.hidden = false; };
const field = (label, input, help) => el('label', {}, el('span', {}, label), input, help && el('small', {}, help));
const hero = title => [el('div', { className: 'hero' }, el('img', { src: '/logo.png', alt: '' }), el('span', { className: 'name' }, 'Zest'), el('span', { className: 'dim' }, t('by'))), title && el('h1', {}, title)];
function form(submit, label, ...kids) {
  const n = notice(), b = el('button', { className: 'primary wide' }, label);
  const f = el('form', { className: 'card', onsubmit: async e => { e.preventDefault(); n.hidden = true; b.disabled = true; try { await submit(); } catch (x) { tell(n, x); } b.disabled = false; } }, n, kids, b);
  return f;
}
function duration(years) {
  const s = years * 31557600, n = x => Math.round(x).toLocaleString();
  if (s < 1) return t('moment'); if (s < 90) return t('seconds', { n: n(s) }); if (s < 5400) return t('minutes', { n: n(s / 60) }); if (s < 129600) return t('hours', { n: n(s / 3600) });
  if (years < 2) return t('days', { n: n(s / 86400) }); if (years < 1e6) return t('years', { n: n(years) }); return t('ages');
}
function meter(input, kind, setupCode) {
  const m = el('meter', { min: 0, max: 100, value: 0 }), out = el('small', { role: 'status' }), box = el('div', { hidden: true }, m, out);
  let timer, latest = 0;
  input.addEventListener('input', () => {
    clearTimeout(timer);
    timer = setTimeout(async () => {
      const mine = ++latest;
      if (!input.value) { box.hidden = true; return; }
      try {
        const s = await api('strength', { setup_code: setupCode, kind, text: input.value });
        if (mine !== latest) return;
        m.value = Math.min(100, s.bits); m.className = s.ok ? '' : 'weak';
        out.textContent = [(s.ok ? '✓ ' + t('strong') : '⚠ ' + t('weak')) + '.', kind === 'code' && t('guess', { time: duration(s.years) }), ...(s.ok ? [] : s.reasons.map(r => t('reason_' + r)))].filter(Boolean).join(' ');
        box.hidden = false;
      } catch {}
    }, 250);
  });
  return box;
}

function setup(hasCode) {
  const code = el('input', { inputMode: 'numeric', autocomplete: 'one-time-code', required: true, id: 'setup-code' });
  show(true, hero(t('setupTitle')), form(async () => { await api('setup/check', { setup_code: code.value }); details(code.value, hasCode); }, t('continue'), field(t('setupCode'), code, t('setupCodeHelp'))));
  code.focus();
}
function details(setupCode, hasCode) {
  const password = el('input', { type: 'password', autocomplete: 'new-password', required: true, id: 'password' });
  const email = el('input', { type: 'email', autocomplete: 'off', required: !hasCode, id: 'email' });
  const own = el('input', { autocomplete: 'off', spellcheck: false, id: 'own' }), shown = el('p', { className: 'code' });
  const style = el('select', { id: 'style' }, ['words', 'number', 'own'].map(v => el('option', { value: v }, t(v))));
  let made = '';
  const made_ = el('div', { className: 'made' }, shown, el('p', {}, t('writeDown')), el('button', { type: 'button', onclick: () => make() }, t('again')));
  const own_ = el('div', { className: 'own', hidden: true }, field(t('ownCode'), own), meter(own, 'code', setupCode));
  async function make() {
    const mine = style.value === 'own';
    made_.hidden = mine; own_.hidden = !mine;
    if (!mine) { made = (await api('generate', { setup_code: setupCode, style: style.value })).code; shown.textContent = made; }
  }
  style.addEventListener('change', make);
  const account = hasCode ? [el('p', { className: 'dim' }, t('passwordOnly'))] : [el('h2', {}, t('accountTitle')), el('p', { className: 'dim' }, t('accountHelp')), field(t('email'), email), field(t('codeStyle'), style), made_, own_];
  show(true, hero(t('setupTitle')), form(async () => {
    await api('setup', { setup_code: setupCode, password: password.value, email: email.value, code: style.value === 'own' ? own.value : made });
    await start();
  }, t('finish'), account, el('h2', {}, t('passwordTitle')), field(t('password'), password, t('passwordHelp')), meter(password, 'password', setupCode)));
  if (!hasCode) make().catch(() => {});
}
function login() {
  const password = el('input', { type: 'password', autocomplete: 'current-password', required: true, id: 'password' });
  show(true, hero(t('signIn')), form(async () => { await api('login', { password: password.value }); await start(); }, t('signIn'), field(t('password'), password)));
  password.focus();
}

let refresh, view = 0;
// The page is kept in the address, so Back and reload work: #libraries, #devices, #activity, #log or #library-3.
const pages = { devices, activity, log };
async function route() {
  clearTimeout(refresh); const mine = ++view;
  const page = location.hash.slice(1), id = /^library-(\d+)$/.exec(page)?.[1];
  for (const a of top_.querySelectorAll('[data-page]')) if (a.dataset.page === (pages[page] ? page : 'libraries')) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  try {
    if (pages[page]) return await pages[page]();
    const l = id && (await api('libraries')).libraries.find(l => String(l.id) === id);
    if (mine === view) await (l ? items(l) : libraries());
  } catch (e) { if (mine === view) { const n = notice(); show(false, n); tell(n, e); } }
}
window.addEventListener('hashchange', () => { if (top_.childElementCount) route(); });
const count = n => n === 1 ? t('video') : t('videos', { n: n.toLocaleString() });
async function libraries() {
  const list = el('div'), n = notice(), scan = el('button', { onclick: async () => { try { await api('scan', {}); setTimeout(draw, 150); } catch (e) { tell(n, e); } } }, t('scan'));
  const name = el('input', { required: true, maxLength: 100, id: 'name' }), type = el('select', { id: 'type' }, ['films', 'tv', 'home'].map(v => el('option', { value: v }, t(v)))), folders = el('textarea', { rows: 2, required: true, spellcheck: false, id: 'folders' });
  const none = el('p', { className: 'dim', hidden: true }, t('noLibraries'));
  let adding = false;
  const opener = el('button', { onclick: () => { adding = !adding; toggle(); if (adding) name.focus(); } }, t('addLibrary'));
  const add = form(async () => { await api('libraries', { name: name.value.trim(), type: type.value, folders: folders.value.split('\n').map(s => s.trim()).filter(Boolean) }); name.value = folders.value = ''; adding = false; setTimeout(draw, 150); },
    t('add'), el('h2', {}, t('addLibrary')), none, field(t('name'), name), field(t('type'), type), field(t('folders'), folders, t('readOnly')));
  const toggle = () => { add.hidden = !adding && !opener.hidden; opener.textContent = t(adding ? 'cancel' : 'addLibrary'); opener.setAttribute('aria-expanded', String(adding)); };
  toggle();
  show(false, el('div', { className: 'row title' }, el('h1', { className: 'grow' }, t('libraries')), scan, opener), n, add, list);
  const mine = view;
  async function draw() {
    clearTimeout(refresh);
    let r; try { r = await api('libraries'); } catch (e) { if (mine === view) tell(n, e); return; }
    if (mine !== view) return;
    scan.disabled = r.scanning; scan.textContent = t(r.scanning ? 'scanning' : 'scan');
    const empty = !r.libraries.length;
    none.hidden = !empty; scan.hidden = opener.hidden = empty; toggle();
    list.replaceChildren(...r.libraries.map(l => el('section', { className: 'library' },
      el('div', {}, el('h2', {}, l.name), el('p', {}, l.name === t(l.type) ? count(l.count) : `${t(l.type)}, ${count(l.count)}`),
        l.folders.map(f => el('div', { className: 'folder' }, el('small', {}, f.path), !f.available && el('p', { className: 'notice' }, '⚠ ' + t('unavailable')))), l.unplayable > 0 && el('small', {}, l.unplayable === 1 ? t('unplayableOne') : t('unplayable', { n: l.unplayable.toLocaleString() })),
        r.lookups && l.type !== 'home' && el('label', { className: 'check' }, el('input', { type: 'checkbox', checked: l.online, onchange: async e => { try { await api('libraries/online', { id: l.id, online: e.target.checked }); } catch (x) { tell(n, x); } draw(); } }), el('span', {}, t('online')), el('small', {}, t('onlineHelp')))),
      el('div', { className: 'row' }, el('a', { className: 'button', href: '#library-' + l.id, ariaLabel: `${t('view')}: ${l.name}` }, t('view')),
      el('button', { className: 'quiet', ariaLabel: `${t('remove')}: ${l.name}`, onclick: async () => { if (confirm(t('confirmRemove', { name: l.name }))) { try { await api('libraries/remove', { id: l.id }); draw(); } catch (e) { tell(n, e); } } } }, t('remove'))))));
    if (r.scanning) refresh = setTimeout(draw, 1000);
  }
  await draw();
}
// How an online lookup went, or nothing when there is nothing worth saying.
function matchText(i, type) {
  const m = i.match;
  if (!m) return '';
  if (m.state === 'found') return type === 'tv' || m.chosen ? t('matched', { title: m.year ? `${m.title} (${m.year})` : m.title }) : '';
  if (m.state === 'waiting') return t('matchWaiting');
  if (m.state === 'wrong_type') return '⚠ ' + t(type === 'tv' ? 'matchNotSeries' : 'matchNotFilm', { id: m.imdb });
  return '⚠ ' + (m.chosen ? t('matchBadId', { id: m.imdb }) : t('matchMissing'));
}
async function items(l) {
  const mine = view, opened = new Set();
  let last = '', polls = 0;
  const about = (...parts) => parts.filter(Boolean).join(', '), rating = i => i.rating ? '★ ' + i.rating.toFixed(1) : '';
  const fix = (i, name) => l.online && el('button', { className: 'quiet', ariaLabel: `${t('fixMatch')}: ${name}`, onclick: async () => {
    const v = prompt(t(l.type === 'tv' ? 'fixPromptSeries' : 'fixPrompt', { name }), i.match?.imdb || i.imdb || '');
    if (v === null) return;
    try { await api('items/match', { id: i.id, imdb: v.trim() }); polls = 20; await draw(); } catch (e) { alert(e.message); }
  } }, t('fixMatch'));
  const poster = (src, name) => {
    const blank = () => el('div', { className: 'poster blank', ariaHidden: 'true' }, [...name][0]);
    return src ? el('img', { className: 'poster', src: '/api/art?' + src, alt: '', loading: 'lazy', onerror: e => e.target.replaceWith(blank()) }) : blank();
  };
  const film = i => el('article', {}, poster(i.artwork && i.id, i.title), el('strong', {}, i.title),
    el('small', {}, about(i.year, i.certificate, rating(i))), i.genres.length > 0 && el('small', {}, i.genres.join(', ')), i.subtitles.length > 0 && el('small', {}, t('subtitles', { list: i.subtitles.join(', ') })),
    l.online && matchText(i, l.type) && el('small', {}, matchText(i, l.type)), l.type === 'films' && fix(i, i.title));
  const series = list => {
    const i = list[0], key = i.show.toLowerCase();
    return el('section', { className: 'series' }, poster('show-' + i.id, i.show), el('div', {}, el('h2', {}, i.show), l.online && el('p', { className: 'dim' }, matchText(i, 'tv')), fix(i, i.show),
      el('details', { open: opened.has(key), ontoggle: e => opened[e.target.open ? 'add' : 'delete'](key) }, el('summary', {}, list.length === 1 ? t('oneEpisode') : t('episodes', { n: list.length })),
        el('ul', {}, list.map(e => el('li', {}, el('span', { className: 'dim' }, e.episode ? t('episode', { s: e.season, e: e.episode }) : ''), el('span', {}, e.title), el('small', {}, rating(e))))))));
  };
  async function draw() {
    clearTimeout(refresh);
    const r = await api('items?' + l.id);
    if (mine !== view) return;
    if (JSON.stringify(r) !== last) {
      last = JSON.stringify(r);
      const shows = new Map(), rest = [];
      for (const i of r.items) if (l.type === 'tv' && i.show) { const k = i.show.toLowerCase(); shows.set(k, [...(shows.get(k) || []), i]); } else rest.push(i);
      show(false, el('a', { className: 'back', href: '#libraries' }, t('back')), el('div', { className: 'row title' }, el('h1', { className: 'grow' }, l.name), el('span', { className: 'dim' }, count(r.items.length))),
        !r.items.length && el('p', { className: 'dim' }, t('emptyLibrary')), [...shows.values()].map(series), rest.length > 0 && el('div', { className: 'grid' }, rest.map(film)), l.online && el('p', {}, el('small', {}, t('credit'))));
    }
    // After a correction, look again for a while so the result appears by itself.
    if (polls-- > 0 && r.items.some(i => i.match?.chosen && i.match.state === 'waiting')) refresh = setTimeout(() => draw().catch(() => {}), 2000);
  }
  await draw();
}
async function devices() {
  const list = el('div'), n = notice(), mine = view;
  show(false, el('div', { className: 'row title' }, el('h1', {}, t('devices'))), n, list);
  const act = (path, body) => async () => { try { await api('devices/' + path, body); n.hidden = true; } catch (e) { tell(n, e); } draw(); };
  let last = '';
  async function draw() {
    clearTimeout(refresh);
    try {
      const { devices: ds } = await api('devices');
      if (mine !== view) return;
      if (JSON.stringify(ds) !== last) {  // leave the page alone, and the keyboard focus with it, unless something changed
        last = JSON.stringify(ds);
        list.replaceChildren(...(ds.length ? ds.sort((a, b) => b.status.localeCompare(a.status)).map(d => d.status === 'pending'
          ? el('section', { className: 'card pending' }, el('h2', {}, t('isMatch', { name: d.name })), el('p', { className: 'number' }, d.number.slice(0, 3) + ' ' + d.number.slice(3)), el('p', { className: 'dim' }, t('compare')),
            el('div', { className: 'row' }, el('button', { className: 'primary', onclick: act('approve', { id: d.id, number: d.number }) }, t('approve')), el('button', { onclick: act('revoke', { id: d.id }) }, t('reject'))))
          : el('section', { className: 'device row' }, el('div', { className: 'grow' }, el('h2', {}, d.name), el('small', {}, t('approved'))),
            el('button', { className: 'quiet', ariaLabel: `${t('revoke')}: ${d.name}`, onclick: () => confirm(t('confirmRevoke', { name: d.name })) && act('revoke', { id: d.id })() }, t('revoke')))) : [el('p', { className: 'dim' }, t('noDevices'))]));
      }
    } catch (e) { if (mine !== view) return; tell(n, e); }
    refresh = setTimeout(draw, 2000);
  }
  await draw();
}
// Fetches something regularly and redraws only when it changes, to leave the keyboard focus alone.
async function live(path, every, n, draw) {
  const mine = view;
  let last = '';
  const tick = async () => {
    clearTimeout(refresh);
    try {
      const r = await api(path), now = JSON.stringify(r);
      if (mine !== view) return;
      n.hidden = true;
      if (now !== last) { last = now; draw(r); }
    } catch (e) { if (mine !== view) return; tell(n, e); }
    refresh = setTimeout(tick, every);
  };
  await tick();
}
const when = (s, today) => { const d = new Date(s * 1000); return today && d.toDateString() === new Date().toDateString() ? d.toLocaleTimeString([], { timeStyle: 'short' }) : d.toLocaleString([], { dateStyle: 'medium', timeStyle: 'short' }); };
async function activity() {
  const list = el('div'), n = notice(), server = el('p');
  show(false, el('div', { className: 'row title' }, el('h1', {}, t('activity'))), n, list, el('section', { className: 'device' }, el('h2', {}, t('serverNow')), server), el('p', { className: 'after' }, el('small', {}, t('activityHelp'))));
  const title = v => v.show ? [v.show, v.episode && t('episode', { s: v.season, e: v.episode }), v.title].filter(Boolean).join(', ') : v.title;
  await live('activity', 3000, n, r => {
    list.replaceChildren(...(r.devices.length ? r.devices.map(d => el('section', { className: 'device' }, el('h2', {}, d.name),
      d.videos.length ? d.videos.map(v => el('p', {}, t('watching', { title: title(v) }))) : el('p', { className: 'dim' }, t('idle', { time: when(d.last, true) })))) : [el('section', { className: 'device' }, el('p', { className: 'dim' }, t('nobody')))]));
    server.textContent = [r.scanning && t('scanningNow'), r.lookups > 0 && (r.lookups === 1 ? t('lookingUpOne') : t('lookingUp', { n: r.lookups.toLocaleString() }))].filter(Boolean).join(' ') || t('idleServer');
    server.className = r.scanning || r.lookups ? '' : 'dim';
  });
}
async function log() {
  const list = el('ul', { className: 'log' }), none = el('p', { className: 'dim' }), n = notice();
  let events = [];
  const only = el('input', { type: 'checkbox', onchange: () => draw() });
  const draw = () => {
    const shown = events.filter(e => e.problem || !only.checked);
    none.hidden = shown.length > 0; none.textContent = t(only.checked ? 'noProblems' : 'emptyLog');
    list.replaceChildren(...shown.map(e => el('li', {}, el('small', {}, when(e.time)), el('span', {}, (e.problem ? '⚠ ' : '') + t('log_' + e.kind, e.values), e.count > 1 && el('small', {}, ' ' + t('times', { n: e.count.toLocaleString() }))))));
  };
  show(false, el('div', { className: 'title' }, el('h1', {}, t('log')), el('p', { className: 'dim' }, t('logHelp')), el('label', { className: 'check' }, only, el('span', {}, t('problems')))), n, none, list);
  await live('log', 5000, n, r => { events = r.events; draw(); });
}
async function start() {
  clearTimeout(refresh); ++view;
  top_.replaceChildren();
  let s; try { s = await api('state'); } catch (e) { const n = notice(); show(true, hero(''), n); tell(n, e); return; }
  if (s.phase === 'setup') return setup(s.has_code);
  if (s.phase === 'login') return login();
  top_.append(el('div', { className: 'brand' }, el('img', { src: '/logo.png', alt: '' }), 'Zest'), el('nav', {}, ['libraries', 'devices', 'activity', 'log'].map(p => el('a', { 'data-page': p, href: '#' + p }, t(p)))),
    el('button', { className: 'quiet', onclick: async () => { try { await api('logout', {}); } catch {} start(); } }, t('signOut')));
  await route();
}
start();
