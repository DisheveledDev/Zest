'use strict';
// Adding videos from this computer. Sending goes on while other pages of the web admin are open, so what is being sent is kept here.
const kinds = { video: ['mp4', 'm4v', 'mov', 'mkv', 'avi', 'webm', 'ts', 'm2ts', 'mpg', 'mpeg', 'wmv', 'flv'], beside: ['jpg', 'jpeg', 'png', 'srt', 'vtt', 'ass', 'nfo'] };
const ending = n => n.slice(n.lastIndexOf('.') + 1).toLowerCase(), isVideo = f => kinds.video.includes(ending(f.path)), base = p => p.slice(p.lastIndexOf('/') + 1), stem = p => base(p).replace(/\.[^.]*$/, '');
const size = n => { const u = ['B', 'KB', 'MB', 'GB', 'TB']; let i = 0; while (n >= 1000 && i < 4) { n /= 1000; ++i; } return `${n.toLocaleString(undefined, { maximumFractionDigits: n < 10 && i > 1 ? 1 : 0 })} ${u[i]}`; };
const PIECE = 8 << 20, sending = new Map();  // upload ID -> { files, stop }
const queue = [];
let busy = false;
window.addEventListener('beforeunload', e => { if (sending.size) e.preventDefault(); });

// Everything in what was dropped, looking inside folders too.
async function dropped(items) {
  const out = [], walk = async (entry, at) => {
    if (entry.name.startsWith('.')) return;
    if (entry.isFile) { const file = await new Promise((y, n) => entry.file(y, n)); out.push({ file, path: at + entry.name }); return; }
    const reader = entry.createReader();
    for (;;) { const some = await new Promise((y, n) => reader.readEntries(y, n)); if (!some.length) break; for (const e of some) await walk(e, at + entry.name + '/'); }
  };
  for (const e of [...items].map(i => i.webkitGetAsEntry?.()).filter(Boolean)) await walk(e, '');
  return out;
}
// Which video a picture or subtitle goes with: the one whose name it starts with, or the same episode, or the only video in its folder.
function ownerOf(f, drafts) {
  if (drafts.length === 1) return drafts[0];
  const n = stem(f.path).toLowerCase(), folder = p => p.slice(0, p.lastIndexOf('/') + 1), number = p => /s(\d+)[ ._-]*e(\d+)|(\d+)x(\d+)/i.exec(base(p))?.slice(1).filter(Boolean).map(Number).join('x');
  const named = drafts.filter(d => n.startsWith(stem(d.video.path).toLowerCase())).sort((a, b) => stem(b.video.path).length - stem(a.video.path).length)[0];
  if (named) return named;
  const e = number(f.path), same = e ? drafts.filter(d => number(d.video.path) === e) : [];
  if (same.length === 1) return same[0];
  const near = folder(f.path) ? drafts.filter(d => folder(d.video.path) && folder(f.path).startsWith(folder(d.video.path))) : [];
  return near.length === 1 ? near[0] : null;
}

async function send(id, files) {
  const mine = { files, stop: false };
  sending.set(id, mine);
  try {
    for (let n = 0; n < files.length && !mine.stop; ++n) {
      const file = files[n];
      let at = 0, tries = 0;
      while (file && at < file.size && !mine.stop) {
        try {
          const r = await fetch(`/api/uploads/part?${id}.${n}.${at}`, { method: 'POST', headers: { 'Content-Type': 'application/octet-stream', 'X-Zest': '1' }, body: file.slice(at, at + PIECE) });
          const j = await r.json();
          if (r.status === 400) { mine.stop = true; mine.why = j.error; break; }
          if (!r.ok) throw new Error();
          at = j.size; tries = 0; mine.shown?.();
        } catch {
          // The connection dropped, or someone signed out. The server says how far it got, so nothing is sent twice.
          if (++tries > 60) { mine.stop = true; mine.why = 'offline'; break; }
          await new Promise(y => setTimeout(y, Math.min(tries, 10) * 1000));
        }
      }
    }
  } finally { sending.delete(id); mine.shown?.(); }
  if (mine.why && mine.why !== 'upload_gone') troubles.set(id, mine.why);
}
const troubles = new Map();
async function sendAll() {
  if (busy) return;
  busy = true;
  while (queue.length) { const [id, files] = queue.shift(); await send(id, files); }
  busy = false;
}

