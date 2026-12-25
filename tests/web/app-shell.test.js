'use strict';
// Guards the things that silently break an *installed* copy of the app:
// a script missing from the offline cache, a data source the CSP blocks,
// a cache version the deploy workflow can no longer stamp.
const test = require('node:test');
const assert = require('node:assert/strict');
const { read, loadGlobals } = require('./load');

const html = read('index.html');
const worker = read('service-worker.js');

function listIn(source, name) {
    const match = source.match(new RegExp(`const ${name} = \\[([\\s\\S]*?)\\];`));
    assert.ok(match, `${name} not found in service-worker.js`);
    return [...match[1].matchAll(/'([^']+)'/g)].map(m => m[1]);
}

test('every script and stylesheet index.html loads is precached', () => {
    const shell = listIn(worker, 'SHELL_FILES');
    const needed = [
        ...[...html.matchAll(/<script[^>]+src="([^"]+)"/g)].map(m => m[1]),
        ...[...html.matchAll(/<link[^>]+rel="stylesheet"[^>]+href="([^"]+)"/g)].map(m => m[1])
    ];
    assert.ok(needed.length >= 8, 'expected to find the app scripts in index.html');
    for (const file of needed) {
        assert.ok(shell.includes(`./${file}`), `${file} is loaded by index.html but missing from SHELL_FILES`);
    }
});

test('every precached file exists', () => {
    const fs = require('node:fs');
    const path = require('node:path');
    const { ROOT } = require('./load');
    for (const file of [...listIn(worker, 'SHELL_FILES'), ...listIn(worker, 'OPTIONAL_FILES')]) {
        if (file === './') continue;
        assert.ok(fs.existsSync(path.join(ROOT, file)), `${file} is precached but does not exist`);
    }
});

test('the cache version line is in the form the deploy workflow stamps', () => {
    // pages.yml rewrites this exact line with sed; if its shape changes the
    // deployment fails loudly, and this test says why before it gets there.
    assert.match(worker, /^const CACHE_VERSION = '[^']*';$/m);
    assert.match(read('.github/workflows/pages.yml'), /const CACHE_VERSION = /);
});

test('the content security policy allows every data source the app can select', () => {
    const csp = html.match(/http-equiv="Content-Security-Policy" content="([^"]+)"/);
    assert.ok(csp, 'no CSP meta tag in index.html');
    const connect = csp[1].split(';').map(s => s.trim()).find(s => s.startsWith('connect-src'));
    assert.ok(connect, 'CSP has no connect-src');

    const { TransitApi } = loadGlobals(['js/motis.js', 'js/api.js'], ['TransitApi']);
    for (const host of Object.keys(TransitApi.getProviders())) {
        assert.ok(connect.includes(`https://${host}`), `${host} is a selectable source but not in connect-src`);
    }
    const geocoder = read('js/geocode.js').match(/const ENDPOINT = 'https:\/\/([^/']+)/);
    assert.ok(connect.includes(`https://${geocoder[1]}`), 'the geocoder host is not in connect-src');
});

test('the policy does not allow inline or remote script', () => {
    const csp = html.match(/http-equiv="Content-Security-Policy" content="([^"]+)"/)[1];
    const script = csp.split(';').map(s => s.trim()).find(s => s.startsWith('script-src'));
    assert.equal(script, "script-src 'self'");
    assert.doesNotMatch(html, /<script(?![^>]*\bsrc=)[^>]*>/, 'index.html contains an inline <script>');
    assert.doesNotMatch(html, /\son[a-z]+="/, 'index.html contains an inline event handler');
});
