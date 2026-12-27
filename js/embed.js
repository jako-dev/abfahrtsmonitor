/**
 * Runs before the first paint (it is the one script that is not deferred) and
 * answers a single question: is this page the whole window, or a card inside
 * someone else's page?
 *
 * Inside a frame — a Home Assistant dashboard card, typically — the app is a
 * short box at any width, and "short" alone has to switch on compact mode. As
 * a page of its own, short is not enough: an iPad in landscape is short too,
 * and that is the display the full layout was made for. css/compact.css says
 * which sizes are meant in each case.
 *
 * The <link> in index.html carries the frame's condition and this script
 * narrows it for a page of its own, not the other way round: a stylesheet
 * whose media does not match when the parser reaches it does not hold back
 * the first paint, and a card would show the full layout until it arrived.
 */
(function () {
    'use strict';

    if (window.self === window.top) {
        var link = document.getElementById('compact-css');
        if (link) link.media = '(max-width: 620px), (max-height: 600px), (max-height: 760px) and (max-width: 1023px)';
        return;
    }

    // css/styles.css reads this: a card must not keep the host page from
    // scrolling.
    document.documentElement.setAttribute('data-embedded', '');
})();
