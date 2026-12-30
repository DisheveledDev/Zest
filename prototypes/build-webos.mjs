// Usage: node build-webos.mjs [server address]. Makes out/zest-trial-webos.ipk for webOS TV 5 (2020) and later. Without an address the app asks for it.
import { build } from 'esbuild'
import { execFileSync } from 'node:child_process'
import { cpSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, writeFileSync } from 'node:fs'
process.chdir(new URL('.', import.meta.url).pathname)
const s = JSON.parse(readFileSync(new URL('../docs/protocol-2-examples.json', import.meta.url))).session, q = JSON.stringify
await build({ entryPoints: ['webos/main.js'], outfile: 'webos/app/app.js', bundle: true, minify: true, target: 'chrome68', define: { DEVICE: q(s.device), SECRET: q(s.device_secret), SERVER: q(process.argv[2] ?? '') } })
rmSync('out/webos', { recursive: true, force: true }); mkdirSync('out/webos/ipk', { recursive: true }); cpSync('webos/app', 'out/webos/app', { recursive: true })
const info = JSON.parse(readFileSync('webos/app/appinfo.json')); if (/^\d+\.\d+\.\d+$/.test(process.env.VERSION ?? '')) info.version = process.env.VERSION
writeFileSync('out/webos/app/appinfo.json', JSON.stringify(info))
execFileSync('node_modules/.bin/ares-package', ['--no-minify', 'out/webos/app', '-o', 'out/webos/ipk'], { stdio: ['ignore', 'ignore', 'inherit'] })
renameSync('out/webos/ipk/' + readdirSync('out/webos/ipk').find(f => f.endsWith('.ipk')), 'out/zest-trial-webos.ipk'); console.log('out/zest-trial-webos.ipk')
