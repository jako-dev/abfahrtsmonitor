'use strict';
// Guards the couplings the phone and tablet layout rests on. Each of them is
// two files (or two places in one) that have to agree, and nothing but a
// wrong-looking page on some device says so when they stop.
const test = require('node:test');
const assert = require('node:assert/strict');
const { read } = require('./load');

const html = read('index.html');
const styles = read('css/styles.css');

test('compact mode is switched by the media attribute embed.js rewrites', () => {
    const link = html.match(/<link[^>]+href="css\/compact\.css"[^>]*>/);
    assert.ok(link, 'index.html does not load css/compact.css');
    assert.match(link[0], /\bid="compact-css"/, 'the compact stylesheet lost the id js/embed.js looks for');
    assert.match(link[0], /\bmedia="[^"]*max-width: 620px[^"]*"/, 'a phone-width page must always be compact');
    // The link carries the condition for a frame, and embed.js narrows it for a
    // page of its own. The other way round the sheet would not hold back the
    // first paint of a wide, short card, which then flashes the full layout.
    assert.match(link[0], /\bmedia="\(max-width: 620px\), \(max-height: 760px\)"/, 'the link must carry the condition for a frame');
    const embed = read('js/embed.js');
    assert.match(embed, /getElementById\('compact-css'\)/);
    const own = embed.match(/window\.self === window\.top\) \{[^}]*link\.media = '([^']+)'/);
    assert.ok(own, 'embed.js no longer sets the condition for a page of its own');
    assert.match(own[1], /max-width: 620px/, 'a phone-width page must always be compact');
    assert.match(own[1], /\(max-height: 760px\) and \(max-width: 1023px\)/, 'an iPad in landscape lost the full layout');

    // It has to run before the first paint: not deferred, and after the link.
    const script = html.match(/<script[^>]+src="js\/embed\.js"[^>]*>/);
    assert.ok(script, 'index.html does not load js/embed.js');
    assert.doesNotMatch(script[0], /\b(defer|async)\b/, 'embed.js must block: deferred, the full layout flashes first');
    assert.ok(html.indexOf(script[0]) > html.indexOf(link[0]), 'embed.js runs before the stylesheet link exists');
});

test('the page reaches under notch and home indicator, and pads itself back in', () => {
    const viewport = html.match(/<meta name="viewport" content="([^"]+)"/);
    assert.ok(viewport, 'no viewport meta tag');
    assert.match(viewport[1], /viewport-fit=cover/);
    // Without the padding, viewport-fit=cover puts the header under the notch.
    for (const side of ['top', 'right', 'bottom', 'left']) {
        assert.ok(styles.includes(`env(safe-area-inset-${side}`), `styles.css does not use the ${side} inset`);
    }
    assert.match(styles, /\.display \{[^}]*padding: var\(--safe-top\)/, '.display no longer pads for the device edges');
});

test('the settings backdrop directly follows the panel', () => {
    // The stylesheet shows it with `.settings-panel.open + .settings-backdrop`.
    assert.match(styles, /\.settings-panel\.open \+ \.settings-backdrop/);
    const at = html.indexOf('<div class="settings-backdrop"');
    assert.ok(at > 0, 'index.html has no settings backdrop');
    const before = html.slice(html.indexOf('<div id="settings-panel"'), at).replace(/<!--[\s\S]*?-->/g, '');
    const opened = (before.match(/<div\b/g) || []).length;
    const closed = (before.match(/<\/div>/g) || []).length;
    assert.equal(opened, closed, 'something sits between the settings panel and its backdrop');
});

test('text fields are 16px where the pointer is a finger', () => {
    // Below 16px iOS zooms the page in when a field takes the focus.
    const touch = styles.slice(styles.indexOf('@media (pointer: coarse)'));
    assert.match(touch, /input\[type="text"\],[\s\S]*?font-size: max\(16px, 1rem\)/);
});

test('the stylesheets close every block they open', () => {
    // One brace too many at the top level and the browser reads the rule
    // after it as part of a broken one: a whole @media block goes missing,
    // without an error anywhere and without any page looking wrong at once.
    for (const file of ['css/styles.css', 'css/compact.css']) {
        const css = read(file).replace(/\/\*[\s\S]*?\*\//g, '').replace(/"[^"\n]*"|'[^'\n]*'/g, '""');
        let depth = 0;
        let line = 1;
        for (const ch of css) {
            if (ch === '\n') line++;
            else if (ch === '{') depth++;
            else if (ch === '}') depth--;
            assert.ok(depth >= 0, `${file}: a "}" closes nothing (near line ${line}, comments not counted)`);
        }
        assert.equal(depth, 0, `${file}: ${depth} block(s) left open`);
    }
});

test('kiosk controls hidden on a touch screen stay in the tab order', () => {
    // Where there is no hover the hidden controls give up their place. Done
    // with display: none, a keyboard could not reach them any more.
    const rule = styles.match(/body\.kiosk-mode:not\(\.kiosk-reveal\) \.display-header:not\(:has\(:focus-visible\)\) \.view-switch \{([^}]*)\}/);
    assert.ok(rule, 'the rule that takes the hidden kiosk controls out of the layout is gone');
    assert.match(rule[1], /position: absolute/);
    assert.doesNotMatch(rule[1], /display:\s*none/);

    // The stylesheet and app.js have to mean the same devices: there a mouse
    // move is what brings the controls back.
    const query = '(hover: none), (pointer: coarse)';
    assert.ok(styles.includes(`@media ${query} {`), 'styles.css no longer hides the kiosk controls for touch-first devices');
    assert.ok(read('js/app.js').includes(`matchMedia('${query}')`), 'app.js asks a different question than styles.css');
});
