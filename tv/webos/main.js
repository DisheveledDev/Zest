import { Pairing, Problem, Server, baseOf, pairKey, raw } from './client.js'
import { Player } from './player.js'
import { Subtitles } from './subtitles.js'
import { describe, t } from './strings.js'
import { add, ask, back, button, clear, el, focus, forgetPictures, leave, lit as litOn, paint, show, top, working } from './ui.js'

// What this TV keeps: its servers, which one is in use, and its own settings. The server is never told about the last two.
const SHELF = 20, store = Object.assign({ servers: [], current: '', next: true, size: 'medium' }, JSON.parse(localStorage.getItem('zest') || '{}')), save = () => localStorage.setItem('zest', JSON.stringify(store))
let server = null, saved = null, profiles = null, profile = null, library = null, categories = null, tab = 'library'
const nameOf = s => s.name || t('myServer'), history = () => profile && profile.history

/* ---- Times, titles and languages ---- */
const two = n => String(n).padStart(2, '0'), clock = s => { s = Math.max(0, Math.floor(s)); const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60; return h ? `${h}:${two(m)}:${two(s % 60)}` : `${m}:${two(s % 60)}` }
const length = s => { const m = Math.max(1, Math.round(s / 60)), h = Math.floor(m / 60); return h ? m % 60 ? t('hours', { h, m: m % 60 }) : t('hoursOnly', { h }) : t('minutes', { n: m }) }
const WEEK = 604800, resume = i => i.position > 0 && i.position < WEEK ? i.position : 0, fraction = i => resume(i) && i.duration > 0 ? Math.min(1, i.position / i.duration) : 0, left = i => resume(i) && i.duration > i.position && i.duration < WEEK ? Math.max(1, Math.round((i.duration - i.position) / 60)) : 0
const numbers = i => i.last > i.episode ? `${i.episode}–${i.last}` : String(i.episode)
const tongue = c => { if (!c || c === 'und') return t('unknown'); try { return new Intl.DisplayNames([navigator.language], { type: 'language' }).of(c) } catch { return NAMES[c] || c } }  // older TVs have no list of their own
const NAMES = { ar: 'Arabic', bg: 'Bulgarian', cs: 'Czech', da: 'Danish', de: 'German', el: 'Greek', en: 'English', es: 'Spanish', et: 'Estonian', fa: 'Persian', fi: 'Finnish', fr: 'French', he: 'Hebrew', hi: 'Hindi', hr: 'Croatian', hu: 'Hungarian', id: 'Indonesian', it: 'Italian', ja: 'Japanese', ko: 'Korean', lt: 'Lithuanian', lv: 'Latvian', ms: 'Malay', nl: 'Dutch', no: 'Norwegian', pl: 'Polish', pt: 'Portuguese', ro: 'Romanian', ru: 'Russian', sk: 'Slovak', sl: 'Slovenian', sr: 'Serbian', sv: 'Swedish', th: 'Thai', tr: 'Turkish', uk: 'Ukrainian', vi: 'Vietnamese', zh: 'Chinese' }
const subName = s => tongue(s.language) + (s.kind === 'forced' || s.kind === 'sdh' ? ` (${t(s.kind)})` : '')
const plain = s => s.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase().replace(/&/g, ' and ').replace(/[^\p{L}\p{N}]+/gu, ' ').trim()

function arrange(list) {
  const byId = new Map(list.items.map(i => [i.id, i])), shelves = []
  for (const l of list.libraries) {
    const groups = new Map()
    for (const i of list.items) if (i.library === l.id) { const k = i.show ? 's' + i.show.toLowerCase() : 'i' + i.id; if (!groups.has(k)) groups.set(k, []); groups.get(k).push(i) }
    if (groups.size) shelves.push({ library: l, titles: [...groups].map(([k, all]) => ({ series: k[0] === 's', name: k[0] === 's' ? all[0].show : all[0].title, all })) })
  }
  const titleOf = new Map(); shelves.forEach(s => s.titles.forEach(x => x.all.forEach(i => titleOf.set(i.id, x))))
  return { shelves, byId, titleOf, going: list.continue.map(i => byId.get(i)).filter(Boolean) }
}
function seasons(title) {
  const m = new Map(); for (const i of title.all) { if (!m.has(i.season)) m.set(i.season, []); m.get(i.season).push(i) }
  return [...m].sort((a, b) => (a[0] || Infinity) - (b[0] || Infinity)).map(([n, all]) => ({ n, all, name: n > 0 ? t('season', { n }) : t(all.some(i => i.episode > 0) ? 'specials' : 'notNumbered') }))
}
function after(i) {
  if (!(i.episode > 0) || !library.titleOf.get(i.id)) return null
  const place = x => x.season * 1e5 + x.episode, end = i.season * 1e5 + Math.max(i.episode, i.last || 0)
  return library.titleOf.get(i.id).all.filter(x => x.episode > 0 && place(x) > end && (x.season === i.season || i.season > 0)).sort((a, b) => place(a) - place(b))[0] || null
}
const latest = i => library.byId.get(i.id) || i

