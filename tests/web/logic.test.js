'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const { loadGlobals } = require('./load');

const { MotisApi, TransitApi, AppConfig } =
    loadGlobals(['js/motis.js', 'js/api.js', 'js/config.js'], ['MotisApi', 'TransitApi', 'AppConfig']);

test('station IDs are told apart by source kind', () => {
    assert.equal(MotisApi.isMotisId('900100003'), false);
    assert.equal(MotisApi.isMotisId('de-DELFI_de:11000:900100003'), true);
    assert.equal(MotisApi.isMotisId(''), false);
});

test('the default source treats a bare numeric ID as foreign', () => {
    assert.equal(TransitApi.getCapabilities().dialect, 'motis');
    assert.equal(TransitApi.isNativeStationId('900100003'), false);
    TransitApi.setProvider('v6.bvg.transport.rest');
    assert.equal(TransitApi.isNativeStationId('900100003'), true);
    TransitApi.setProvider(TransitApi.DEFAULT_PROVIDER);
});

test('an unknown provider is ignored rather than selected', () => {
    const before = TransitApi.getProvider();
    TransitApi.setProvider('evil.example');
    assert.equal(TransitApi.getProvider(), before);
});

test('polyline decoding honours the precision', () => {
    // Google's reference example, precision 5.
    const points = MotisApi.decodePolyline('_p~iF~ps|U_ulLnnqC_mqNvxq`@');
    assert.deepEqual(JSON.parse(JSON.stringify(points)), [[38.5, -120.2], [40.7, -120.95], [43.252, -126.453]]);
    const fine = MotisApi.decodePolyline('_p~iF~ps|U', 6);
    assert.ok(Math.abs(fine[0][0] - 3.85) < 1e-9);
    assert.deepEqual(JSON.parse(JSON.stringify(MotisApi.decodePolyline(''))), []);
});

test('station shorthand: id, id|name, id|name:walk', () => {
    const plain = (value) => JSON.parse(JSON.stringify(value));
    assert.deepEqual(plain(AppConfig.parseStation('900100003')), { id: '900100003', name: '', walkTime: 0 });
    assert.deepEqual(plain(AppConfig.parseStation('900100003|S+U Alexanderplatz:5')),
        { id: '900100003', name: 'S+U Alexanderplatz', walkTime: 5 });
    assert.deepEqual(plain(AppConfig.parseStation({ id: 42, name: 'X', walkTime: 99 })),
        { id: '42', name: 'X', walkTime: 30 });
    assert.equal(AppConfig.parseStation('   '), null);
    assert.equal(AppConfig.parseStation(null), null);
});

test('URL configuration is validated and clamped', () => {
    const plain = (value) => JSON.parse(JSON.stringify(value));
    const { settings, persist } = AppConfig.readUrl(
        '?stop=1:4&stop=2&stop=1&view=led&kiosk=1&count=999&refresh=1&theme=nope&provider=evil.example');
    assert.equal(persist, false);
    assert.deepEqual(plain(settings.stations), [
        { id: '1', name: '', walkTime: 4 }, { id: '2', name: '', walkTime: 0 }]);   // duplicate dropped
    assert.equal(settings.viewMode, 'led');
    assert.equal(settings.kioskMode, true);
    assert.equal(settings.departureCount, 15);
    assert.equal(settings.refreshInterval, 10);
    assert.equal('theme' in settings, false);
    assert.equal('apiProvider' in settings, false);   // unknown host never reaches the app
});

test('the tile server cannot be set from a URL', () => {
    const { settings } = AppConfig.readUrl('?mapTileUrl=https://evil.example/{z}/{x}/{y}.png');
    assert.equal('mapTileUrl' in settings, false);
    assert.equal(AppConfig.normalize({ mapTileUrl: 'https://tiles.example/{z}/{x}/{y}.png' }).mapTileUrl,
        'https://tiles.example/{z}/{x}/{y}.png');
});
