// Plays encrypted pieces through Media Source Extensions. Only what is about to be shown is kept, in memory.
const PART = 1 << 20, AHEAD_SECONDS = 20, AHEAD_BYTES = 24 << 20, BEHIND = 5
const wait = (o, e) => new Promise((ok, no) => { const done = f => x => { o.removeEventListener(e, a); o.removeEventListener('error', b); f(x) }, a = done(ok), b = done(() => no(Error(e + ' failed'))); o.addEventListener(e, a); o.addEventListener('error', b) })
export class Player {
  constructor(session, item, video) { Object.assign(this, { session, item, video, round: 0, most: 0, full: 0, closed: false, problem: null }) }
  async open(language = 'en') {
    const { tracks } = await this.session.ask('stream.open', { item: this.item }); this.tracks = tracks
    const v = tracks.find(t => t.kind === 'video'), a = tracks.find(t => t.language === language)
    this.types = [v, a].map(t => `${t.kind}/mp4; codecs="${t.codec}"`)
    for (const t of this.types) if (!MediaSource.isTypeSupported(t)) throw Error('this device cannot play ' + t)
    this.media = new MediaSource(); this.video.src = URL.createObjectURL(this.media); await wait(this.media, 'sourceopen')
    this.media.duration = v.pieces.reduce((s, p) => s + p[0], 0)
    this.lanes = [v, a].map((track, i) => ({ track, buffer: this.media.addSourceBuffer(this.types[i]), i }))
    this.video.addEventListener('seeking', this.seek = () => { this.round++ })
    this.lanes.forEach(l => this.run(l).catch(e => { this.problem = String(e && e.message || e) }))
  }
  piece(track, time) { let at = 0; for (let i = 0; i < track.pieces.length; i++) { const end = at + track.pieces[i][0]; if (time < end - 0.05) return { i, at, end, bytes: track.pieces[i][1] }; at = end } return null }
  has(b, t) { for (let i = 0; i < b.buffered.length; i++) if (b.buffered.start(i) <= t + 0.15 && b.buffered.end(i) > t + 0.05) return b.buffered.end(i); return null }
  stop(b) { if (this.media.readyState === 'open') b.abort() }  // not allowed once everything has been fed in
  async append(b, data) {
    for (;;) {
      try { b.appendBuffer(data); await wait(b, 'updateend'); return } catch (e) {
        if (e.name !== 'QuotaExceededError') throw e
        this.full++; await this.drop(b, 0, this.video.currentTime - 1); await new Promise(r => setTimeout(r, 300))  // the TV's own limit: make room, then try again
        if (this.closed) return
      }
    }
  }
  async drop(b, from, to) { if (to > from + 0.1 && b.buffered.length && b.buffered.start(0) < to) { b.remove(from, to); await wait(b, 'updateend') } }
  fetch(lane, i, offset, length) { return this.session.media('stream.read', { item: this.item, track: lane.track.id, piece: i, offset, length }) }
  async run(lane) {
    const b = lane.buffer; let track = null, round = -1, next = 0
    while (!this.closed) {
      if (lane.track !== track) {  // the first time, or another soundtrack was chosen
        if (track) { this.stop(b); await this.drop(b, 0, Infinity) }
        track = lane.track; await this.append(b, await this.fetch(lane, -1, 0, track.header)); round = -1
      }
      const now = this.video.currentTime
      if (round !== this.round) { round = this.round; this.stop(b); next = now }
      const end = this.has(b, now); if (end === null) next = Math.min(next, now); next = Math.max(next, end || now)
      const p = this.piece(track, next), rate = p ? p.bytes / (p.end - p.at) : 0
      if (!p || next - now > AHEAD_SECONDS || (next - now) * rate > AHEAD_BYTES) {
        if (!p) { lane.done = true; if (this.lanes.every(l => l.done && !l.buffer.updating) && this.media.readyState === 'open') this.media.endOfStream() }
        await new Promise(r => setTimeout(r, 200)); continue
      }
      lane.done = false; await this.drop(b, 0, now - BEHIND)
      // Parts are fetched three at a time and given to the player in order, so it can start before a large piece has all arrived.
      const parts = Math.ceil(p.bytes / PART), going = []; const get = k => { const g = this.fetch(lane, p.i, k * PART, PART); g.catch(() => {}); return g }
      for (let k = 0; k < parts; k++) {
        while (going.length < 3 && k + going.length < parts) going.push(get(k + going.length))
        const data = await going.shift(); if (this.closed) return
        if (round !== this.round || lane.track !== track) break
        await this.append(b, data)
        if (k === parts - 1) next = p.end
      }
      let held = 0; for (let i = 0; i < b.buffered.length; i++) held += b.buffered.end(i) - b.buffered.start(i); if (!lane.i) this.most = Math.max(this.most, held * rate)
    }
  }
  sound(language) { this.lanes[1].track = this.tracks.find(t => t.language === language) }
  close() { this.closed = true; this.video.removeEventListener('seeking', this.seek); this.video.removeAttribute('src'); this.video.load() }
}
