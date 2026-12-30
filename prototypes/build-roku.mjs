// Usage: node build-roku.mjs SERVER-ADDRESS, such as http://192.168.1.20:42425. Makes out/zest-trial-roku.zip to upload to a Roku in developer mode.
import { execFileSync } from 'node:child_process'
import { cpSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
if (!process.argv[2]) throw Error('give the address of the test server')
process.chdir(new URL('.', import.meta.url).pathname); rmSync('out/roku', { recursive: true, force: true }); mkdirSync('out/roku', { recursive: true }); cpSync('roku/app', 'out/roku', { recursive: true })
const { one_time_code, first_device, first_secret, start, start_reply, reply } = JSON.parse(readFileSync('../docs/protocol-2-examples.json')).basic
writeFileSync('out/roku/source/example.json', JSON.stringify({ one_time_code, first_device, first_secret, start, start_reply, reply })); writeFileSync('out/roku/source/server.txt', process.argv[2])
rmSync('out/zest-trial-roku.zip', { force: true }); execFileSync('zip', ['-qr', '../zest-trial-roku.zip', '.'], { cwd: 'out/roku' }); console.log('out/zest-trial-roku.zip')