/* ---- Starting, pairing and choosing who is watching ---- */
const problem = e => el('p', { className: 'problem', role: 'alert' }, describe(e))
function start() {
  clear(); forgetPictures(); profiles = profile = library = categories = null
  saved = store.servers.find(s => s.device === store.current) || store.servers[0]
  if (!saved) return pairPage()
  store.current = saved.device; save()
  const s = saved; server = new Server(s, () => { if (store.servers.includes(s)) save() }); connecting()
}
function connecting() {
  const page = el('div', { className: 'narrow' }, el('img', { src: 'logo.png', alt: 'Zest' })), body = el('div'); add(page, [body]); const mine = server
  const go = async () => {
    body.replaceChildren(working(t('connecting')))
    try { const p = await mine.ask('profile.list'); if (mine === server) { profiles = p; choose() } } catch (e) {
      if (mine !== server) return
      const again = button(t('tryAgain'), go, { className: 'first' }); body.replaceChildren(problem(e), el('div', { className: 'buttons', style: 'margin-top:28px' }, again, button(t('servers'), () => serversPage()))); if (top().page === page) focus(again)
    }
  }
  show(page); go()
}
function pairPage() {
  const input = (id, props) => el('input', { id, autocomplete: 'off', spellcheck: false, required: true, ...props }), address = input('address', { inputMode: 'url' }), email = input('email', { type: 'email' }), code = input('code', { type: 'text' }), said = el('div')
  const form = el('form', { className: 'narrow', noValidate: true }, el('img', { src: 'logo.png', alt: 'Zest' }), el('h1', {}, t('pairTitle')), el('p', { className: 'dim' }, t('pairHelp')), said,
    el('label', {}, el('span', {}, t('address')), address, el('small', {}, t('addressHelp'))), el('label', {}, el('span', {}, t('email')), email), el('label', {}, el('span', {}, t('code')), code), el('button', { className: 'go' }, t('pair')))
  const fields = [address, email, code]
  form.onsubmit = async e => {
    e.preventDefault(); const empty = fields.find(f => !f.value.trim()); if (empty) return focus(empty)
    said.replaceChildren(); const page = el('div', { className: 'narrow' }, working(t('connecting')), button(t('cancel'), () => leave(page))); let pairing = null, gone = false, done = false
    show(page, { back: () => { gone = true; if (pairing && !done) pairing.forget() } })
    try {
      await new Promise(r => setTimeout(r, 100))  // the next step keeps the TV busy, so this page has to be drawn first
      const key = await pairKey(email.value, code.value); if (gone) return
      pairing = await Pairing.start(baseOf(address.value), key); if (gone) return pairing.forget()
      let s; try { s = await pairing.prove(deviceName()) } catch (x) { throw x.code === 'refused' ? new Problem('wrongDetails') : x }
      if (s.status === 'pending') { page.replaceChildren(el('h1', {}, t('checkNumber')), el('p', { className: 'number' }, pairing.number.slice(0, 3) + ' ' + pairing.number.slice(3)), el('p', { className: 'dim' }, t('checkHelp')), working(t('waiting')), button(t('cancel'), () => leave(page), { className: 'first' })); if (top().page === page) focus(page.querySelector('.first')) }
      while (s.status === 'pending' && !gone) s = await pairing.wait()
      if (gone) return
      if (s.status !== 'approved') { done = true; throw new Problem('denied') }
      if (raw(s.device).length !== 16 || raw(s.secret).length !== 32) throw new Problem('bad')
      const yes = s.alone ? await ask(t('letIn'), t('letInHelp'), [t('carryOn'), t('notMine')]) : await ask(t('sameNumber'), t('sameHelp'), [t('yesSame'), t('noSame')])
      if (gone) return
      if (yes !== 0) throw new Problem('notConfirmed')
      done = true; store.servers = store.servers.filter(x => x.lookup !== s.lookup)  // paired again with the same one
      store.servers.push({ device: s.device, secret: s.secret, lookup: s.lookup, record: s.record, places: s.places || [], address: address.value.trim() }); store.current = s.device; save(); start()
    } catch (x) { if (gone) return; leave(page); said.replaceChildren(problem(x)); said.scrollIntoView({ block: 'center' }) }
  }
  fields.forEach((f, i) => f.addEventListener('keydown', e => { if (e.keyCode === 13 && fields[i + 1]) { e.preventDefault(); focus(fields[i + 1]) } }))
  show(form)
}
function deviceName() { try { const d = JSON.parse((window.webOSSystem || window.PalmSystem).deviceInfo); return ('LG TV ' + (d.modelName || '')).trim() } catch { return 'LG TV' } }

