/**
 * Service Worker — caches the app shell (HTML/CSS/JS/icons) for offline
 * startup and install-as-app support. Departure data is never cached: it
 * always goes to the network, so the board never shows stale data as if
 * it were live.
 */
'use strict';

// Stamped with the commit by the deploy workflow (.github/workflows/pages.yml),
// so every deployment gets its own cache and no client is left serving a mix
// of old and new files. Nobody has to remember to bump it. The literal below
// is only what an unstamped copy (local development, a plain file copy) uses;
// the fetch handler revalidates in the background, so those still update.
const CACHE_VERSION = '0fed63a91ae1';
const CACHE_NAME = `abfahrtsmonitor-shell-${CACHE_VERSION}`;

// Everything index.html loads before the board can render. If one of these is
// missing from the cache the app does not start offline — tests/web checks
// this list against the <script> and <link> tags in index.html.
const SHELL_FILES = [
    './',
    './index.html',
    './manifest.json',
    './css/styles.css',
    './css/compact.css',
    './js/embed.js',
    './js/motis.js',
    './js/api.js',
    './js/config.js',
    './js/led-renderer.js',
    './js/map.js',
    './js/journey.js',
    './js/geocode.js',
    './js/app.js',
    './icons/icon-192.png',
    './icons/icon-512.png'
];

// Deployment config. Optional by design — a deployment without it just has no
// preset stations — so it is cached separately: addAll() rejects the whole
// batch on a single 404 and would leave the app with no offline shell at all.
// Leaflet is vendored but only loaded when the map view opens, so it is
// precached alongside config.json rather than in the critical shell batch —
// a deployment that drops the vendor directory still gets a working board.
const OPTIONAL_FILES = [
    './config.json',
    './vendor/leaflet/leaflet.js',
    './vendor/leaflet/leaflet.css'
];

// `cache: 'reload'` bypasses the browser's HTTP cache. Without it a new
// service worker can fill its fresh cache with the very files it was meant
// to replace.
const fresh = (file) => new Request(file, { cache: 'reload' });

self.addEventListener('install', (event) => {
    event.waitUntil(
        caches.open(CACHE_NAME)
            .then((cache) => cache.addAll(SHELL_FILES.map(fresh)).then(() => Promise.all(
                OPTIONAL_FILES.map((file) => cache.add(fresh(file)).catch(() => {}))
            )))
            .then(() => self.skipWaiting())
    );
});

self.addEventListener('activate', (event) => {
    event.waitUntil(
        caches.keys()
            .then((names) => Promise.all(
                names.filter((name) => name !== CACHE_NAME)
                     .map((name) => caches.delete(name))
            ))
            .then(() => self.clients.claim())
    );
});

/** Store a good response; never an error page or an opaque one. */
function remember(request, response) {
    if (!response || !response.ok || response.type !== 'basic') return;
    const copy = response.clone();
    caches.open(CACHE_NAME).then((cache) => cache.put(request, copy)).catch(() => {});
}

self.addEventListener('fetch', (event) => {
    const request = event.request;
    if (request.method !== 'GET') return;

    const url = new URL(request.url);

    // Only ever handle same-origin app-shell requests. Departure/search API
    // calls go to other hosts and must always hit the network — caching them
    // would let the board silently show old departures as if they were current.
    if (url.origin !== self.location.origin) return;

    // Network-first for the HTML document and for config.json, so a deployed
    // update — a new page, or a changed set of preset stations — is picked up
    // on the next load instead of waiting for a cache eviction. Both fall back
    // to the cached copy when offline.
    const isDocument = request.mode === 'navigate' || url.pathname.endsWith('/index.html');
    const isConfig = url.pathname.endsWith('/config.json');
    if (isDocument || isConfig) {
        const fallback = isConfig ? './config.json' : './index.html';
        event.respondWith(
            fetch(request)
                .then((response) => {
                    remember(request, response);
                    return response;
                })
                .catch(() => caches.match(request).then((hit) => hit || caches.match(fallback)))
        );
        return;
    }

    // Stale-while-revalidate for static assets (CSS/JS/icons): answer from the
    // cache at once, and refresh the cached copy in the background. On a
    // stamped deployment the cache is already exactly this version and the
    // refresh changes nothing; on an unstamped one it is what makes an edited
    // file arrive at all, one load later.
    event.respondWith(
        caches.match(request).then((cached) => {
            const network = fetch(request)
                .then((response) => {
                    remember(request, response);
                    return response;
                });
            if (cached) {
                event.waitUntil(network.catch(() => {}));
                return cached;
            }
            return network;
        })
    );
});
