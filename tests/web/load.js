'use strict';
// The app's scripts are plain browser files, each defining one global
// (`const TransitApi = (() => { … })()`), not modules. This loads the ones
// that hold no DOM code into a bare context so their logic can be tested
// under Node without a browser or a build step.
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const ROOT = path.join(__dirname, '..', '..');
const read = (file) => fs.readFileSync(path.join(ROOT, file), 'utf8');

/**
 * @param {string[]} files  repo-relative scripts, in load order
 * @param {string[]} names  globals to hand back
 * @param {Object} [globals] extra globals (e.g. a fake `fetch`)
 */
function loadGlobals(files, names, globals = {}) {
    const context = vm.createContext({
        console, URL, URLSearchParams, AbortController, setTimeout, clearTimeout,
        Date, Math, JSON, isFinite, parseInt, parseFloat,
        window: { location: { search: '' } },
        ...globals
    });
    for (const file of files) vm.runInContext(read(file), context, { filename: file });
    // Top-level `const` is visible to later scripts but is not a property of
    // the global object, so it is read out from inside the context.
    return vm.runInContext(`({ ${names.join(', ')} })`, context);
}

module.exports = { ROOT, read, loadGlobals };