const ready = () => { tab = (profile.layout || profiles.layout) === 'categories' ? 'categories' : 'library'; clear(); library = categories = null; homePage() }
/** Goes straight in when there is nothing to choose. */
function choose(asked) {
  const all = profiles.profiles
  if (!asked && all.length === 1 && !all[0].pin) { profile = all[0]; server.use(profile.id).then(ready, e => { clear(); connecting() }); return }
  clear()
  const page = el('div', { className: 'narrow' }, el('h1', {}, t('who'))), said = el('div')
  add(page, [said, el('div', { className: 'buttons' }, all.map((p, i) => button(p.pin ? `${p.name} · ${t('needsPin')}` : p.name, async () => {
    const pin = p.pin ? await pinPage(p) : ''; if (pin === null) return
    try { await server.use(p.id, pin); profile = p; ready() } catch (e) { said.replaceChildren(problem(e)) }
  }, { className: i ? '' : 'first' })))])
  show(page)
}
const pinPage = p => new Promise(done => {
  let pin = null; const input = el('input', { type: 'password', inputMode: 'numeric', maxLength: 8, autocomplete: 'off', id: 'pin', 'aria-label': t('pinFor', { name: p.name }) })
  const page = el('form', { className: 'dialog', onsubmit: e => { e.preventDefault(); if (!input.value) return; pin = input.value; leave(page) } }, el('div', { className: 'box' }, el('h2', {}, t('pinFor', { name: p.name })), input, el('div', { className: 'choices' }, el('button', {}, t('ok')), button(t('cancel'), () => leave(page), { type: 'button' }))))
  show(page, { back: () => setTimeout(() => done(pin)) })
})
/** For what goes wrong once someone is in: a profile that has to be chosen again goes back to that page. */
async function trouble(e) { if (e.code !== 'choose_profile') return false; try { profiles = await server.ask('profile.list') } catch {} choose(true); return true }

/* ---- The library ---- */
const INKS = [['#1f4e5f', '#12283a'], ['#6b3a2a', '#2c1a22'], ['#3d5a45', '#182a2b'], ['#5b3b57', '#231a35'], ['#3a4a78', '#181f3e'], ['#6a5227', '#2b2320']]
const bar = (f, kind = '') => f > 0 && el('span', { className: 'bar ' + kind }, el('i', { style: `width:${f * 100}%` }))
function poster(i, name, whole) {
  let n = 0; for (const c of name) n = (n * 31 + c.codePointAt(0)) & 0xffff; const ink = INKS[n % INKS.length]  // always the same colour for a title
  const box = el('span', { className: 'poster', 'aria-hidden': 'true' }, el('span', { className: 'plate', style: `background:linear-gradient(135deg,${ink[0]},${ink[1]})` }, name)), s = server
  return i.artwork || whole ? paint(box, i.id + (whole ? 's' : ''), () => s.file('artwork.read', { item: i.id, ...(whole ? { show: true } : {}) })) : box
}
const card = (i, name, whole, detail, onclick, f) => { const p = poster(i, name, whole), b = bar(f); if (b) p.append(b); return button([p, el('b', {}, name), el('small', {}, detail || ' ')], onclick, { className: 'card', data: { id: i.id } }) }
const titleCard = x => card(x.all[0], x.name, x.series, x.series ? t('episodesCount', { n: x.all.length }) : x.all[0].year > 0 ? x.all[0].year : '', () => open(x), x.series ? 0 : fraction(latest(x.all[0])))
const goingCard = i => card(i, i.show || i.title, !!i.show, [i.episode > 0 && t('short', { s: i.season, e: numbers(i) }), left(i) && t('left', { n: left(i) })].filter(Boolean).join(' · '), () => itemPage(i), fraction(i))
const open = x => x.series ? seriesPage(x) : itemPage(x.all[0])
/** Adds cards a few at a time as they are scrolled to, since a library can hold thousands. */
function fill(box, all, make) { let n = 0; const more = () => { add(box, all.slice(n, n += 48).map(make)); if (n < all.length) { const last = box.children[box.children.length - 12]; const w = new IntersectionObserver(x => { if (x.some(y => y.isIntersecting)) { w.disconnect(); more() } }, { rootMargin: '600px' }); w.observe(last) } }; more(); return box }

