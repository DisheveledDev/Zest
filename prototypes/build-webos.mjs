// Usage: node build-webos.mjs [server address]. Makes webos/app/app.js for the browser in webOS TV 5 (2020) and later.
import { build } from 'esbuild'
import { readFileSync } from 'node:fs'
const s = JSON.parse(readFileSync(new URL('../docs/protocol-2-examples.json', import.meta.url))).session, q = JSON.stringify
await build({ entryPoints: ['webos/main.js'], outfile: 'webos/app/app.js', bundle: true, minify: true, target: 'chrome68', define: { DEVICE: q(s.device), SECRET: q(s.device_secret), SERVER: q(process.argv[2] ?? '') } })
