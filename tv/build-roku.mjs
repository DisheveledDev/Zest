// Usage: node build-roku.mjs. Makes out/zest-roku.zip from the files in roku. VERSION=1.2.3 sets the version it shows.
import { execFileSync } from 'node:child_process'
import { cpSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs'
process.chdir(new URL('.', import.meta.url).pathname)
const at = 'out/roku', bsc = 'out/bsconfig.json'
mkdirSync('out', { recursive: true }); writeFileSync(bsc, JSON.stringify({ rootDir: '../roku', files: ['manifest', 'source/**/*', 'components/**/*'], createPackage: false, stagingDir: 'staging-roku', diagnosticSeverityOverrides: {} }))
execFileSync(process.execPath, ['node_modules/brighterscript/dist/cli.js', '--project', bsc, '--noEmit', '--log-level', 'error'], { stdio: 'inherit' })  // stops here if anything is wrong
rmSync(at, { recursive: true, force: true }); cpSync('roku', at, { recursive: true })
const v = process.env.VERSION?.match(/^(\d+)\.(\d+)\.(\d+)$/)
if (v) writeFileSync(at + '/manifest', readFileSync(at + '/manifest', 'utf8').replace(/major_version=.*/, `major_version=${v[1]}`).replace(/minor_version=.*/, `minor_version=${v[2]}`).replace(/build_version=.*/, `build_version=${v[3]}`))
rmSync('out/zest-roku.zip', { force: true }); execFileSync('zip', ['-qrX', '../zest-roku.zip', '.', '-x', '.*'], { cwd: at }); console.log('out/zest-roku.zip')