async function refresh() {
  const s = server, l = arrange(await s.list()); if (s !== server) return
  library = l; s.ask('category.list').then(c => { if (s === server) { categories = c; window.dispatchEvent(new Event('categories')) } }, () => {})
}
function homePage() {
  const page = el('div'), tabs = el('nav', { className: 'tabs row' }), body = el('div'); add(page, [tabs, body]); let query = '', shape = ''
  const pick = k => { tab = k; draw() }
  add(tabs, [el('img', { src: 'logo.png', alt: 'Zest' }), ['library', 'categories', 'search', 'settings'].map(k => button(t(k), () => pick(k), { data: { tab: k } }))])
  function draw() {
    tabs.querySelectorAll('button').forEach(b => { b.className = b.dataset.tab === tab ? 'on first' : ''; b.setAttribute('aria-current', String(b.dataset.tab === tab)) })
    if (tab === 'settings') return body.replaceChildren(...settings(draw))
    if (!library) return body.replaceChildren(working(t('loadingLibrary')))
    if (tab === 'search') return search()
    if (!library.shelves.length) return body.replaceChildren(el('div', { className: 'empty' }, el('h2', {}, t('noVideos')), el('p', { className: 'dim' }, t('noVideosHelp'))))
    if (tab === 'categories') return body.replaceChildren(categoryHome())
    const row = (name, cards) => el('section', { className: 'shelf' }, el('h2', {}, name), el('div', { className: 'row' }, cards))
    body.replaceChildren(...[library.going.length > 0 && row(t('going'), library.going.map(goingCard)), ...library.shelves.map(s => row(s.library.name, [s.titles.slice(0, SHELF).map(titleCard), s.titles.length > SHELF && button(t('seeAll'), () => gridPage(s.library.name, s.titles), { className: 'more', 'aria-label': t('seeAllIn', { name: s.library.name }) })]))].filter(Boolean))
  }
  function search() {
    const found = el('div'), input = el('input', { id: 'search', type: 'search', placeholder: t('searchFor'), value: query, autocomplete: 'off', 'aria-label': t('search') }); let timer
    const look = () => {
      query = input.value; const q = plain(query); if (!q) return found.replaceChildren()
      const rank = s => { const x = plain(s), at = (' ' + x).indexOf(' ' + q); return x === q ? 0 : at === 0 ? 1 : at > 0 ? 2 : q.split(' ').every(w => (' ' + x).includes(' ' + w)) ? 3 : -1 }, best = a => a.filter(x => x[1] >= 0).sort((x, y) => x[1] - y[1]).map(x => x[0])
      const all = library.shelves.reduce((o, s) => o.concat(s.titles), []), titles = best(all.map(x => [x, rank(x.name)])), eps = best(all.filter(x => x.series).reduce((o, x) => o.concat(x.all.map(i => [i, rank(i.title) >= 0 ? rank(i.title) : titles.includes(x) ? -1 : rank(x.name + ' ' + i.title)])), [])).slice(0, 50)
      found.replaceChildren(...[titles.length > 0 && el('div', { className: 'cards' }, titles.slice(0, 60).map(titleCard)), eps.length > 0 && el('section', {}, el('h2', {}, t('episodes')), eps.map(i => button([el('span', { className: 'words' }, el('b', {}, i.title), el('small', {}, i.episode > 0 ? `${i.show} · ${t('short', { s: i.season, e: numbers(i) })}` : i.show))], () => itemPage(i), { className: 'episode plain' }))), !titles.length && !eps.length && el('p', { className: 'dim' }, t('noResults', { text: query.trim() }))].filter(Boolean))
    }
    input.oninput = () => { clearTimeout(timer); timer = setTimeout(look, 200) }; body.replaceChildren(input, el('div', { style: 'height:30px' }), found); look()
  }
  const load = async () => {
    try { await refresh() } catch (e) { if (await trouble(e)) return; if (!library && page.isConnected) { const again = button(t('tryAgain'), () => { body.replaceChildren(working(t('loadingLibrary'))); load() }); body.replaceChildren(problem(e), el('div', { style: 'height:28px' }), again) } return }
    const now = JSON.stringify([library.going, library.shelves]); if (now === shape || !page.isConnected) return; shape = now
    if (tab === 'library' || tab === 'categories') redraw()
  }
  // Redrawing must not lose the place someone has reached.
  function redraw() { const all = () => [...page.querySelectorAll('button')], place = b => { const s = b && b.closest('section'); return b && b.dataset.id && (s ? s.firstChild.textContent : '') + b.dataset.id }, was = top().page === page ? document.activeElement : litOn(page), here = all().indexOf(was), name = place(was), places = [...body.querySelectorAll('.row')].map(r => r.scrollLeft), y = page.scrollTop; draw(); [...body.querySelectorAll('.row')].forEach((r, i) => { r.scrollLeft = places[i] || 0 }); page.scrollTop = y; const now = (name && all().find(b => place(b) === name)) || all()[Math.min(here, all().length - 1)] || page.querySelector('.first'); if (top().page === page) focus(now); else litOn(page, now) }
  const onCategories = () => { if (tab === 'categories' && library) redraw() }; window.addEventListener('categories', onCategories)
  const timer = setInterval(() => { if (top().page === page && document.visibilityState === 'visible') load() }, 60000)
  draw(); show(page, { back: () => { clearInterval(timer); window.removeEventListener('categories', onCategories) }, shown: first => { if (tab !== 'settings') load() } })
}
const gridPage = (name, titles) => show(el('div', {}, el('h1', {}, name), fill(el('div', { className: 'cards' }), titles, titleCard)))
function tile(name, count, x, onclick) { return button([el('span', {}, name, count > 0 && el('small', {}, t('titles', { n: count }))), x && poster(x.all[0], x.name, x.series)], onclick, { className: 'tile' }) }
function categoryHome() {
  const c = categories || {}, of = i => library.titleOf.get(i)
  return el('div', { className: 'tiles' }, library.shelves.map(s => tile(s.library.name, s.titles.length, s.titles.find(x => x.all[0].artwork) || s.titles[0], () => gridPage(s.library.name, s.titles))),
    ['genre', 'actor', 'age'].filter(k => c[k] && c[k].length).map(k => tile(t(k), 0, of(c[k][0].item), () => show(el('div', {}, el('h1', {}, t(k)), el('div', { className: 'tiles', style: 'margin-top:36px' }, c[k].map(g => tile(g.name, g.count, of(g.item), () => categoryPage(k, g.name)))))))),
    c.best > 0 && tile(t('best'), c.best, null, () => categoryPage('best', '')))
}
function categoryPage(kind, name) {
  const body = el('div'), page = el('div', {}, el('h1', {}, name || t(kind)), body)
  const load = async () => {
    body.replaceChildren(working(t('loading')))
    try { const { items } = await server.ask('category.get', { kind, name }), all = [...new Set(items.map(i => library.titleOf.get(i)).filter(Boolean))]; body.replaceChildren(all.length ? fill(el('div', { className: 'cards' }), all, titleCard) : el('p', { className: 'dim', style: 'margin-top:30px' }, t('nothing'))) }
    catch (e) { if (!await trouble(e)) body.replaceChildren(problem(e), button(t('tryAgain'), load)) }
    if (page.isConnected && top().page === page) focus(body.querySelector('button'))
  }
  show(page); load()
}

