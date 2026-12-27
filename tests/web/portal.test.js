// The line filter of the device's configuration page (esp32/web/portal.html):
// what the page shows for a station and what it sends back to be stored.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const page = fs.readFileSync(path.join(__dirname, '../../esp32/web/portal.html'), 'utf8');

// The functions stand between these two places of the page and need no DOM.
const from = page.indexOf('const rowsOf = ');
const to = page.indexOf('function closeLines()');
assert.ok(from > 0 && to > from, 'the line filter code has moved in portal.html');
const { mergeLines, filterTexts, stationLines } = new Function(
    'escHtml', page.slice(from, to) + '; return { mergeLines, filterTexts, stationLines };'
)(s => s);

const SAMPLE = [
    { line: '100', product: 'bus', directions: ['Zoo'] },
    { line: 'U8', product: 'subway', directions: ['Wittenau', 'Hermannstraße'] },
    { line: 'U2', product: 'subway', directions: ['Pankow', 'Ruhleben'] },
    { line: 'M4', product: 'tram', directions: ['Falkenberg'] }
];
const names = lines => lines.map(l => l.line);

test('without a choice everything is ticked, and nothing is stored', () => {
    const lines = mergeLines(SAMPLE, '', '');
    assert.deepEqual(names(lines), ['U2', 'U8', 'M4', '100']);
    assert.ok(lines.every(l => l.on && l.dirs.every(d => d.on)));
    assert.deepEqual(filterTexts(lines), { lines: '', hidden: '' });
});

test('a choice survives being opened and saved again', () => {
    const stored = { lines: 'U2\tsubway\nM4\ttram', hidden: 'U2\tPankow' };
    const lines = mergeLines(SAMPLE, stored.lines, stored.hidden);
    assert.deepEqual(names(lines.filter(l => l.on)), ['U2', 'M4']);
    assert.deepEqual(filterTexts(lines), stored);
});

test('chosen lines and hidden destinations that do not run right now are kept', () => {
    const stored = { lines: 'N2\tbus\nU2\tsubway', hidden: 'U2\tTheodor-Heuss-Platz' };
    const lines = mergeLines(SAMPLE, stored.lines, stored.hidden);
    const night = lines.find(l => l.line === 'N2');
    assert.ok(night.on && !night.seen);
    const texts = filterTexts(lines);
    assert.deepEqual(texts.lines.split('\n').sort(), stored.lines.split('\n').sort());
    assert.equal(texts.hidden, stored.hidden);

    // Hidden at a station that shows all lines, on a line that is not running.
    assert.equal(filterTexts(mergeLines(SAMPLE, '', 'N8\tHermannstraße')).hidden, 'N8\tHermannstraße');
});

test('destinations of a line that is not chosen are not stored', () => {
    const lines = mergeLines(SAMPLE, '', 'U8\tWittenau');
    lines.find(l => l.line === 'U8').on = false;
    assert.equal(filterTexts(lines).hidden, '');
});

test('the summary names lines and counts what is left out', () => {
    assert.equal(stationLines({ lines: '', hidden: '' }), '');
    assert.match(stationLines({ lines: 'U2\tsubway\nM4\ttram', hidden: '' }), />Nur U2, M4</);
    assert.match(stationLines({ lines: '', hidden: 'U2\tPankow' }), />Alle Linien, ohne 1 Ziel</);
});
