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
        m.dispatchEvent(new CustomEvent('rated', { detail: s.ok, bubbles: true }));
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
// Picks a new private code: made at random by the server, or typed in.
function chooser(setupCode) {
  const own = el('input', { autocomplete: 'off', spellcheck: false, id: 'own' }), shown = el('p', { className: 'code' });
  const style = el('select', { id: 'style' }, ['words', 'number', 'own'].map(v => el('option', { value: v }, t(v))));
  // A code that is too easy can still be used, but only on purpose.
  const anyway = el('input', { type: 'checkbox', id: 'anyway' }), anyway_ = el('label', { className: 'check', hidden: true }, anyway, el('span', {}, t('anyway')), el('small', {}, t('anywayHelp')));
  let made = '';
  const made_ = el('div', { className: 'made' }, shown, el('p', {}, t('writeDown')), el('button', { type: 'button', onclick: () => make() }, t('again')));
  const own_ = el('div', { className: 'own', hidden: true }, field(t('ownCode'), own), meter(own, 'code', setupCode), anyway_);
  own_.addEventListener('rated', e => { anyway_.hidden = e.detail; if (e.detail) anyway.checked = false; });
  async function make() {
    const mine = style.value === 'own';
    made_.hidden = mine; own_.hidden = !mine;
    if (!mine) { made = (await api('generate', { setup_code: setupCode, style: style.value })).code; shown.textContent = made; }
  }
  style.addEventListener('change', make);
  return { make, value: () => style.value === 'own' ? { code: own.value, weak: anyway.checked } : { code: made }, fields: [field(t('codeStyle'), style), made_, own_] };
}
function details(setupCode, hasCode) {
  const password = el('input', { type: 'password', autocomplete: 'new-password', required: true, id: 'password' });
  const email = el('input', { type: 'email', autocomplete: 'off', required: !hasCode, id: 'email' }), code = chooser(setupCode);
  const account = hasCode ? [el('p', { className: 'dim' }, t('passwordOnly'))] : [el('h2', {}, t('accountTitle')), el('p', { className: 'dim' }, t('accountHelp')), field(t('email'), email), code.fields];
  show(true, hero(t('setupTitle')), form(async () => {
    await api('setup', { setup_code: setupCode, password: password.value, email: email.value, ...(hasCode ? { code: '' } : code.value()) });
    await start();
  }, t('finish'), account, el('h2', {}, t('passwordTitle')), field(t('password'), password, t('passwordHelp')), meter(password, 'password', setupCode)));
  if (!hasCode) code.make().catch(() => {});
}
function login() {
  const password = el('input', { type: 'password', autocomplete: 'current-password', required: true, id: 'password' });
  show(true, hero(t('signIn')), form(async () => { await api('login', { password: password.value }); await start(); }, t('signIn'), field(t('password'), password)));
  password.focus();
}

