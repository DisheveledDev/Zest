// Makes out/zest-webos.ipk for webOS TV 22 (2022) and later. VERSION sets its version.
import { build } from 'esbuild'
import { execFileSync } from 'node:child_process'
import { cpSync, mkdirSync, readFileSync, readdirSync, renameSync, rmSync, writeFileSync } from 'node:fs'
process.chdir(new URL('.', import.meta.url).pathname); rmSync('out/webos', { recursive: true, force: true }); mkdirSync('out/webos/ipk', { recursive: true }); cpSync('webos/app', 'out/webos/app', { recursive: true })
const info = JSON.parse(readFileSync('webos/app/appinfo.json')); if (/^\d+\.\d+\.\d+$/.test(process.env.VERSION ?? '')) info.version = process.env.VERSION
writeFileSync('out/webos/app/appinfo.json', JSON.stringify(info))
await build({ entryPoints: ['webos/main.js'], outfile: 'out/webos/app/app.js', bundle: true, minify: true, target: 'chrome87', define: { VERSION: JSON.stringify(info.version) }, legalComments: 'eof' })
if (!process.argv.includes('--no-package')) {
  execFileSync('node_modules/.bin/ares-package', ['--no-minify', 'out/webos/app', '-o', 'out/webos/ipk'], { stdio: ['ignore', 'ignore', 'inherit'] })
  renameSync('out/webos/ipk/' + readdirSync('out/webos/ipk').find(f => f.endsWith('.ipk')), 'out/zest-webos.ipk'); console.log('out/zest-webos.ipk')
}
