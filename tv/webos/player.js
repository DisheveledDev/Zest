// Plays encrypted pieces through Media Source Extensions. Only what is about to be shown is kept, in memory.
import { Problem } from './client.js'
const PART = 1 << 20, AHEAD_SECONDS = 20, AHEAD_BYTES = 24 << 20, BEHIND = 5, pause = ms => new Promise(r => setTimeout(r, ms))
const wait = (o, e) => new Promise((ok, no) => { const done = f => x => { o.removeEventListener(e, a); o.removeEventListener('error', b); f(x) }, a = done(ok), b = done(() => no(new Problem('unplayable'))); o.addEventListener(e, a); o.addEventListener('error', b) })
const type = t => `${t.kind}/mp4; codecs="${t.codec}"`
export class Player {
  /** `failed` is called with what went wrong once it cannot go on. */
  constructor(server, item, video, failed) { Object.assign(this, { server, item, video, failed, round: 0, closed: false }) }
  async open(language, from) {
    // A large file takes the server a while the first time. It says so, and is asked again.
    for (let t = 0; !this.tracks; t++) try { this.tracks = (await this.server.ask('stream.open', { item: this.item })).tracks } catch (e) { if (e.code !== 'preparing' || this.closed || t > 60) throw e }
    if (this.closed) return
    const v = this.tracks.find(t => t.kind === 'video'), all = this.tracks.filter(t => t.kind === 'audio')
    this.sounds = all.filter(t => MediaSource.isTypeSupported(type(t)))
    if (!v || !MediaSource.isTypeSupported(type(v)) || (all.length && !this.sounds.length)) throw new Problem('unplayable')
    this.sound = this.sounds.find(t => t.language === language) || this.sounds[0]
    this.media = new MediaSource(); this.url = URL.createObjectURL(this.media); this.video.src = this.url; await wait(this.media, 'sourceopen')
    this.length = v.pieces.reduce((s, p) => s + p[0], 0); this.media.duration = this.length
    this.lanes = [v, this.sound].filter(Boolean).map((track, i) => ({ track, buffer: this.media.addSourceBuffer(type(track)), i }))
    this.seeking = () => { this.round++ }; this.video.addEventListener('seeking', this.seeking)
    if (from > 0) this.video.currentTime = Math.min(from, Math.max(0, this.length - 1))
    this.lanes.forEach(l => this.run(l).catch(e => { if (!this.closed && !this.stopped) { this.stopped = true; this.failed(e) } }))
  }
  piece(track, time) { let at = 0; for (let i = 0; i < track.pieces.length; i++) { const end = at + track.pieces[i][0]; if (time < end - 0.05) return { i, at, end, bytes: track.pieces[i][1] }; at = end } return null }
  has(b, t) { for (let i = 0; i < b.buffered.length; i++) if (b.buffered.start(i) <= t + 0.15 && b.buffered.end(i) > t + 0.05) return b.buffered.end(i); return null }
  halt(b) { if (this.media.readyState === 'open') b.abort() }  // not allowed once everything has been fed in
  async append(b, data) {
    for (;;) {
      if (this.closed) return
      try { b.appendBuffer(data); await wait(b, 'updateend'); return } catch (e) {
        if (e.name !== 'QuotaExceededError') throw e
        await this.drop(b, 0, this.video.currentTime - 1); await pause(300)  // the TV's own limit: make room, then try again
      }
    }
  }
  async drop(b, from, to) { if (to > from + 0.1 && b.buffered.length && b.buffered.start(0) < to) { b.remove(from, to); await wait(b, 'updateend') } }
  async fetch(track, piece, offset, length) {
    for (let tries = 1; ; tries++) try { return await this.server.media('stream.read', { item: this.item, track: track.id, piece, offset, length }) } catch (e) {
      if (this.closed || tries > 5 || !['offline', 'refused', 'preparing'].includes(e.code)) throw e
      await pause(1000 * tries)  // Wi-Fi drops now and then
    }
  }
  async run(lane) {
    const b = lane.buffer; let track = null, round = -1, next = 0
    while (!this.closed) {
      if (lane.track !== track) {  // the first time, or another soundtrack was chosen
        if (track) { this.halt(b); await this.drop(b, 0, Infinity); if (track.codec !== lane.track.codec) b.changeType(type(lane.track)) }
        track = lane.track; let head = 0; while (head < track.header) { const h = await this.fetch(track, -1, head, PART); if (!h.length) throw new Problem('unplayable'); await this.append(b, h); head += h.length } round = -1
      }
      const now = this.video.currentTime
      if (round !== this.round) { round = this.round; this.halt(b); next = now }
      const end = this.has(b, now); if (end === null) next = Math.min(next, now); next = Math.max(next, end || now)
      const p = this.piece(track, next), rate = p ? p.bytes / (p.end - p.at) : 0
      if (!p || next - now > AHEAD_SECONDS || (next - now) * rate > AHEAD_BYTES) {
        if (!p) { lane.done = true; if (this.lanes.every(l => l.done && !l.buffer.updating) && this.media.readyState === 'open') this.media.endOfStream() }
        await pause(200); continue
      }
      lane.done = false; await this.drop(b, 0, now - BEHIND)
      // Parts are fetched three at a time and given to the player in order, so it can start before a large piece has all arrived.
      const parts = Math.ceil(p.bytes / PART), going = [], get = k => { const g = this.fetch(track, p.i, k * PART, PART); g.catch(() => {}); return g }
      for (let k = 0; k < parts; k++) {
        while (going.length < 3 && k + going.length < parts) going.push(get(k + going.length))
        const data = await going.shift(); if (this.closed) return
        if (round !== this.round || lane.track !== track) break
        await this.append(b, data)
        if (k === parts - 1) next = p.end
      }
    }
  }
  /** False if this TV has to start again to change to it. */
  choose(track) {
    if (track.codec !== this.sound.codec && !SourceBuffer.prototype.changeType) return false
    this.sound = track; this.lanes[1].track = track; return true
  }
  close() {
    this.closed = true; if (this.seeking) this.video.removeEventListener('seeking', this.seeking)
    this.video.pause(); this.video.removeAttribute('src'); this.video.load(); if (this.url) URL.revokeObjectURL(this.url)
  }
}
