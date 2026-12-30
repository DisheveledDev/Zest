// Building pages, and moving between them and around them with a remote.

export function el(tag, props = {}, ...kids) { const e = document.createElement(tag); for (const [k, v] of Object.entries(props)) if (v !== undefined) k === 'data' ? Object.assign(e.dataset, v) : k.includes('-') || k === 'role' ? e.setAttribute(k, v) : e[k] = v; add(e, kids); return e }
export function add(e, kids) { for (const k of kids) if (Array.isArray(k)) add(e, k); else if (k || k === 0) e.append(k); return e }
export const button = (label, onclick, props = {}) => el('button', { onclick, ...props }, label)

const root = document.getElementById('root'), pages = []
export const top = () => pages[pages.length - 1]
const focusable = p => [...p.querySelectorAll('button, input')].filter(e => !e.disabled && e.offsetParent)
/** What was lit on a page that is now under another, and what to light when it is back. */
export const lit = (page, e) => { const p = pages.find(x => x.page === page); if (p && e) p.lit = e; return p && p.lit }
export const focus = e => { if (!e) return; e.focus({ preventScroll: true }); e.scrollIntoView({ block: 'center', inline: 'center', behavior: moving ? 'auto' : 'smooth' }); const r = e.closest('.row'); if (r) r.last = e }
let moving = false
/** Shows a page over the others. `back` is called when it is left, `shown` whenever it is on top again, and `key` may take a key first. */
export function show(page, { back, shown, key } = {}) {
  const was = top(); if (was) { was.lit = document.activeElement; was.page.classList.add('under') }
  pages.push({ page, back, shown, key }); page.classList.add('page'); root.append(page); if (shown) shown(true)
  if (top().page === page && !page.contains(document.activeElement)) focus(page.querySelector('.first') || focusable(page)[0])
}
export function leave(page) {
  const i = page ? pages.findIndex(p => p.page === page) : pages.length - 1; if (i < 0) return
  const gone = pages.splice(i); gone.reverse().forEach(p => { p.page.remove(); if (p.back) p.back() })
  const now = top(); if (!now) return
  now.page.classList.remove('under'); if (now.shown) now.shown(false)
  focus(now.lit && now.lit.isConnected && now.lit.offsetParent ? now.lit : now.page.querySelector('.first') || focusable(now.page)[0])
}
export function clear() { while (pages.length) { const p = pages.pop(); p.page.remove(); if (p.back) p.back() } }

function move(dir) {
  const p = top().page, from = document.activeElement
  if (!p.contains(from) || from === document.body) return focus(p.querySelector('.first') || focusable(p)[0])
  const a = from.getBoundingClientRect(), row = from.closest('.row'), flat = dir === 'left' || dir === 'right'
  let best = null, score = Infinity
  for (const e of focusable(p)) {
    if (e === from || (flat && row && e.closest('.row') !== row)) continue
    const b = e.getBoundingClientRect()
    const gap = { left: a.left - b.right, right: b.left - a.right, up: a.top - b.bottom, down: b.top - a.bottom }[dir]; if (gap < -8) continue
    const off = flat ? Math.max(0, b.top - a.bottom, a.top - b.bottom) : Math.max(0, b.left - a.right, a.left - b.right), centre = flat ? Math.abs(a.top + a.bottom - b.top - b.bottom) : 2 * Math.abs(a.left - b.left)
    if (flat && !row && off > 40) continue
    const s = gap * (flat ? 1 : 4) + off * 2 + centre * 0.1; if (s < score) { score = s; best = e }
  }
  if (!best) return
  const r = best.closest('.row'); focus(!flat && r && r !== row && r.last && r.last.isConnected && r.last.offsetParent ? r.last : best)
}
const KEYS = { 37: 'left', 38: 'up', 39: 'right', 40: 'down', 13: 'ok', 461: 'back', 27: 'back', 415: 'play', 19: 'pause', 413: 'stop', 412: 'rewind', 417: 'forward', 179: 'toggle' }
/** On a TV, going back from the first page closes the app. */
export function back() { if (pages.length > 1) leave(); else window.close() }
document.addEventListener('keydown', e => {
  const k = KEYS[e.keyCode], p = top(), typing = document.activeElement.tagName === 'INPUT'; if (!k || !p) return
  if (p.key && p.key(k, e)) return e.preventDefault()
  if (k === 'back') { e.preventDefault(); return back() }
  if (typing && (k === 'left' || k === 'right')) return
  if (['left', 'right', 'up', 'down'].includes(k)) { e.preventDefault(); moving = e.repeat; move(k); moving = false }
})
// The pointer of a Magic Remote lights things up in the same way.
document.addEventListener('mouseover', e => { const b = e.target.closest && e.target.closest('button'); if (b && top() && top().page.contains(b) && b !== document.activeElement && document.activeElement.tagName !== 'INPUT') { b.focus({ preventScroll: true }); const r = b.closest('.row'); if (r) r.last = b } })

export const working = words => el('div', { className: 'working', role: 'status' }, el('i'), el('p', {}, words))
/** Asks something. The answer is the number of the button, or -1 for going back. */
export const ask = (title, help, labels, chosen = 0) => new Promise(done => {
  let said = -1; const page = el('div', { className: 'dialog', role: 'dialog' }, el('div', { className: 'box' }, el('h2', {}, title), help && el('p', { className: 'dim' }, help), el('div', { className: 'choices' }, labels.map((l, i) => button(l, () => { said = i; leave(page) }, { className: i === chosen ? 'first' : '' })))))
  show(page, { back: () => setTimeout(() => done(said)) })
})

// Pictures are kept in memory only, so nothing about the library is written to the TV.
const kept = new Map(), queue = []; let busy = 0
export const forgetPictures = () => { kept.forEach(p => p.then(u => u && URL.revokeObjectURL(u))); kept.clear(); queue.length = 0 }
function next() { while (busy < 4 && queue.length) { busy++; const { load, ok } = queue.pop(); load().then(b => ok(URL.createObjectURL(new Blob([b]))), () => ok('')).then(() => { busy--; next() }) } }  // the latest asked for is the one being looked at
function picture(key, load) {
  if (kept.has(key)) { const p = kept.get(key); kept.delete(key); kept.set(key, p); return p }
  const p = new Promise(ok => { queue.push({ load, ok }); next() }); kept.set(key, p); p.then(u => { if (!u) kept.delete(key) })
  if (kept.size > 150) for (const [k, old] of kept) { kept.delete(k); old.then(u => { if (u && ![...document.images].some(i => i.src === u)) URL.revokeObjectURL(u) }); break }
  return p
}
const seen = new IntersectionObserver(all => all.forEach(x => { if (x.isIntersecting) { seen.unobserve(x.target); x.target.near() } }), { rootMargin: '400px' })
/** Fills `box` with a picture once it is about to be seen. */
export function paint(box, key, load) { box.near = () => picture(key, load).then(u => { if (!u) return; const i = el('img', { alt: '', src: u }); i.onload = () => { box.querySelectorAll('img').forEach(x => x !== i && x.remove()); i.className = 'in' }; i.onerror = () => { i.remove(); kept.delete(key) }; box.append(i) }); seen.observe(box); return box }