/* ---- A film, an episode and a series ---- */
const facts = (i, d, rating = true) => el('p', { className: 'facts' }, [i.year > 0 && i.year, d.certificate, i.duration > 0 ? length(i.duration) : d.runtime > 0 && length(d.runtime * 60), rating && d.rating > 0 && t('rated', { n: d.rating.toFixed(1) }), d.genres.slice(0, 3).join(', ')].filter(Boolean).map(x => el('span', {}, x)))
const SOURCES = { ai: 'AI', omdb: 'OMDb', tvmaze: 'TVmaze', wikipedia: 'Wikipedia', wikidata: 'Wikidata', commons: 'Wikimedia Commons' }
const credit = d => { const s = (d.sources || []).filter(x => x !== 'ai').map(x => SOURCES[x.toLowerCase()] || x); return [d.credit && s.length > 0 && el('p', { className: 'dim', style: 'font-size:23px' }, t('credit', { sources: s.join(', ') })), (d.sources || []).includes('ai') && el('p', { className: 'dim', style: 'font-size:23px' }, t('ai'))] }

function itemPage(item, listed) {
  let details = null, sub = -1, wrong = null
  const left_ = el('div', { className: 'left' }), side = el('div', { className: 'side' }), page = el('div', { className: 'about' }, left_, side)
  const first = latest(item); add(left_, [poster(first, first.title, !!first.show && !first.artwork)])
  const go = from => playerPage(latest(item), from, details && sub >= 0 ? { index: sub, ...details.subtitles[sub] } : null, sub < 0 && !!details)
  function draw() {
    const i = latest(item), at = resume(i), held = side.contains(document.activeElement) ? document.activeElement.dataset.id : '', d = details
    const b = (id, label, onclick) => button(label, onclick, { data: { id }, className: id === 'play' ? 'first' : '' })
    const title = i.show && library.titleOf.get(i.id), started = i.watched || at > 0
    side.replaceChildren(); add(side, [i.show && el('p', { className: 'dim' }, i.show), el('h1', {}, i.title), i.episode > 0 && el('p', { className: 'dim' }, t('seasonEpisode', { s: i.season, e: numbers(i) })), d && facts(i, d), i.watched && el('p', { className: 'dim tick' }, t('watched')), wrong && problem(wrong), bar(fraction(i), 'wide'),
      el('div', { className: 'buttons' }, b('play', at ? t('resume', { time: clock(at) }) : t('play'), () => go(at)), at > 0 && b('start', t('fromStart'), () => go(0)), title && !listed && b('all', t('allEpisodes'), () => seriesPage(title, i)),
        d && d.subtitles.length > 0 && b('subs', sub < 0 ? t('subtitlesOff') : t('subtitlesOn', { name: subName(d.subtitles[sub]) }), async () => { const n = await ask(t('subtitles'), '', [t('off'), ...d.subtitles.map(subName)], sub + 1); if (n < 0) return; sub = n - 1; remember({ subtitles: sub < 0 ? 'off' : d.subtitles[sub].language }); draw() }),
        history() && b('mark', t(started ? 'markNew' : 'markWatched'), async () => { try { await server.ask('progress.set', { item: i.id, watched: !started }); await refresh() } catch (e) { wrong = e } draw() })),
      d && d.summary && el('p', { className: 'summary' }, d.summary), d && d.director && el('p', { className: 'dim' }, t('director', { name: d.director })), d && d.cast.length > 0 && el('p', { className: 'dim summary' }, t('cast', { names: d.cast.slice(0, 8).join(', ') })), d && credit(d)])
    if (held) focus(side.querySelector(`[data-id="${held}"]`) || side.querySelector('.first'))
  }
  draw(); show(page, { shown: first => { if (!first) { draw(); refresh().then(draw, () => {}) } } })
  server.ask('item.get', { item: item.id }).then(d => { details = d; const l = profile.subtitles; sub = l && l !== 'off' ? d.subtitles.findIndex(s => s.language === l) : -1; draw() }, async e => { if (!await trouble(e)) { wrong = e; draw() } })
}
function still(i, version) { const box = el('span', { className: 'still', 'aria-hidden': 'true' }), b = bar(fraction(i)); if (b) box.append(b); const s = server; if (version) paint(box, i.id + version, () => s.file('artwork.read', { item: i.id })); return box }
function seriesPage(title, current) {
  const all = seasons(title), info = el('div', { className: 'left' }, poster(title.all[0], title.name, true)), head = el('div'), list = el('div'), said = el('div'), known = new Map(); let page, timer, gone = false
  let now = (current && all.find(s => s.n === current.season)) || all.find(s => s.all.some(i => !latest(i).watched)) || all[0]
  const tabs = el('div', { className: 'row seasons' }, all.map(s => button(s.name, () => { now = s; mark(); draw(); look() }, { data: { n: s.n } }))), mark = () => tabs.querySelectorAll('button').forEach(b => { b.className = +b.dataset.n === now.n ? 'on' : ''; b.setAttribute('aria-pressed', String(+b.dataset.n === now.n)) })
  function draw() {
    const held = list.contains(document.activeElement) ? document.activeElement.dataset.id : ''
    list.replaceChildren(...now.all.map(x => {
      const i = latest(x), f = known.get(i.id) || {}, whole = [f.seconds, i.duration].find(s => s >= 1 && s < WEEK), n = left(i)
      return button([still(i, f.picture), el('span', { className: 'words' }, i.episode > 0 && el('small', {}, t(i.last > i.episode ? 'episodesIn' : 'episode', { n: numbers(i) })), el('b', {}, i.title), el('small', { className: i.watched ? 'tick' : '' }, n ? whole ? t('leftOf', { n, length: length(whole) }) : t('left', { n }) : whole ? length(whole) : i.watched ? t('watched') : ''), f.summary && el('p', {}, f.summary))], () => itemPage(i, true), { className: 'episode', data: { id: i.id } })
    }))
    if (held && top().page === page) focus(list.querySelector(`[data-id="${held}"]`))
  }
  const look = async (tries = 0) => {
    clearTimeout(timer); const s = now
    try { const { episodes } = await server.ask('season.get', { item: s.all[0].id }); if (gone || s !== now) return; const was = JSON.stringify([...known]); episodes.forEach(e => known.set(e.id, e)); if (JSON.stringify([...known]) !== was) draw(); if (tries < 40 && episodes.some(e => !e.picture)) timer = setTimeout(() => look(tries + 1), 15000) } catch {}  // the server may still be working through its pictures
  }
  page = el('div', { className: 'about series' }, info, el('div', { className: 'side' }, el('h1', {}, title.name), head, all.length > 1 && tabs, said, list)); mark(); draw()
  if (current) { const c = list.querySelector(`[data-id="${current.id}"]`); if (c) c.classList.add('first') } else if (list.children[0]) { const go = now.all.findIndex(i => !latest(i).watched); list.children[Math.max(0, go)].classList.add('first') }
  show(page, { back: () => { gone = true; clearTimeout(timer) }, shown: first => { if (!first) { draw(); refresh().then(draw, () => {}) } } }); look()
  server.ask('item.get', { item: title.all[0].id }).then(d => { if (d.show_summary) head.replaceChildren(el('p', { className: 'dim summary' }, d.show_summary)); add(info, [facts({ year: title.all[0].year }, { ...d, runtime: 0 }, false), credit(d)]) }, trouble)
}

