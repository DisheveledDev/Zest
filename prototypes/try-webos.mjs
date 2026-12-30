// Runs the webOS app from a file, as a TV does, in a Chrome of the same version. Usage: node try-webos.mjs CHROME SERVER
import puppeteer from 'puppeteer-core'
const b = await puppeteer.launch({ executablePath: process.argv[2], headless: process.env.SHOW ? false : 'new', args: ['--autoplay-policy=no-user-gesture-required', '--window-size=1920,1080'], defaultViewport: { width: 1920, height: 1080 } }), p = await b.newPage()
p.on('console', m => console.log('console:', m.text())); p.on('pageerror', e => console.log('error:', e.message)); p.on('requestfailed', r => console.log('failed:', r.url().slice(0, 80), r.failure()?.errorText))
await p.evaluateOnNewDocument(a => { window.AUTO = a; window.QUIET = true }, process.argv[3]); await p.goto('file://' + new URL('webos/app/index.html', import.meta.url).pathname)
await p.waitForFunction('window.DONE', { timeout: 80000 }).catch(() => console.log('timed out')); await p.screenshot({ path: 'out/webos.png' })
console.log(await p.evaluate(() => [...document.querySelectorAll('li')].map(e => (e.className || '-').padEnd(5) + e.textContent).join('\n'))); await b.close()