async function upload(wanted) {
  const mine = view, here = () => mine === view, n = notice();
  const { libraries } = await api('libraries');
  if (!here()) return;
  if (!libraries.length) { location.hash = '#libraries'; return; }
  const library = el('select', { id: 'upload-library' }, libraries.map(l => el('option', { value: l.id, selected: String(l.id) === wanted }, l.name)));
  const lib = () => libraries.find(l => String(l.id) === library.value);
  const where = el('select', { id: 'upload-folder' }), where_ = el('div', {}, field(t('uploadFolder'), where));
  const picker = el('input', { type: 'file', multiple: true, id: 'upload-files', accept: [...kinds.video, ...kinds.beside].map(e => '.' + e).join(','), className: 'unseen' });
  const zone = el('label', { className: 'drop', htmlFor: 'upload-files' }, el('strong', {}, t('uploadDrop')), el('span', { className: 'button' }, t('uploadChoose')), el('small', {}, t('uploadDropHelp')), picker);
  const list = el('div'), loose_ = el('div'), going = el('div', { className: 'after' }), start_ = el('button', { className: 'primary' });
  let drafts = [], loose = [];
  const folders = () => { const f = lib().folders.filter(f => f.available); where.replaceChildren(el('option', { value: '' }, t('uploadAnyFolder')), ...f.map(f => el('option', { value: f.path }, f.path))); where_.hidden = f.length < 2; };
  library.addEventListener('change', () => { folders(); for (const d of drafts) { d.fields = null; d.matches = null; d.imdb = ''; consider(d, true); } });
  where.addEventListener('change', () => drafts.forEach(d => consider(d)));

  function add(files) {
    n.hidden = true;
    const fresh = files.filter(isVideo).map(video => ({ video, others: [], fields: null, imdb: '', turn: 0 }));
    drafts.push(...fresh);
    const rest = files.filter(f => !isVideo(f)), odd = rest.filter(f => !kinds.beside.includes(ending(f.path)));
    if (odd.length) tell(n, { message: t('uploadOdd', { list: new Intl.ListFormat('en').format(odd.slice(0, 5).map(f => base(f.path))) }) });
    loose.push(...rest.filter(f => !odd.includes(f)));
    settle();
    fresh.forEach(d => consider(d, true));
  }
  function settle() {  // finds each picture and subtitle its video
    for (const f of [...loose]) { const d = drafts.length && ownerOf(f, drafts); if (d) { d.others.push(f); loose = loose.filter(x => x !== f); if (d.plan) consider(d); } }
    draw();
  }
  const files = d => [d.video, ...d.others];
  const ask = d => ({ library: Number(library.value), folder: where.value, files: files(d).map(f => ({ name: f.path, size: f.file.size, language: f.language || '' })), ...(d.fields || {}) });
  // Works out where a video goes. The first time, it also looks the title up.
  async function consider(d, look) {
    const turn = ++d.turn;
    d.problem = '';
    try {
      const p = await api('uploads/plan', ask(d));
      if (turn !== d.turn || !here()) return;
      d.plan = p;
      if (!d.fields) { d.fields = Object.fromEntries(['title', 'year', 'season', 'episode', 'last', 'name'].map(k => [k, p[k]])); d.imdb = p.imdb; }
    } catch (e) { if (turn === d.turn) { d.plan = null; d.problem = e.message; } }
    paint(d);
    if (look && d.plan) lookings = lookings.then(() => find(d)).catch(() => {});  // one at a time
  }
  let lookings = Promise.resolve();
  async function find(d) {
    if (!here() || !drafts.includes(d) || !lib().online || lib().type === 'home' || !d.fields?.title) return;
    d.looking = true; paint(d);
    const { title, year, season, episode } = d.fields;
    try {
      const r = await api('uploads/look', { library: Number(library.value), title, year, season, episode });
      if (d.fields.title === title && d.fields.year === year) {
        d.matches = r.matches; d.away = r.away;
        if (r.best >= 0) { const m = r.matches[r.best]; d.imdb = m.imdb; d.fields.title = m.title; if (m.year) d.fields.year = m.year; } else d.imdb = '';
        if (r.name && d.fields.episode === episode && d.fields.season === season) d.fields.name = r.name;
      }
    } catch { d.away = true; }
    d.looking = false;
    await consider(d);
  }
  async function pick(d, imdb) {
    d.imdb = imdb;
    const m = (d.matches || []).find(m => m.imdb === imdb);
    if (m) {
      d.fields.title = m.title; if (m.year) d.fields.year = m.year;
      if (lib().type === 'tv') try { const r = await api('uploads/look', { library: Number(library.value), ...d.fields, imdb }); if (r.name && d.imdb === imdb) d.fields.name = r.name; } catch {}
    }
    consider(d);
  }

  // One video and everything that goes with it. Boxes that are being typed in are left as they are.
  function card(d) {
    let timer;
    const later = look => { clearTimeout(timer); timer = setTimeout(() => consider(d, look), 400); };
    const box = (k, number) => {
      const i = el('input', { ...(number ? { type: 'number', min: k === 'season' ? 0 : 1, max: 9999 } : { maxLength: 200 }), 'data-field': k });
      i.addEventListener('input', () => { d.fields[k] = number ? Number(i.value) || 0 : i.value; if (k === 'title' || k === 'year') d.imdb = ''; later(); });
      if (k === 'title') i.addEventListener('change', () => { lookings = lookings.then(() => find(d)).catch(() => {}); });
      return i;
    };
    const inputs = { title: box('title'), year: box('year', true), season: box('season', true), episode: box('episode', true), last: box('last', true), name: box('name') };
    const label = (k, text) => el('label', { className: 'f-' + k }, el('span', {}, text), inputs[k]);
    const match = el('select', { onchange: () => pick(d, match.value) }), match_ = field(t('uploadMatch'), match), said = el('small', { role: 'status' }), fields = el('div', { className: 'facts' });
    const heading = el('h2'), goes = el('p', { className: 'path' }), warn = el('p', { className: 'notice', hidden: true }), rows = el('ul', { className: 'parts' });
    const root = el('section', { className: 'card upload' }, el('div', { className: 'row' }, heading, el('button', { className: 'quiet', onclick: () => { drafts = drafts.filter(x => x !== d); loose.push(...d.others); settle(); } }, t('uploadLeaveOut'))), fields, match_, said, warn, goes, rows);
    d.paint = () => {
      const type = lib().type, p = d.plan;
      heading.textContent = base(d.video.path);
      const wantedFields = !d.fields ? [] : type === 'tv' ? ['title', 'year', 'season', 'episode', 'last', 'name'] : type === 'films' ? ['title', 'year'] : ['title'];
      if (fields.dataset.for !== wantedFields.join()) { fields.dataset.for = wantedFields.join(); fields.className = 'facts ' + type; fields.replaceChildren(...wantedFields.map(k => label(k, t('upload_' + (k === 'title' && type === 'tv' ? 'series' : k))))); }
      for (const k of wantedFields) if (document.activeElement !== inputs[k]) inputs[k].value = d.fields[k] || (k === 'season' ? d.fields[k] : '');
      match_.hidden = !d.matches?.length;
      if (d.matches) { match.replaceChildren(el('option', { value: '' }, t('uploadNoMatch')), ...d.matches.map(m => el('option', { value: m.imdb }, m.year ? `${m.title} (${m.year})` : m.title))); match.value = d.imdb; }
      said.textContent = d.looking ? t('uploadLooking') : d.away ? t('uploadAway') : d.matches && !d.matches.length ? t('uploadNothing') : ''; said.hidden = !said.textContent;
      const trouble = d.problem || (!p ? '' : p.missing.includes('title') ? t(type === 'tv' ? 'uploadNoSeries' : 'uploadNoTitle') : p.missing.length ? t('uploadNoEpisode') : p.taken ? t('error_upload_taken') : !p.space ? t('error_upload_space') : p.have ? t(type === 'tv' ? 'uploadHaveEpisode' : 'uploadHaveFilm') : '');
      warn.hidden = !trouble; warn.textContent = '⚠ ' + trouble;
      goes.hidden = !p?.folder; if (p) goes.replaceChildren(el('span', { className: 'dim' }, t('uploadGoes') + ' '), `${p.root}/${p.folder}/`.replace(/\//g, '/\u200b'));
      rows.replaceChildren(...files(d).map((f, i) => {
        const x = p?.files[i];
        const tongue = x?.kind === 'subtitles' && el('select', { ariaLabel: t('uploadLanguage', { name: base(f.path) }), onchange: e => { f.language = e.target.value; consider(d); } }, tongues(x.language).map(([v, name]) => el('option', { value: v, selected: v === x.language }, name)));
        return el('li', {}, el('span', {}, x?.goal || base(f.path), x && !x.goal && !p.missing.length && el('small', {}, ' ' + t('uploadIgnored')), el('small', {}, base(f.path) === x?.goal ? size(f.file.size) : `${base(f.path)}, ${size(f.file.size)}`)), tongue,
          i > 0 && el('button', { className: 'quiet', ariaLabel: `${t('uploadLeaveOut')}: ${base(f.path)}`, onclick: () => { d.others = d.others.filter(o => o !== f); consider(d); } }, t('uploadLeaveOut')));
      }));
    };
    d.paint();
    return root;
  }
  const ready = d => d.plan && !d.problem && !d.plan.missing.length && !d.plan.taken && d.plan.space && !d.looking;
  function paint(d) { d.paint?.(); foot(); }
  function foot() {
    const good = drafts.filter(ready).length;
    start_.hidden = !drafts.length; start_.disabled = !good || drafts.some(d => d.looking);
    start_.textContent = good === 1 || !good ? t('uploadStart') : t('uploadStartMany', { n: good });
  }
  function draw() {
    for (const d of drafts) d.card ??= card(d);
    list.replaceChildren(...drafts.map(d => d.card));
    loose_.replaceChildren(...(loose.length ? [el('section', { className: 'card upload' }, el('h2', {}, t(drafts.length ? 'uploadLoose' : 'uploadNoVideo')), drafts.length > 0 && el('p', { className: 'dim' }, t('uploadLooseHelp')),
      el('ul', { className: 'parts' }, loose.map(f => el('li', {}, el('span', {}, base(f.path)),
        drafts.length > 0 && el('select', { ariaLabel: t('uploadGoesWith', { name: base(f.path) }), onchange: e => { const d = drafts[e.target.value]; loose = loose.filter(x => x !== f); d.others.push(f); consider(d); draw(); } }, el('option', { value: '' }, t('uploadChooseVideo')), drafts.map((d, i) => el('option', { value: i }, base(d.video.path)))),
        el('button', { className: 'quiet', ariaLabel: `${t('uploadLeaveOut')}: ${base(f.path)}`, onclick: () => { loose = loose.filter(x => x !== f); draw(); } }, t('uploadLeaveOut'))))))] : []));
    foot();
  }
  start_.addEventListener('click', async () => {
    start_.disabled = true; n.hidden = true;
    for (const d of drafts.filter(ready)) {
      try {
        const { id } = await api('uploads', { ...ask(d), imdb: d.imdb });
        const p = d.plan; queue.push([id, files(d).map((f, i) => p.files[i].goal ? f.file : null)]);
        drafts = drafts.filter(x => x !== d);
      } catch (e) { d.problem = e.message; paint(d); }
    }
    sendAll(); draw(); progress_();
  });
  zone.addEventListener('dragover', e => { e.preventDefault(); zone.classList.add('over'); });
  zone.addEventListener('dragleave', () => zone.classList.remove('over'));
  zone.addEventListener('drop', async e => { e.preventDefault(); zone.classList.remove('over'); try { add(await dropped(e.dataTransfer.items)); } catch { tell(n, { message: t('uploadUnread') }); } });
  picker.addEventListener('change', () => { add([...picker.files].map(file => ({ file, path: file.webkitRelativePath || file.name }))); picker.value = ''; });

  // What is on its way, and what has arrived.
  async function progress_() {
    clearTimeout(refresh);
    let r; try { r = await api('uploads'); } catch (e) { if (here()) { tell(n, e); refresh = setTimeout(progress_, 5000); } return; }
    if (!here()) return;
    const waiting = new Set(queue.map(([id]) => id)), act = (what, id) => async () => { const s = sending.get(id); if (s) s.stop = true; const q = queue.findIndex(([x]) => x === id); if (q >= 0) queue.splice(q, 1); try { await api('uploads/' + what, { id }); troubles.delete(id); } catch (e) { tell(n, e); } progress_(); };
    const stuck = !r.running && r.uploads.some(u => u.state === 'ready' || u.state === 'filing');
    going.replaceChildren(...(r.uploads.length ? [el('h2', {}, t('uploads')), stuck && el('p', { className: 'notice' }, '⚠ ' + t('uploadNobody')), el('ul', { className: 'going' }, r.uploads.map(u => {
      const live = sending.has(u.id), name = u.type === 'tv' ? `${u.title} ${t('episode', { s: u.season, e: u.last ? `${u.episode}–${u.last}` : u.episode })}` : u.title;
      const bar = u.state === 'filing' ? u.progress : u.here / Math.max(u.total, 1), moving = u.state === 'sending' ? live || waiting.has(u.id) : u.state === 'filing';
      const says = u.state === 'sending' ? live ? t('uploadSending', { done: size(u.here), all: size(u.total) }) : waiting.has(u.id) ? t('uploadWaiting') : '⚠ ' + (troubles.has(u.id) ? new Fail(troubles.get(u.id)).message + ' ' : '') + t('uploadStopped')
        : u.state === 'failed' ? '⚠ ' + t('uploadWhy_' + u.why) : t('uploadState_' + u.state);
      return el('li', {}, el('div', {}, el('b', {}, name), el('small', { role: 'status' }, says), u.state === 'done' && el('small', {}, u.folder), moving && el('progress', { max: 1, value: bar, ariaLabel: name })),
        el('div', { className: 'row' }, u.state === 'failed' && el('button', { ariaLabel: `${t('convertRetry')}: ${name}`, onclick: act('retry', u.id) }, t('convertRetry')), u.state === 'done' && el('a', { className: 'button', href: '#library-' + u.library }, t('uploadSee')),
          ['sending', 'ready', 'failed', 'done'].includes(u.state) && el('button', { className: 'quiet', ariaLabel: `${t(u.state === 'done' ? 'uploadClear' : 'cancel')}: ${name}`, onclick: act('remove', u.id) }, t(u.state === 'done' ? 'uploadClear' : 'cancel'))));
    }))].filter(Boolean) : []));
    if (r.uploads.some(u => u.state !== 'done' && u.state !== 'failed') || queue.length) refresh = setTimeout(progress_, 1000);
  }
  show(false, el('a', { className: 'back', href: '#libraries' }, t('back')), el('div', { className: 'title' }, el('h1', {}, t('uploadTitle')), el('p', { className: 'dim' }, t('uploadHelp'))), n,
    el('div', { className: 'facts films' }, field(t('uploadLibrary'), library), where_), zone, list, loose_, el('p', {}, start_), going);
  folders(); draw(); await progress_();
}
const codes = ['ar', 'bg', 'bn', 'ca', 'cs', 'cy', 'da', 'de', 'el', 'en', 'es', 'et', 'fa', 'fi', 'fr', 'ga', 'he', 'hi', 'hr', 'hu', 'id', 'is', 'it', 'ja', 'ko', 'lt', 'lv', 'ms', 'nl', 'no', 'pl', 'pt', 'pt-BR', 'ro', 'ru', 'sk', 'sl', 'sr', 'sv', 'ta', 'te', 'th', 'tr', 'uk', 'ur', 'vi', 'zh'];
function tongues(now) {
  const names = new Intl.DisplayNames(['en'], { type: 'language' }), name = c => { try { return names.of(c); } catch { return c; } };
  return [['und', t('uploadUnknown')], ...[...new Set([...codes, ...(now && now !== 'und' ? [now] : [])])].map(c => [c, name(c)]).sort((a, b) => a[1].localeCompare(b[1]))];
}
