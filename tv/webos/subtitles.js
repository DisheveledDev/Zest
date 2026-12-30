// Subtitle files as lines with times, the same way as the Apple apps read them.
const MOST = 20000
function decode(b) {
  const as = (kind, fatal) => new TextDecoder(kind, { fatal }).decode(b)
  if (b[0] === 0xff && b[1] === 0xfe) return as('utf-16le'); if (b[0] === 0xfe && b[1] === 0xff) return as('utf-16be')
  try { return as('utf-8', true) } catch { return as('windows-1252') }  // older files are often Windows text
}
function time(s) {
  const p = s.trim().replace(',', '.').split(':'); if (p.length < 2 || p.length > 3) return null
  let t = 0; for (const x of p) { if (!/^\d+(\.\d+)?$/.test(x)) return null; t = t * 60 + +x } return t
}
const clean = s => { let t = s.slice(0, 1000).replace(/\{\\[^{}]*\}|<\/?[a-zA-Z][^<>]*>|<[0-9:.]+>/g, ''); for (const [a, b] of [['&lt;', '<'], ['&gt;', '>'], ['&nbsp;', ' '], ['&lrm;', ''], ['&rlm;', ''], ['&amp;', '&']]) t = t.split(a).join(b); return t.trim() }
function blocks(lines) {
  const out = []
  for (let i = 0; i < lines.length && out.length < MOST; i++) {
    const at = lines[i].indexOf('-->'); if (at < 0) continue
    const start = time(lines[i].slice(0, at)), end = time(lines[i].slice(at + 3).trim().split(/\s/)[0]); if (start === null || end === null) continue
    const words = []; while (i + 1 < lines.length && lines[i + 1].trim()) words.push(lines[++i])
    out.push({ start, end, text: clean(words.join('\n')) })
  }
  return out
}
function ass(lines) {
  let fields = ['layer', 'start', 'end', 'style', 'name', 'marginl', 'marginr', 'marginv', 'effect', 'text'], events = false; const out = []
  for (const l of lines) {
    if (out.length >= MOST) break
    if (l[0] === '[') { events = l.toLowerCase().startsWith('[events]'); continue }
    const c = l.indexOf(':'); if (!events || c < 0) continue
    if (l.startsWith('Format:')) { fields = l.slice(c + 1).split(',').map(x => x.trim().toLowerCase()); continue }
    if (!l.startsWith('Dialogue:') || fields[fields.length - 1] !== 'text') continue
    const v = l.slice(c + 1).split(','); if (v.length < fields.length) continue
    const words = v.slice(fields.length - 1).join(','), start = time(v[fields.indexOf('start')] || ''), end = time(v[fields.indexOf('end')] || '')
    if (start === null || end === null || words.includes('\\p1')) continue  // a drawing, not words
    out.push({ start, end, text: clean(words.replace(/\\[Nn]/g, '\n').replace(/\\h/g, ' ')) })
  }
  return out
}
export class Subtitles {
  constructor(bytes, format) {
    const lines = decode(bytes).replace(/^\ufeff/, '').replace(/\r\n?/g, '\n').split('\n')
    this.cues = (format === 'ass' || format === 'ssa' ? ass(lines) : blocks(lines)).filter(c => c.end > c.start && c.text).map((c, i) => [c, i]).sort((a, b) => a[0].start - b[0].start || a[1] - b[1]).map(x => x[0])
    this.longest = this.cues.reduce((m, c) => Math.max(m, c.end - c.start), 0)
  }
  /** What to show at a moment. Overlapping lines are shown together. */
  at(t) {
    let lo = 0, hi = this.cues.length; while (lo < hi) { const m = (lo + hi) >> 1; if (this.cues[m].start <= t) lo = m + 1; else hi = m }
    const found = []; while (lo > 0 && found.length < 8 && this.cues[lo - 1].start >= t - this.longest) { lo--; if (this.cues[lo].end > t) found.unshift(this.cues[lo].text) }
    return found.join('\n')
  }
}
