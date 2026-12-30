import { Session, cipher, subtle } from './client.js'
import { Player } from './player.js'
const $ = id => document.getElementById(id), results = {}, wait = ms => new Promise(r => setTimeout(r, ms))
const row = (name, value, good) => { results[name] = value; let e = document.querySelector(`[data-n="${name}"]`); if (!e) { e = document.createElement('li'); e.dataset.n = name; $('list').appendChild(e) } e.className = good === undefined ? '' : good ? 'good' : 'bad'; e.textContent = name + ': ' + value }
async function speed(native) { const c = await cipher(new Uint8Array(32).fill(7), native), n = new Uint8Array(12), a = new Uint8Array(40), s = await c.seal(n, a, new Uint8Array(1 << 20)); let k = 0; const t = performance.now(); while (performance.now() - t < 1500) { await c.open(n, a, s); k++ } return Math.round(k * 8.388608 / ((performance.now() - t) / 1000)) }
async function until(f, seconds) { for (let i = 0; i < seconds * 20; i++) { if (f()) return true; await wait(50) } return false }
// Which tone is playing, for trials without a speaker: English is 440 Hz and French is 880
let video = $('video'), ears = null; function tone() {
  if (!ears) { const c = new AudioContext(), a = c.createAnalyser(); a.fftSize = 8192; c.createMediaElementSource(video).connect(a); ears = { c, a } }
  const d = new Float32Array(ears.a.frequencyBinCount); ears.a.getFloatFrequencyData(d); return Math.round(d.indexOf(Math.max(...d)) * ears.c.sampleRate / 8192)
}
async function play(s, item, label) {
  const fresh = video.cloneNode(); video.replaceWith(fresh); video = fresh; if (ears) ears.c.close(); ears = null
  const p = new Player(s, item, video), t0 = performance.now(), before = Object.assign({}, s.times)
  try {
    await p.open(); if (window.QUIET) tone(); await video.play()
    const ok = await until(() => video.currentTime > 0.3 || p.problem, 20); if (!ok || p.problem) throw Error(p.problem || 'did not start')
    row(label + ' first picture', Math.round(performance.now() - t0) + ' ms', true)
    const q = () => video.getVideoPlaybackQuality ? video.getVideoPlaybackQuality() : { droppedVideoFrames: 0, totalVideoFrames: 0 }, stalls = []
    video.addEventListener('waiting', () => stalls.push(+video.currentTime.toFixed(1)))
    const at = video.currentTime, clock = performance.now(); await wait(9000)
    const pace = (video.currentTime - at) / ((performance.now() - clock) / 1000); row(label + ' plays', `${Math.round(pace * 100)}% of full speed, ${q().droppedVideoFrames} of ${q().totalVideoFrames} frames dropped, ${stalls.length} stops, ${video.videoWidth}x${video.videoHeight}`, pace > 0.97 && !stalls.length)
    const t = performance.now(); video.currentTime = item === 'hd' ? 41.5 : 17; const jumped = await until(() => !video.seeking && video.readyState > 2, 15); row(label + ' jump', jumped ? Math.round(performance.now() - t) + ' ms' : 'failed', jumped)
    const from = video.currentTime; const heard = window.QUIET ? tone() + ' Hz, then ' : ''; p.sound('fr'); await wait(3500); const now = window.QUIET ? tone() + ' Hz' : 'listen: it should be higher'; const went = video.currentTime - from, b = p.lanes[1].buffer
    row(label + ' other soundtrack', went > 1.5 && b.buffered.length ? heard + now : `stuck after ${went.toFixed(1)} s`, went > 1.5 && b.buffered.length > 0)
    row(label + ' memory', `${Math.round(p.most / 1e6)} MB held at most, TV full ${p.full} times`)
    row(label + ' decrypt', Math.round((s.times.bytes - (before.bytes || 0)) * 8 / 1000 / (s.times.decrypt - (before.decrypt || 0))) + ' Mbps while playing')
    if (p.problem) throw Error(p.problem)
  } catch (e) { row(label, String(e && e.message || e) + (video.error ? ` (${video.error.code} ${video.error.message})` : ''), false) } finally { p.close() }
}
async function go(base) {
  localStorage.zest = base; $('ask').hidden = true
  row('browser', navigator.userAgent.replace(/.*(Chrome\/[\d.]+).*/, '$1')); row('opened from', location.protocol + (window.isSecureContext ? ' secure' : ' not secure')); row('built-in AES', subtle ? 'yes' : 'no', !!subtle)
  try {
    if (subtle) { const m = await speed(true); row('built-in AES speed', m + ' Mbps', m > 120) } const j = await speed(false); row('JavaScript AES speed', j + ' Mbps', j > 120)
    const s = await new Session(base, DEVICE, SECRET).start(); row('session', `${s.times.total} ms, ${s.times.kemKeys} for the ML-KEM key`, true)
    let refused = false; try { await new Session(base, DEVICE, DEVICE + DEVICE).start() } catch (e) { refused = true } row('wrong secret refused', refused ? 'yes' : 'NO', refused)
    const { items } = await s.ask('library.list')
    if (items.includes('hd')) await play(s, 'hd', '1080p')
    if (items.includes('uhd')) await play(s, 'uhd', '4K')
    await s.ask('report', { from: 'webos', results })
  } catch (e) { row('stopped', String(e && e.message || e), false) }
  row('finished', new Date().toLocaleTimeString()); window.DONE = results
}
$('ask').onsubmit = e => { e.preventDefault(); let a = $('address').value.trim(); if (!/^https?:/.test(a)) a = 'http://' + a; if (!/:\d+$/.test(a)) a += ':42425'; go(a) }
$('address').value = localStorage.zest || SERVER; $('address').focus(); if (window.AUTO) go(window.AUTO)