/* ---- Playing ---- */
function playerPage(item, from, sub, chosenOff) {
  const video = el('video', { autoplay: true }), words = el('div', { className: 'words-over' }), fillBar = el('i'), at = el('span'), whole = el('span'), row = el('div', { className: 'line row' }), track = button(el('span', {}, fillBar), () => toggle(), { className: 'track', 'aria-label': item.title })
  words.style.fontSize = { small: 40, medium: 50, large: 65, largest: 85 }[store.size] + 'px'
  const over = el('div', { className: 'over' }, el('h2', {}, item.show ? `${item.show} · ${item.title}` : item.title), track, el('div', { className: 'times' }, at, whole), row), wait = el('div', { className: 'working', role: 'status' }), page = el('div', { className: 'player' }, video, over, words, wait)
  let player, lines = null, gone = false, hide, saved_ = Date.now(), target = null, seekTimer, upnext = null, sound = profile.audio, ended = false, beginning = from, slow
  const busy = text => { clearTimeout(slow); wait.replaceChildren(...(text ? [el('i'), el('p', {}, text)] : [])); wait.style.display = text ? '' : 'none' }
  const keep = () => { saved_ = Date.now(); if (!history() || !player || !(player.length > 0) || (video.readyState < 1 && !video.ended)) return Promise.resolve(); return server.ask('progress.set', { item: item.id, position: ended ? player.length : video.currentTime, duration: player.length }).catch(() => {}) }
  const playing = () => !video.paused && !video.ended
  function draw() {
    const now = target === null ? video.currentTime : target, all = player && player.length || 0; fillBar.style.width = all ? now / all * 100 + '%' : '0'; at.textContent = clock(now); whole.textContent = all ? clock(all) : ''
    const p = row.querySelector('[data-id=play]'), l = t(playing() ? 'pause' : 'play'); if (p && p.textContent !== l) p.textContent = l
    const said = lines ? lines.at(video.currentTime) : ''; if (words.textContent !== said) words.textContent = said
  }
  const awake = () => { page.classList.add('controls'); clearTimeout(hide); hide = setTimeout(() => { if (playing() && top().page === page) page.classList.remove('controls') }, 5000) }
  const toggle = () => { if (video.paused) video.play().catch(() => {}); else { video.pause(); keep() } awake() }
  // Pressing again and again adds up, and it goes there once the presses stop.
  const skip = s => { if (!player || !player.length) return; target = Math.max(0, Math.min(player.length - 1, (target === null ? video.currentTime : target) + s)); draw(); awake(); clearTimeout(seekTimer); seekTimer = setTimeout(() => { video.currentTime = target; target = null }, 350) }
  const following = () => store.next && profile.next_episode !== false ? after(item) : null
  function controls() {
    const held = document.activeElement && document.activeElement.dataset.id, b = (id, label, f) => button(label, f, { data: { id } }), subs = details ? details.subtitles : [], more = player ? player.sounds : [], n = after(item)
    row.replaceChildren(); add(row, [b('play', t('pause'), toggle), more.length > 1 && b('sound', `${t('sound')}: ${tongue(player.sound.language)}`, async () => {
      const name = (s, i) => more.filter(x => x.language === s.language).length > 1 ? `${tongue(s.language)} · ${t('soundTrack', { n: i + 1 })}` : tongue(s.language), k = await ask(t('sound'), '', more.map(name), more.indexOf(player.sound)); if (k < 0 || gone) return
      sound = more[k].language; remember({ audio: sound }); if (!player.choose(more[k])) begin(video.currentTime); controls(); awake() }),
    subs.length > 0 && b('subs', sub ? t('subtitlesOn', { name: subName(sub) }) : t('subtitlesOff'), async () => { const k = await ask(t('subtitles'), '', [t('off'), ...subs.map(subName)], sub ? sub.index + 1 : 0); if (k < 0 || gone) return; remember({ subtitles: k ? subs[k - 1].language : 'off' }); await subtitle(k ? { index: k - 1, ...subs[k - 1] } : null); controls(); awake() }),
    n && b('next', t('nextEpisode'), () => another(n))])
    if (held && page.classList.contains('controls')) focus(row.querySelector(`[data-id=${held}]`))
  }
  async function subtitle(s) { sub = s; lines = null; if (!s) return; try { const x = new Subtitles(await server.file('subtitle.read', { item: item.id, index: s.index }), s.format); if (!x.cues.length) throw new Problem('bad'); if (sub === s) lines = x } catch { if (sub === s) { sub = null; if (!gone && await ask(t('noSubtitles'), '', [t('playWithout'), t('close')]) !== 0) leave(page) } } }
  let details = null
  const failed = e => { if (gone) return; busy(''); player.close(); const p = describe(e); ask(p, '', [t('tryAgain'), t('close')]).then(k => k === 0 ? begin(target || video.currentTime || beginning) : leave(page)) }
  async function begin(start) {
    if (player) player.close(); const p = player = new Player(server, item.id, video, failed); beginning = start; busy(t(start > 0 ? 'finding' : 'loading')); slow = setTimeout(() => busy(t('preparing')), 6000)
    try { await p.open(sound, start); if (p !== player || gone) return p.close(); clearTimeout(slow); if (window.webOSSystem || true) video.play().catch(() => {}); controls(); draw() } catch (e) { if (p === player) { if (e.code === 'choose_profile' && await trouble(e)) return; failed(e) } }
  }
  const another = n => { ended = false; keep(); leave(page); playerPage(latest(n), resume(latest(n)), sub ? { follow: true, language: sub.language } : null, !sub) }
  function finish() {
    ended = true; keep(); const n = following(); if (!n) return leave(page)
    let left_ = 10; const count = el('p', { className: 'dim' }), later = () => { clearInterval(clock_); leave(page) }, tell = () => { count.textContent = t('startsIn', { n: left_ }) }, clock_ = setInterval(() => { if (document.visibilityState !== 'visible') return; if (--left_ <= 0) { clearInterval(clock_); another(n) } else tell() }, 1000)
    const box = still(latest(n), ''); paint(box, n.id + 'next', () => server.file('artwork.read', { item: n.id }))
    const go = button(t('playNow'), () => { clearInterval(clock_); another(n) }); tell(); upnext = { stop: () => clearInterval(clock_), later }
    page.append(el('div', { className: 'upnext' }, box, el('div', { className: 'words' }, el('p', { className: 'dim' }, t('nextEpisode')), el('h1', {}, n.title), el('p', {}, t('seasonEpisode', { s: n.season, e: numbers(n) })), count, el('div', { className: 'buttons' }, go, button(t('cancel'), later))))); page.classList.remove('controls'); focus(go)
  }
  const tick = setInterval(() => { draw(); if (playing() && Date.now() - saved_ > 10000) keep() }, 200)
  video.addEventListener('playing', () => { busy(''); awake() }); video.addEventListener('waiting', () => { clearTimeout(slow); slow = setTimeout(() => { if (!gone && !video.paused) busy(t('loading')) }, 700) }); video.addEventListener('timeupdate', () => { if (!video.seeking && playing()) busy('') }); video.addEventListener('ended', () => { if (!gone && !upnext) finish() })
  video.addEventListener('error', () => { if (video.getAttribute('src') && player && !player.closed && !player.stopped) { player.stopped = true; failed(new Problem('unplayable')) } })
  const away = () => { if (document.visibilityState !== 'visible') { video.pause(); keep() } }; document.addEventListener('visibilitychange', away)
  show(page, {
    back: () => { gone = true; clearInterval(tick); clearTimeout(hide); clearTimeout(seekTimer); clearTimeout(slow); if (upnext) upnext.stop(); document.removeEventListener('visibilitychange', away); const done = keep(); if (player) player.close(); done.then(() => { const n = top(); if (n && n.shown) n.shown(false) })  // the place has only now been saved
     },
    key: (k, e) => {
      if (upnext) { if (k === 'back') { upnext.later(); return true } return false }
      if (k === 'back') { if (page.classList.contains('controls') && playing()) { page.classList.remove('controls'); return true } return false }
      if (k === 'toggle') return toggle(), true; if (k === 'play') { if (video.paused) toggle(); return true } if (k === 'pause') { if (!video.paused) toggle(); return true } if (k === 'stop') return leave(page), true
      if (k === 'rewind') return skip(-30), true; if (k === 'forward') return skip(30), true
      if (!page.classList.contains('controls')) { if (k === 'left' || k === 'right') { focus(track); skip(k === 'left' ? -10 : 10) } else if (k === 'ok') { focus(track); toggle() } else { focus(track); awake() } return true }
      awake(); if (document.activeElement === track && (k === 'left' || k === 'right')) return skip(e.repeat ? (k === 'left' ? -30 : 30) : k === 'left' ? -10 : 10), true
      return false
    },
  })
  busy(t('loading')); focus(track)
  ;(async () => {
    try { details = await server.ask('item.get', { item: item.id }) } catch {}
    if (gone) return
    const wanted = sub && sub.follow ? sub.language : !sub && !chosenOff && profile.subtitles && profile.subtitles !== 'off' ? profile.subtitles : ''; let s = sub && !sub.follow ? sub : null
    if (wanted && details) { const k = details.subtitles.findIndex(x => x.language === wanted); if (k >= 0) s = { index: k, ...details.subtitles[k] } }
    await subtitle(s); if (!gone) begin(from)
  })()
}
/** Languages and the first tab stay with the profile on the server, so they follow it to other devices. */
function remember(what) { Object.assign(profile, what); return server.ask('profile.set', what).catch(() => {}) }

