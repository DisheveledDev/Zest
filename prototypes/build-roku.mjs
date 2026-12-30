// Usage: node build-roku.mjs [SERVER-ADDRESS], such as http://192.168.1.20:42425. Without one the app asks for it. Makes out/zest-trial-roku.zip to upload to a Roku in developer mode.
import { execFileSync } from 'node:child_process'
import { cpSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
process.chdir(new URL('.', import.meta.url).pathname); rmSync('out/roku', { recursive: true, force: true }); mkdirSync('out/roku', { recursive: true }); cpSync('roku/app', 'out/roku', { recursive: true })
const { one_time_code, first_device, first_secret, start, start_reply, reply } = JSON.parse(readFileSync('../docs/protocol-2-examples.json')).basic
writeFileSync('out/roku/source/example.json', JSON.stringify({ one_time_code, first_device, first_secret, start, start_reply, reply })); writeFileSync('out/roku/source/server.txt', (process.argv[2] ?? '') + '\n')
const v = process.env.VERSION?.match(/^(\d+)\.(\d+)\.(\d+)$/)
if (v) writeFileSync('out/roku/manifest', readFileSync('out/roku/manifest', 'utf8').replace(/major_version=.*/, `major_version=${v[1]}`).replace(/minor_version=.*/, `minor_version=${v[2]}`).replace(/build_version=.*/, `build_version=${v[3]}`))
rmSync('out/zest-trial-roku.zip', { force: true }); execFileSync('zip', ['-qr', '../zest-trial-roku.zip', '.'], { cwd: 'out/roku' }); console.log('out/zest-trial-roku.zip')
