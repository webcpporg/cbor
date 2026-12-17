// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// Usage: node run.mjs chrome|firefox check|measure <program.js>.
// Playwright fulfills the entire page in memory. No server or CDN is required.
import assert from 'node:assert/strict'
import {spawnSync} from 'node:child_process'
import {createHash} from 'node:crypto'
import {existsSync, readFileSync, writeFileSync} from 'node:fs'
import {basename, dirname, join, resolve} from 'node:path'
import {fileURLToPath} from 'node:url'
import {chromium, firefox} from 'playwright'

const [engine, mode, file] = process.argv.slice(2)
assert.ok(['chrome', 'firefox'].includes(engine) && ['check', 'measure'].includes(mode) && file)
const here = dirname(fileURLToPath(import.meta.url))
const program = resolve(file)
const binary = program.replace(/\.js$/, '.wasm')
const packages = JSON.parse(readFileSync(join(here, 'package.json'), 'utf8')).devDependencies
const origin = 'http://127.0.0.1'
const js = 'text/javascript'

// On macOS the Playwright Firefox build can fail to launch. Run the Linux
// build from the same pinned Playwright image as WebCPP's crypto lane. The
// image must already exist. Both mounts are read-only and the network is off.
function dockerFirefox() {
    const image = 'mcr.microsoft.com/playwright:v1.59.0-noble'
        + '@sha256:11707c5282fec52f0705aad3a23f46b3409b3de4aed378b3dbe118d8b8c87b67'
    const child = spawnSync('docker', ['run', '--rm', '--init', '--pull', 'never',
        '--network', 'none', '--shm-size=512m', '-v', here + ':/test:ro',
        '-v', dirname(program) + ':/build:ro', '-w', '/test', image,
        'timeout', '140', 'node', 'run.mjs', engine, mode, '/build/' + basename(program), '--child'],
        {encoding: 'utf8'})
    if (child.error || child.status === 125) {
        throw new Error('Firefox requires FIREFOX or a local Docker image. Run docker pull '
            + image + '\n' + child.stderr, {cause: child.error})
    }
    assert.equal(child.status, 0, child.stderr || 'Could not run Firefox in ' + image)
    return {...JSON.parse(child.stdout), image}
}

async function loadPage(page) {
    const resources = new Map([
        ['/', ['text/html', '<!doctype html><meta charset=utf-8><title>CBOR tests</title>']],
        ['/compare.mjs', [js, readFileSync(join(here, 'compare.mjs'))]],
        ['/roundtrip.js', [js, readFileSync(program)]],
        ['/' + basename(binary), ['application/wasm', readFileSync(binary)]],
    ])
    await page.route('**/*', async route => {
        const url = new URL(route.request().url())
        if (url.origin !== origin) return route.abort()
        const path = url.pathname
        if (resources.has(path)) {
            const [contentType, body] = resources.get(path)
            return route.fulfill({contentType, body})
        }
        if (/^\/(cborg|cbor-x)\/(?:[A-Za-z0-9_-]+\/)*[A-Za-z0-9_-]+\.js$/.test(path)) {
            const source = join(here, 'node_modules', path)
            if (existsSync(source)) return route.fulfill({contentType: js, path: source})
        }
        return route.fulfill({status: 404, body: 'Unexpected resource ' + path})
    })
    await page.goto(origin + '/')
}

// V8-specific estimate, not RSS. Collect before each reading and measure the
// heap and external ArrayBuffer backing storage of a retained batch together.
async function jsMemory(page, rows) {
    const session = await page.context().newCDPSession(page)
    const memory = async () => {
        await session.send('HeapProfiler.collectGarbage')
        const {usedSize, backingStorageSize} = await session.send('Runtime.getHeapUsage')
        assert.ok(Number.isFinite(backingStorageSize))
        return usedSize + backingStorageSize
    }
    for (const [input, row] of Object.entries(rows)) {
        row.jsRetainedSamples = {}
        for (const codec of ['cborg', 'cbor-x']) {
            const retain = count => page.evaluate(args => window.compare.retain(...args),
                [codec, input, count])
            const samples = []
            for (let n = 0; n < 5; ++n) {
                await retain(0)
                const before = await memory()
                await retain(64)
                samples.push(((await memory()) - before) / 64)
            }
            await retain(0)
            row.jsRetainedSamples[codec] = samples
        }
    }
}

async function execute() {
    const isChrome = engine === 'chrome'
    const hint = isChrome ? 'Set CHROME to the Chrome executable.'
        : 'Set FIREFOX to the Firefox executable for Playwright ' + packages.playwright + '.'
    const browser = await (isChrome ? chromium : firefox).launch({
        executablePath: isChrome ? process.env.CHROME : process.env.FIREFOX,
        channel: isChrome && !process.env.CHROME ? 'chrome' : undefined,
        headless: true,
    }).catch(cause => {
        throw new Error('CBOR browser tests could not start ' + engine + '. ' + hint, {cause})
    })
    try {
        const page = await browser.newPage()
        const errors = []
        page.on('pageerror', error => errors.push(error.message))
        page.on('console', msg => {
            if (msg.type() === 'error') errors.push(msg.text())
        })
        await loadPage(page)
        const report = await page.evaluate(async measuring => {
            window.compare = await import('/compare.mjs')
            return window.compare.run(measuring)
        }, mode === 'measure')
        assert.match(report.agent, isChrome ? /Chrome\// : /Firefox\//)
        assert.equal(report.acceptanceStatus, 0)
        assert.ok(report.acceptanceFixtures > 0)
        assert.deepEqual(Object.keys(report.rows), ['jade', 'integers', 'binary'])
        if (mode === 'measure') {
            for (const row of Object.values(report.rows)) {
                for (const codec of ['webcpp', 'cborg', 'cbor-x']) {
                    assert.equal(row.timings[codec].milliseconds.length, 9)
                    assert.ok(Number.isFinite(row.timings[codec].microseconds))
                }
            }
            if (isChrome) await jsMemory(page, report.rows)
        }
        assert.deepEqual(errors, [])
        const wasmSha256 = createHash('sha256').update(readFileSync(binary)).digest('hex')
        return {engine, mode, browser: browser.version(), host: process.platform + '-' + process.arch,
            recorded: new Date().toISOString(), packages, wasmSha256,
            ...report}
    } finally {
        await browser.close()
    }
}

const report = process.platform === 'darwin' && engine === 'firefox' && !process.env.FIREFOX
    ? dockerFirefox() : await execute()
if (process.argv[5] === '--child') {
    console.log(JSON.stringify(report))
} else {
    writeFileSync(program + '.report.json', JSON.stringify(report, null, 2) + '\n')
    console.log(engine, report.browser, mode, report.acceptanceFixtures,
        'acceptance fixtures and DOM checks passed')
    if (mode === 'measure') console.log(JSON.stringify(report))
}