/* ---- Settings ---- */
function settings(draw) {
  const line = (name, value, onclick, id) => button([el('span', {}, name), value !== undefined && el('span', {}, value)], onclick, { className: 'setting', data: { id } }), again = id => { draw(); focus(document.querySelector(`.setting[data-id=${id}]`)) }
  const pick = async (id, title, names, now, f) => { const n = await ask(title, '', names, Math.max(0, now)); if (n >= 0) f(n); again(id) }, codes = Object.keys(NAMES).sort((a, b) => tongue(a).localeCompare(tongue(b))), usual_ = t(profiles.layout === 'categories' ? 'categories' : 'library')
  const sounds = ['', ...codes], subs = ['off', ...codes], layouts = ['', 'library', 'categories'], sizes = ['small', 'medium', 'large', 'largest'], allowed = profile.next_episode !== false, layoutName = l => l ? t(l) : t('serverChoice', { name: usual_ })
  const box = el('div', { className: 'settings' }, el('h2', {}, t('profile')), line(profile.name, t('switchProfile'), async () => { server.leave(); try { profiles = await server.ask('profile.list') } catch {} choose(true) }, 'profile'),
    line(t('sound'), profile.audio ? tongue(profile.audio) : t('asItComes'), () => pick('sound', t('sound'), sounds.map(c => c ? tongue(c) : t('asItComes')), sounds.indexOf(profile.audio), n => remember({ audio: sounds[n] })), 'sound'),
    line(t('subtitles'), profile.subtitles && profile.subtitles !== 'off' ? tongue(profile.subtitles) : t('off'), () => pick('subtitles', t('subtitles'), subs.map(c => c === 'off' ? t('off') : tongue(c)), subs.indexOf(profile.subtitles), n => remember({ subtitles: subs[n] })), 'subtitles'),
    line(t('size'), t(store.size), () => pick('size', t('size'), sizes.map(s => t(s)), sizes.indexOf(store.size), n => { store.size = sizes[n]; save() }), 'size'),
    line(t('openFirst'), layoutName(profile.layout), () => pick('first', t('openFirst'), layouts.map(layoutName), layouts.indexOf(profile.layout || ''), n => remember({ layout: layouts[n] })), 'first'), el('p', { className: 'dim' }, t('openFirstHelp')),
    line(t('playNext'), t(store.next && allowed ? 'on' : 'off'), () => { if (allowed) { store.next = !store.next; save() } again('next') }, 'next'), el('p', { className: 'dim' }, allowed ? t('playNextHelp') : t('playNextOff', { name: profile.name })),
    el('h2', {}, t('servers')), line(nameOf(saved), saved.address, () => serversPage(), 'servers'),
    el('h2', {}, t('about')), el('p', { className: 'dim' }, t('aboutHelp')), el('p', { className: 'dim' }, t('version', { n: VERSION })))
  return [box]
}
function serversPage() {
  const page = el('div', { className: 'settings' })
  const draw = () => { page.replaceChildren(el('h1', {}, t('servers')), ...store.servers.map(s => button([el('span', {}, nameOf(s) + (s.address ? ` · ${s.address}` : '')), el('span', {}, s === saved ? t('inUse') : '')], async () => {
    const n = await ask(nameOf(s), s.address, [t('useServer'), t('forget'), t('cancel')], 0)
    if (n === 0) { store.current = s.device; save(); start() }
    if (n === 1 && await ask(t('forgetSure', { name: nameOf(s) }), t('forgetHelp'), [t('forget'), t('cancel')], 1) === 0) { store.servers = store.servers.filter(x => x !== s); save(); start() }
  }, { className: 'setting' })), button(t('addServer'), () => pairPage(), { className: 'setting' })) }
  draw(); show(page)
}

window.zest = { store, server: () => server, library: () => library }  // for the checks in check-webos.mjs
start()