let refresh, view = 0;
// The page is kept in the address, so Back and reload work: #libraries, #profiles, #devices, #settings, #activity, #log or #library-3.
const pages = { profiles, devices, settings, activity, log };
async function route() {
  clearTimeout(refresh); const mine = ++view;
  const page = location.hash.slice(1), id = /^library-(\d+)$/.exec(page)?.[1], adding = /^upload(?:-(\d+))?$/.exec(page);
  for (const a of top_.querySelectorAll('[data-page]')) if (a.dataset.page === (pages[page] ? page : 'libraries')) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
  try {
    if (pages[page]) return await pages[page]();
    if (adding) return await upload(adding[1]);
    const l = id && (await api('libraries')).libraries.find(l => String(l.id) === id);
    if (mine === view) await (l ? items(l) : libraries());
  } catch (e) { if (mine === view) { const n = notice(); show(false, n); tell(n, e); } }
}
window.addEventListener('hashchange', () => { if (top_.childElementCount) route(); });
const count = n => n === 1 ? t('video') : t('videos', { n: n.toLocaleString() });
const extras = ['suggest', 'contribute', 'ai'], opened = new Set();  // opened: libraries whose settings are unfolded
// Said wherever details can be asked for or shared.
const promise = more => el('div', { className: 'promise' }, el('h2', {}, t('anonymous')), el('p', {}, t('anonymousHelp')), more);
// Everything that can be chosen about a library. `l` is the one being changed, or nothing for a new one.
function choices(l, lookups = false) {
  const id = k => (l ? 'edit-' : k === 'name' || k === 'type' || k === 'folders' ? '' : 'add-') + k;
  const name = el('input', { required: true, maxLength: 100, id: id('name'), value: l?.name ?? '' }), folders = el('textarea', { rows: Math.max(2, l?.folders.length ?? 0), required: true, spellcheck: false, id: id('folders'), value: l?.folders.map(f => f.path).join('\n') ?? '' });
  const type = el('select', { id: id('type') }, ['films', 'tv', 'home'].map(v => el('option', { value: v, selected: v === l?.type }, t(v)))), again = el('small', { hidden: true, role: 'status' }, t('typeAgain'));
  const tick = (k, on) => el('input', { type: 'checkbox', checked: on, id: id(k) }), box = (k, i) => el('label', { className: 'check' }, i, el('span', {}, t(k)), el('small', {}, t(k + 'Help')));
  const ticks = Object.fromEntries(['online', ...extras].map(k => [k, tick(k, l && l.type !== 'home' ? l[k] : k === 'suggest' || k === 'contribute')])), convert = l && tick('convert', l.convert);
  const sharing = el('div', { className: 'sharing', hidden: true }, promise(), Object.entries(ticks).map(([k, i]) => box(k, i)));
  const offer = (can = lookups) => { lookups = can; sharing.hidden = !lookups || type.value === 'home'; again.hidden = !l || type.value === l.type; for (const k of extras) ticks[k].disabled = !ticks.online.checked; };
  type.addEventListener('change', () => offer()); ticks.online.addEventListener('change', () => offer()); offer();
  const value = () => ({ name: name.value.trim(), type: type.value, folders: folders.value.split('\n').map(s => s.trim()).filter(Boolean), ...(convert && { convert: convert.checked }),
    ...(sharing.hidden ? l ? {} : { online: false } : Object.fromEntries(Object.entries(ticks).filter(([k, i]) => !l || i.checked !== l[k]).map(([k, i]) => [k, i.checked]))) });
  return { name, folders, offer, value, fields: [field(t('name'), name), el('div', {}, field(t('type'), type), again), field(t('folders'), folders, t('readOnly')), sharing, convert && box('convert', convert)] };
}
async function libraries() {
  const list = el('div'), n = notice(), scan = el('button', { onclick: async () => { try { await api('scan', {}); setTimeout(draw, 150); } catch (e) { tell(n, e); } } }, t('scan'));
  const none = el('p', { className: 'dim', hidden: true }, t('noLibraries'));
  const uploader = el('a', { className: 'button', href: '#upload', hidden: true }, t('uploadTitle'));
  let adding = false, editing = false, fresh = choices();
  const opener = el('button', { onclick: () => { adding = !adding; toggle(); if (adding) fresh.name.focus(); } }, t('addLibrary'));
  const add = form(async () => { await api('libraries', fresh.value()); fresh.name.value = fresh.folders.value = ''; adding = false; setTimeout(draw, 150); }, t('add'), el('h2', {}, t('addLibrary')), none, fresh.fields);
  const nudge = el('div'), about = el('div');  // nudge: a question about libraries from before these choices existed
  const toggle = () => { add.hidden = !adding && !opener.hidden; nudge.hidden = about.hidden = !add.hidden || editing; scan.disabled = opener.disabled = editing; opener.textContent = t(adding ? 'cancel' : 'addLibrary'); opener.setAttribute('aria-expanded', String(adding)); };
  toggle();
  show(false, el('div', { className: 'row title' }, el('h1', { className: 'grow' }, t('libraries')), uploader, scan, opener), n, add, nudge, list, about);
  const mine = view;
  // The list is not redrawn while a library is being edited, as that would throw away what has been typed.
  function edit(l, section, lookups) {
    const c = choices(l, lookups), close = async () => { editing = false; await draw(); document.getElementById('edit-' + l.id)?.focus(); };
    const f = form(async () => {
      const v = c.value(), gone = l.folders.filter(f => !v.folders.includes(f.path)).map(f => f.path);
      if (gone.length && !confirm(t('confirmRemoveFolder', { folder: gone.join(', '), name: l.name }))) return;
      if (v.convert && !l.convert && !confirm(t('confirmConvert', { name: v.name }))) return;
      await api('libraries/edit', { id: l.id, ...v }); close();
    }, t('saveChanges'), el('h2', {}, t('editLibrary', { name: l.name })), c.fields);
    f.append(el('button', { type: 'button', className: 'quiet wide', onclick: close }, t('cancel')));
    editing = true; toggle(); section.className = ''; section.replaceChildren(f); c.name.focus();
  }
  async function draw() {
    clearTimeout(refresh);
    if (editing) return;
    let r, c; try { [r, c] = await Promise.all([api('libraries'), api('conversions')]); } catch (e) { if (mine === view) tell(n, e); return; }
    if (mine !== view) return;
    scan.disabled = r.scanning; scan.textContent = t(r.scanning ? 'scanning' : 'scan');
    if (editing) return;
    fresh.offer(r.lookups);
    const off = r.lookups ? r.libraries.filter(l => l.type !== 'home' && !l.asked) : [], any = r.lookups && r.libraries.some(l => l.type !== 'home');
    const answer = on => async () => { try { await api('libraries/answer', { ids: off.map(l => l.id), on }); } catch (e) { tell(n, e); } draw(); };
    nudge.replaceChildren(...(off.length ? [promise([el('p', {}, t('onlineAll', { list: new Intl.ListFormat('en').format(off.map(l => `“${l.name}”`)) })), el('div', { className: 'row' }, el('button', { className: 'primary', onclick: answer(true) }, t('turnOn')), el('button', { className: 'quiet', onclick: answer(false) }, t('notNow')))])] : []));
    about.replaceChildren(...(any && !off.length ? [promise()] : []));
    const empty = !r.libraries.length;
    none.hidden = !empty; scan.hidden = opener.hidden = uploader.hidden = empty; toggle();
    list.replaceChildren(...r.libraries.map(l => {
      const lacking = l.unplayable - l.unreadable, bad = 'bad-' + l.id;
      const on = r.lookups && l.type !== 'home' ? t(l.online ? 'sumOnline' : 'sumOffline') : '';
      const section = el('section', { className: 'library' },
        el('div', {}, el('h2', {}, l.name), el('p', {}, l.name === t(l.type) ? count(l.count) : `${t(l.type)}, ${count(l.count)}`),
          l.folders.map(f => el('div', { className: 'folder' }, el('small', {}, f.path), !f.available && el('p', { className: 'notice' }, '⚠ ' + t('unavailable')))), (on || l.convert) && el('div', { className: 'folder' }, el('small', {}, [on, l.convert && t('sumConvert')].filter(Boolean).join(' '))),
          l.unreadable > 0 && el('details', { className: 'more', open: opened.has(bad), ontoggle: e => { opened[e.target.open ? 'add' : 'delete'](bad); } }, el('summary', {}, l.unreadable === 1 ? t('unreadableOne') : t('unreadable', { n: l.unreadable.toLocaleString() })), el('ul', { className: 'failed' }, c.unreadable.filter(i => i.library === l.id).map(i => el('li', {}, el('small', {}, i.file))))),
          lacking > 0 && el('div', { className: 'folder' }, el('small', {}, lacking === 1 ? t('unplayableOne') : t('unplayable', { n: lacking.toLocaleString() }), !l.convert && ' ' + t('convertHint'))),
          converting(l, c, async id => { try { await api('conversions/retry', { id }); } catch (x) { tell(n, x); } draw(); })),
        el('div', { className: 'row' }, el('a', { className: 'button', href: '#library-' + l.id, ariaLabel: `${t('view')}: ${l.name}` }, t('view')),
          el('button', { id: 'edit-' + l.id, ariaLabel: `${t('edit')}: ${l.name}`, onclick: () => edit(l, section, r.lookups) }, t('edit')),
          el('button', { className: 'quiet', ariaLabel: `${t('remove')}: ${l.name}`, onclick: async () => { if (confirm(t('confirmRemove', { name: l.name }))) { try { await api('libraries/remove', { id: l.id }); draw(); } catch (e) { tell(n, e); } } } }, t('remove'))));
      return section;
    }));
    if (r.scanning) refresh = setTimeout(draw, 1000); else if (r.libraries.some(l => l.convert)) refresh = setTimeout(draw, 5000);
  }
  await draw();
}
// How converting is going in one library, or nothing when it has nothing to do.
function converting(l, c, retry) {
  if (!l.convert) return null;
  const name = i => i.show ? `${i.show} ${i.season}×${String(i.episode).padStart(2, '0')}` : i.title, mine = a => a.filter(i => i.library === l.id), failed = mine(c.failed), waiting = c.waiting[l.id] || 0, key = 'convert-' + l.id;
  const trouble = !c.running ? 'convertAway' : c.trouble ? 'convertNoTools' : '';
  return el('div', { className: 'converting', role: 'status' }, trouble && (waiting > 0 || mine(c.working).length > 0) && el('p', { className: 'notice' }, '⚠ ' + t(trouble)),
    !trouble && mine(c.working).map(i => el('p', {}, t('convertNow', { title: name(i), percent: Math.floor(i.progress * 100) }), el('progress', { max: 1, value: i.progress, ariaLabel: name(i) }))),
    waiting > 0 && el('small', {}, t('convertWaiting', { n: waiting.toLocaleString() })), !waiting && !mine(c.working).length && !failed.length && el('small', {}, t('convertDone')),
    failed.length > 0 && el('details', { className: 'more', open: opened.has(key), ontoggle: e => { opened[e.target.open ? 'add' : 'delete'](key); } }, el('summary', {}, t('convertFailed', { n: failed.length.toLocaleString() })),
      el('ul', { className: 'failed' }, failed.map(i => el('li', {}, el('span', {}, el('b', {}, name(i)), el('small', {}, t('why_' + i.why))), el('button', { className: 'quiet small', ariaLabel: `${t('convertRetry')}: ${name(i)}`, onclick: () => retry(i.id) }, t('convertRetry')))))));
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
// Where an entry's details came from, and what is still to come.
const stepOrder = ['file', 'folder', 'online', 'OMDb', 'TVmaze', 'Wikipedia', 'AI', 'episode', 'poster'];
const steps = i => stepOrder.filter(s => i.steps?.[s]).map(s => [s, i.steps[s]]);
function checklist(i, opened) {
  const all = steps(i), key = 'steps-' + i.id;
  if (!all.length) return null;
  const waiting = all.filter(([, how]) => how === 'waiting').length;
  return el('details', { className: 'steps', open: opened.has(key), ontoggle: e => { e.stopPropagation(); opened[e.target.open ? 'add' : 'delete'](key); } }, el('summary', {}, t(waiting ? 'stepsWaiting' : 'steps')),
    el('ul', {}, all.map(([s, how]) => el('li', { className: how }, el('span', {}, t('step_' + s)), el('span', {}, t('how_' + how))))));
}
function progress(list) {  // for the whole library
  const n = s => list.filter(i => s.some(x => i.steps?.[x] === 'waiting')).length, of = [['toComeOnline', n(['online', 'OMDb', 'TVmaze', 'Wikipedia', 'AI', 'episode'])], ['toComePoster', n(['poster'])]].filter(([, c]) => c);
  return of.length ? of.map(([k, c]) => t(k, { n: c.toLocaleString() })).join(' ') : t('allLooked');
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
  const lacks = i => i.needs === 'unreadable' ? t('cantRead') : i.needs ? t('needsConverting') : '';
  const poster = (src, name) => {
    const blank = () => el('div', { className: `poster blank ink${[...name].reduce((n, c) => (n * 31 + c.codePointAt(0)) & 0xffff, 0) % 6}`, ariaHidden: 'true' }, el('span', {}, name));
    return src ? el('img', { className: 'poster', src: '/api/art?' + src, alt: '', loading: 'lazy', onerror: e => e.target.replaceWith(blank()) }) : blank();
  };
  const film = i => el('article', {}, poster(i.artwork && i.id, i.title), el('strong', {}, i.title),
    el('small', {}, about(i.year, i.certificate, rating(i))), lacks(i) && el('small', {}, lacks(i)), i.genres.length > 0 && el('small', {}, i.genres.join(', ')), i.subtitles.length > 0 && el('small', {}, t('subtitles', { list: i.subtitles.join(', ') })),
    l.online && matchText(i, l.type) && el('small', {}, matchText(i, l.type)), checklist(i, opened), l.type === 'films' && fix(i, i.title));
  const series = list => {
    const i = list[0], key = i.show.toLowerCase();
    return el('section', { className: 'series' }, poster('show-' + i.id, i.show), el('div', {}, el('h2', {}, i.show), l.online && el('p', { className: 'dim' }, matchText(i, 'tv')), checklist(i, opened), fix(i, i.show),
      el('details', { open: opened.has(key), ontoggle: e => opened[e.target.open ? 'add' : 'delete'](key) }, el('summary', {}, list.length === 1 ? t('oneEpisode') : t('episodes', { n: list.length })),
        el('ul', {}, list.map(e => el('li', {}, el('span', { className: 'dim' }, e.episode ? t('episode', { s: e.season, e: e.last ? `${e.episode}–${e.last}` : e.episode }) : ''), el('span', {}, e.title), el('small', {}, about(lacks(e), rating(e)))))))));
  };
  async function draw() {
    clearTimeout(refresh);
    const r = await api('items?' + l.id);
    if (mine !== view) return;
    if (JSON.stringify(r) !== last) {
      last = JSON.stringify(r);
      const shows = new Map(), rest = [];
      for (const i of r.items) if (l.type === 'tv' && i.show) { const k = i.show.toLowerCase(); shows.set(k, [...(shows.get(k) || []), i]); } else rest.push(i);
      show(false, el('a', { className: 'back', href: '#libraries' }, t('back')), el('div', { className: 'row title' }, el('h1', { className: 'grow' }, l.name), el('span', { className: 'dim' }, count(r.items.length)), el('a', { className: 'button', href: '#upload-' + l.id }, t('uploadTitle'))),
        !r.items.length && el('p', { className: 'dim' }, t('emptyLibrary')), l.online && r.items.length > 0 && el('p', { className: 'dim progress' }, progress(r.items)), [...shows.values()].map(series), rest.length > 0 && el('div', { className: 'grid' }, rest.map(film)), l.online && el('p', {}, el('small', {}, t('credit'), ' ', el('a', { href: 'https://creativecommons.org/licenses/by-sa/4.0/', rel: 'noreferrer', target: '_blank' }, 'CC BY-SA 4.0'))));
    }
    // After a correction, look again for a while so the result appears by itself.
    if (polls-- > 0 && r.items.some(i => i.match?.chosen && i.match.state === 'waiting')) refresh = setTimeout(() => draw().catch(() => {}), 2000);
  }
  await draw();
}
const ageText = n => n < 0 ? t('ageAny') : n === 0 ? t('ageAll') : t('ageUpTo', { n });
async function profiles() {
  const mine = view, list = el('div'), box = el('div'), n = notice();
  let r;
  const opener = el('button', { onclick: () => edit() }, t('addProfile'));
  show(false, el('div', { className: 'title' }, el('div', { className: 'row' }, el('h1', { className: 'grow' }, t('profiles')), opener), el('p', { className: 'dim' }, t('profilesHelp'))), n, box, list);
  function edit(p) {
    const name = el('input', { required: true, maxLength: 50, value: p?.name ?? '', id: 'profile-name' });
    const pin = el('input', { inputMode: 'numeric', pattern: '[0-9]{4,8}', maxLength: 8, autocomplete: 'off', id: 'pin' }), noPin = el('input', { type: 'checkbox', onchange: () => { pin.disabled = noPin.checked; if (noPin.checked) pin.value = ''; } });
    const ages = [-1, 0, 8, 12, 13, 15, 17], now = p?.age ?? -1;
    const age = el('select', { id: 'age' }, (ages.includes(now) ? ages : [...ages, now].sort((a, b) => a - b)).map(a => el('option', { value: a, selected: a === now }, ageText(a))));
    const check = (text, on, change, help) => { const i = el('input', { type: 'checkbox', checked: on, onchange: change ?? (() => {}) }); return [i, el('label', { className: 'check' }, i, el('span', {}, text), help && el('small', {}, help))]; };
    const some = r.libraries.map(l => [l.id, ...check(l.name, !p?.restricted || p.libraries.includes(l.id))]), pick = el('div', { className: 'picks', hidden: !p?.restricted }, some.map(x => x[2]));
    const [all, all_] = check(t('allLibraries'), !p?.restricted, () => { pick.hidden = all.checked; }), [history, history_] = check(t('history'), p?.history ?? true, null, t('historyHelp')), [next, next_] = check(t('nextEpisode'), p?.next_episode ?? true, null, t('nextEpisodeHelp'));
    const choose = (id, now, first) => el('select', { id }, [...first, ...languages(now)].map(([v, text]) => el('option', { value: v, selected: v === (now ?? '') }, text)));
    const audio = choose('profile-audio', p?.audio, [['', t('originalSound')]]), subs = choose('profile-subtitles', p?.subtitles, [['', t('deviceChoice')], ['off', t('noSubtitles')]]);
    const layout = el('select', { id: 'profile-layout' }, ['', 'library', 'categories'].map(v => el('option', { value: v, selected: v === (p?.layout ?? '') }, t(v ? 'layout_' + v : 'serverChoice'))));
    const close = () => { box.replaceChildren(); opener.hidden = false; };
    opener.hidden = true;
    const f = form(async () => {
      const body = { audio: audio.value, subtitles: subs.value, layout: layout.value, name: name.value.trim(), age: Number(age.value), restricted: !all.checked, libraries: some.filter(x => x[1].checked).map(x => x[0]), history: history.checked, next_episode: next.checked };
      if (p) body.id = p.id;
      if (noPin.checked) body.pin = ''; else if (pin.value || !p) body.pin = pin.value;
      await api('profiles', body); close(); await draw();
    }, t('save'), el('h2', {}, p ? t('editProfile', { name: p.name }) : t('addProfile')), field(t('name'), name),
      field(t('pin'), pin, t(p?.pin ? 'pinKeep' : 'pinHelp')), p?.pin && el('label', { className: 'check' }, noPin, el('span', {}, t('pinRemove'))), field(t('age'), age, t('ageHelp')),
      el('fieldset', {}, el('legend', {}, t('showLibraries')), all_, pick), field(t('audioLanguage'), audio, t('audioHelp')), field(t('subtitleLanguage'), subs), field(t('layout'), layout, t('profileLayoutHelp')), history_, next_);
    f.append(el('button', { type: 'button', className: 'quiet wide', onclick: close }, t('cancel')));
    box.replaceChildren(f); name.focus();
  }
  async function draw() {
    const got = await api('profiles');
    if (mine !== view) return;
    r = got;
    list.replaceChildren(...r.profiles.map(p => {
      const names = r.libraries.filter(l => p.libraries.includes(l.id)).map(l => l.name);
      return el('section', { className: 'device row' }, el('div', { className: 'grow' }, el('h2', {}, p.name), el('p', { className: 'dim' }, [t(p.pin ? 'hasPin' : 'noPin'), ageText(p.age), p.restricted ? (names.length ? t('onlyLibraries', { list: names.join(', ') }) : t('noneAllowed')) : t('seesAll'), !p.history && t('noHistory'), !p.next_episode && t('noNextEpisode'), p.layout && t('layout') + ': ' + t('layout_' + p.layout)].filter(Boolean).join('. ') + '.')),
        el('button', { ariaLabel: `${t('edit')}: ${p.name}`, onclick: () => edit(p) }, t('edit')),
        r.profiles.length > 1 && el('button', { className: 'quiet', ariaLabel: `${t('remove')}: ${p.name}`, onclick: async () => { if (!confirm(t('confirmRemoveProfile', { name: p.name }))) return; try { await api('profiles/remove', { id: p.id }); box.replaceChildren(); opener.hidden = false; await draw(); } catch (e) { tell(n, e); } } }, t('remove')));
    }));
  }
  await draw();
}
async function devices() {
  const list = el('div'), n = notice(), auto = el('p', { hidden: true }, t('letInNow') + ' ', el('a', { href: '#settings' }, t('letInChange'))), mine = view, made = el('div'); let waiting = '';
  show(false, el('div', { className: 'row title' }, el('h1', {}, t('devices'))), n, auto, list,
    part(t('addTv'), t('addTvHelp'), t('makeCode'), done => {
      const name = el('input', { required: true, maxLength: 50, autocomplete: 'off', id: 'tv-name' });
      return form(async () => {
        const r = await api('devices/code', { name: name.value }); waiting = r.id;
        made.replaceChildren(el('section', { className: 'card pending' }, el('h2', {}, t('enterOnTv', { name: name.value.trim() })), el('p', { className: 'number long' }, r.code), el('p', { className: 'dim' }, t('codeOnce'))));
        done(); draw();
      }, t('makeCode'), field(t('tvName'), name));
    }), made);
  const act = (path, body) => async () => { try { await api('devices/' + path, body); n.hidden = true; } catch (e) { tell(n, e); } draw(); };
  let last = '';
  async function draw() {
    clearTimeout(refresh);
    try {
      const { devices: ds, let_in } = await api('devices');
      if (mine !== view) return;
      auto.hidden = !let_in;
      if (waiting && !ds.some(d => d.id === waiting)) { waiting = ''; made.replaceChildren(); }  // used, taken back or too old
      if (JSON.stringify(ds) !== last) {  // leave the page alone, and the keyboard focus with it, unless something changed
        last = JSON.stringify(ds);
        list.replaceChildren(...(ds.length ? ds.sort((a, b) => b.status.localeCompare(a.status)).map(d => d.status === 'pending'
          ? el('section', { className: 'card pending' }, el('h2', {}, t('isMatch', { name: d.name })), el('p', { className: 'number' }, d.number.slice(0, 3) + ' ' + d.number.slice(3)), el('p', { className: 'dim' }, t('compare')),
            el('div', { className: 'row' }, el('button', { className: 'primary', onclick: act('approve', { id: d.id, number: d.number }) }, t('approve')), el('button', { onclick: act('revoke', { id: d.id }) }, t('reject'))))
          : d.status === 'code' ? el('section', { className: 'device row' }, el('div', { className: 'grow' }, el('h2', {}, d.name), el('small', {}, t('codeWaiting'))), el('button', { className: 'quiet', ariaLabel: `${t('cancelCode')}: ${d.name}`, onclick: act('revoke', { id: d.id }) }, t('cancelCode')))
          : el('section', { className: 'device row' }, el('div', { className: 'grow' }, el('h2', {}, d.name), el('small', {}, d.since ? t(d.alone ? 'approvedAlone' : 'approvedOn', { date: new Date(d.since * 1000).toLocaleDateString(undefined, { dateStyle: 'medium' }) }) : t('approved'))),
            el('button', { className: 'quiet', ariaLabel: `${t('revoke')}: ${d.name}`, onclick: () => confirm(t('confirmRevoke', { name: d.name })) && act('revoke', { id: d.id })() }, t('revoke')))) : [el('p', { className: 'dim' }, t('noDevices'))]));
      }
    } catch (e) { if (mine !== view) return; tell(n, e); }
    refresh = setTimeout(draw, 2000);
  }
  await draw();
}
// A setting whose form opens only when asked for, so a new code is never mistaken for the one in use.
function part(title, help, label, build) {
  const body = el('div'), done = el('p', { className: 'done', role: 'status' }), b = el('button', { onclick: () => toggle(!body.childElementCount) }, label);
  function toggle(open, text = '') {
    body.replaceChildren(...(open ? [build(m => { toggle(false, m); b.focus(); })] : []));
    b.textContent = open ? t('cancel') : label; b.setAttribute('aria-expanded', String(open)); done.textContent = text;
    if (open) body.querySelector('input').focus();
  }
  b.setAttribute('aria-expanded', 'false');
  return el('section', { className: 'device' }, el('div', { className: 'row' }, el('div', { className: 'grow' }, el('h2', {}, title), el('p', { className: 'dim' }, help)), b), done, body);
}
const password = id => el('input', { type: 'password', autocomplete: 'current-password', required: true, id });
async function settings() {
  const n = notice(), letIn = el('div'), looks = el('div'), box = el('div'), ask = el('div'), started = el('div');
  show(false, el('div', { className: 'row title' }, el('h1', {}, t('settings'))), n, looks, letIn,
    el('section', { className: 'device' }, el('h2', {}, t('remote')), el('p', { className: 'dim' }, t('remoteHelp')), box, ask),
    part(t('codeStyle'), t('codeHelp'), t('changeCode'), done => {
      const email = el('input', { type: 'email', autocomplete: 'off', required: true, id: 'email' }), code = chooser(), old = password('code-current');
      code.make().catch(() => {});
      return form(async () => { await api('code', { current: old.value, email: email.value, ...code.value() }); done('✓ ' + t('codeChanged', { email: email.value.trim() })); }, t('saveCode'),
        field(t('email'), email, t('codeEmailHelp')), code.fields, field(t('currentPassword'), old));
    }),
    part(t('adminPassword'), t('adminPasswordHelp'), t('changePassword'), done => {
      const old = password('password-current'), next = el('input', { type: 'password', autocomplete: 'new-password', required: true, id: 'password' });
      return form(async () => { await api('password', { current: old.value, password: next.value }); done('✓ ' + t('passwordChanged')); }, t('changePassword'),
        field(t('currentPassword'), old), field(t('newPassword'), next), meter(next, 'password'));
    }), started, el('p', { className: 'after' }, el('small', {}, t('forgotten'))));

  const mine = view;
  async function general(moved) {  // moved: the keyboard was on a button that this replaces
    let s; try { s = await api('settings'); } catch (e) { if (mine === view) tell(n, e); return; }
    if (mine !== view) return;
    const set = async body => { await api('settings', body); n.hidden = true; await general(true); };
    letIn.replaceChildren(s.let_in
      ? el('section', { className: 'device' }, el('div', { className: 'row' }, el('div', { className: 'grow' }, el('h2', {}, t('letInOn')), el('p', { className: 'dim' }, t('letInHelp'))), el('button', { onclick: () => set({ let_in: false }).catch(e => tell(n, e)) }, t('turnOff'))))
      : part(t('letIn'), t('letInHelp'), t('turnOn'), () => {
        const old = password('let-in-current');
        return form(() => set({ let_in: true, current: old.value }), t('letInTurnOn'), s.easy_code && el('p', { className: 'notice' }, '⚠ ' + t('letInEasy')), field(t('currentPassword'), old));
      }));
    if (moved) letIn.querySelector('button').focus();
    const way = el('select', { id: 'layout', onchange: () => set({ layout: way.value }).catch(e => tell(n, e)) }, ['library', 'categories'].map(v => el('option', { value: v, selected: v === s.layout }, t('layout_' + v))));
    looks.replaceChildren(el('section', { className: 'device' }, el('h2', {}, t('layout')), field(t('layoutFor'), way, t('layoutHelp'))));
    const v = s.started, rows = [['version', v.version], ['devicePort', v.port], ['adminPort', v.admin_port], ['adminFrom', t(v.admin_home ? 'homeNetwork' : 'thisServer')], ['foundAtHome', t(v.discovery ? 'yes' : 'no')], ['zestService', v.service || t('notUsed')], ['converter', t(v.converter ? 'running' : 'notRunning')]];
    started.replaceChildren(el('section', { className: 'device' }, el('h2', {}, t('started')), el('p', { className: 'dim' }, t('startedHelp')), el('dl', {}, rows.map(([k, x]) => [el('dt', {}, t(k)), el('dd', {}, String(x))]))));
  }

  let now = {}, look;
  const send = (path, body) => async () => { try { await api(path, body); n.hidden = true; } catch (e) { tell(n, e); } look(); };
  function open() {
    const close = () => { ask.replaceChildren(); box.hidden = false; look(); };
    const old = password('remote-password');
    const f = form(async () => { await api('remote', { on: true, current: old.value }); close(); }, t('remoteOn'), el('h2', {}, t('remoteOnTitle')),
      now.easy_code && el('p', { className: 'notice' }, '⚠ ' + t(now.let_in ? 'remoteEasyAlone' : 'remoteEasy')), field(t('currentPassword'), old));
    f.append(el('button', { type: 'button', className: 'quiet wide', onclick: close }, t('cancel')));
    box.hidden = true; ask.replaceChildren(f); f.querySelector('input').focus();
  }
  await general();
  if (mine === view) look = await live('remote', 2000, n, r => {
    now = r;
    const v = { outside: r.outside, port: r.port, home: r.home, address: r.address ? `${r.address}:${r.outside}` : '' };
    const state = !r.available ? 'none' : r.state, good = state === 'ready';
    // How to open the port by hand, when the router would not do it for us.
    const steps = state === 'closed' && el('ol', { className: 'todo' }, (r.router === 'refused' ? ['remoteAllow', 'remoteForward'] : ['remoteForward']).map(k => el('li', {}, t(k, v))));
    const help = good && r.let_in ? 'remote_ready_alone' : `remote_${state}_help`;
    box.replaceChildren(el('div', { className: 'state' }, el('h3', { role: 'status' }, (good ? '✓ ' : ['off', 'none', 'checking'].includes(state) ? '' : '⚠ ') + t('remote_' + state, v)),
      STRINGS[help] && el('p', { className: 'dim' }, t(help, v)), steps,
      r.on && v.address && el('p', {}, t('remoteAddress', v)), r.on && r.checked && el('small', {}, t('remoteChecked', { time: when(r.checked, true) })),
      r.available && el('div', { className: 'row after' }, r.wanted ? [state !== 'checking' && el('button', { onclick: send('remote/check', {}) }, t('remoteCheck')), el('button', { className: 'quiet', onclick: send('remote', { on: false }) }, t('remoteOff'))]
        : el('button', { onclick: open }, t('remoteOn')))));
  });
}
// Every language the apps offer, by its name here, and whatever is chosen now.
function languages(now) {
  const codes = 'ar bg cs da de el en es et fa fi fr he hi hr hu id it ja ko lt lv ms nl no pl pt ro ru sk sl sr sv ta te th tr uk ur vi zh'.split(' '), names = new Intl.DisplayNames(undefined, { type: 'language' });
  if (now && now !== 'off' && !codes.includes(now)) codes.push(now);
  return codes.map(c => { let name = c; try { name = names.of(c); } catch {} return [c, name]; }).sort((a, b) => a[1].localeCompare(b[1]));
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
  return tick;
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
  top_.append(el('div', { className: 'brand' }, el('img', { src: '/logo.png', alt: '' }), 'Zest'), el('nav', {}, ['libraries', 'profiles', 'devices', 'settings', 'activity', 'log'].map(p => el('a', { 'data-page': p, href: '#' + p }, t(p)))),
    el('button', { className: 'quiet', onclick: async () => { try { await api('logout', {}); } catch {} start(); } }, t('signOut')));
  await route();
}
start();
