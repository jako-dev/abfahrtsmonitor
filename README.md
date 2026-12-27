# Abfahrtsmonitor

A real-time departure board for German public transport. It comes in two parts
that can be used independently:

| | What it is | Coverage |
|---|---|---|
| **Web app** | A static site with departure boards, a journey planner and a live map. Runs in any browser, installable, no backend. | Any stop in Germany and neighbouring countries (via Transitous), or DB, BVG and VBB |
| **ESP32 firmware** | Drives a 128×32 HUB75 LED matrix as a physical departure display, configured from a built-in web page. | Berlin and Brandenburg (BVG or VBB) out of the box; any stop Transitous knows, across Europe, when that source is selected |

**[Open the live demo →](https://jako-dev.github.io/abfahrtsmonitor/)**

![License](https://img.shields.io/badge/license-MIT-blue)

![Departure board for S+U Alexanderplatz](docs/images/board.png)

| LED panel emulation | Live map |
|---|---|
| ![The LED view, emulating the 128×32 matrix](docs/images/led.png) | ![Map with live vehicles](docs/images/map.jpg) |

On a phone: the board, the journey planner and the settings.

![The web app on a phone: departure board, journey planner and settings](docs/images/phone.png)

The user interface is in German. Inspired by
[T-Skylt](https://shop.t-skylt.se/products/t-skylt-x-silver-metallic).

## Contents

- [Web app](#web-app)
  - [Features](#features)
  - [Quick start](#quick-start)
  - [Preconfigured stations](#preconfigured-stations)
  - [Finding places](#finding-places)
  - [Favourites](#favourites)
  - [Showing a line on the map](#showing-a-line-on-the-map)
  - [Starting journeys from your front door](#starting-journeys-from-your-front-door)
  - [Embedding in Home Assistant](#embedding-in-home-assistant)
  - [Data sources](#data-sources)
  - [When a data source is down](#when-a-data-source-is-down)
  - [Deploying](#deploying)
- [ESP32 hardware display](#esp32-hardware-display)
  - [What it does](#what-it-does)
  - [Display designs](#display-designs)
  - [Components](#components)
  - [Wiring](#wiring)
  - [Flashing](#flashing)
  - [First-time setup](#first-time-setup)
  - [Settings](#settings)
  - [Lines and destinations](#lines-and-destinations)
  - [Buttons](#buttons)
  - [Controlling the display from Home Assistant](#controlling-the-display-from-home-assistant)
  - [Firmware updates](#firmware-updates)
- [Project structure](#project-structure)
- [Troubleshooting](#troubleshooting)
- [Security](#security)
- [Known limitations](#known-limitations)
- [License](#license)

---

## Web app

### Features

**Departure board**

- Real-time departures for any stop the selected data source knows
- Several stations, shown as tabs, or two side by side in the split view
- Walk time per station: departures you cannot reach in time are hidden, and
  the lookahead window and result count are widened so the board stays full
- Filters for S-Bahn, U-Bahn, tram, bus, ferry, IC/ICE and regional trains
- Delays in red, on-time departures in green, cancellations struck through
- Disruption banners when the data source reports service alerts
- Auto-refresh every 10–120 seconds; refreshing pauses while the tab is hidden

**Journey planner**

- From a saved station *or a street address* to anywhere in the network,
  including places that are not stops: "Markthalle 9" works as a destination,
  and the walks at both ends are planned as real legs
- Up to eight favourite destinations

**Map**

- The route of any departure, the legs of any connection, or a whole line by
  name (`M10`, `U5`, `S41`)
- Live vehicles, refreshed every 30 seconds (not available on the DB source)
- Falls back to a self-contained schematic when map tiles cannot be reached

**Display and setup**

- Five views one click apart in the header: board, split, journey, map and an
  LED view that emulates the 128×32 matrix of the hardware display
- Two themes, *Dunkel* and *Modern*
- Fits the screen it is on. On a phone the views are a full-width bar, every
  control is finger-sized, the settings open full screen and long destinations
  wrap instead of being cut off. A tablet gets the full board with clock and
  kiosk button, in portrait and in landscape. Notch and home indicator are
  left free
- Kiosk mode for wall-mounted tablets: hides header and footer. Leave it with
  a double-click, a double tap or Escape; on a touch screen a single tap brings
  the controls back for a few seconds
- Four data sources: Transitous (nationwide, the default), DB, BVG or VBB
- Installable as a standalone app; a service worker caches the app shell.
  Departure data is never cached and always needs a connection
- Settings are kept in the browser's localStorage. There are no accounts and
  there is no server-side state
- Stations can be preset per deployment (`config.json`) or per link (URL
  parameters), so a client that has never been set up still shows a full board

### Quick start

Open the [live version](https://jako-dev.github.io/abfahrtsmonitor/), click
the gear icon and add a station.

To run it locally you only need a static file server. There is no build step
and nothing to install:

```bash
git clone https://github.com/jako-dev/abfahrtsmonitor.git
cd abfahrtsmonitor
python3 -m http.server 8080
# Open http://localhost:8080
```

Opening `index.html` straight from disk does not work, because the app fetches
`config.json` and registers a service worker.

### Preconfigured stations

By default the app is empty until the visitor adds a station, and everything is
kept in that browser's localStorage. That does not work for a display you just
want to *point at* — a wall tablet, a fresh browser profile, or a Home Assistant
dashboard card, where nobody is going to open the settings panel first.

Two config sources fix that. Both are optional and neither replaces the settings
panel; they only decide what a client sees **before** it has settings of its own.

Settings are layered in a fixed order, each overriding the one before it:

```
built-in defaults  →  config.json  →  localStorage  →  config.json (if "lock")  →  URL parameters
```

### `config.json` — deployment defaults

Edit `config.json` next to `index.html` in your deployment (or fork). Any client
that has **not** configured its own stations starts with what is listed here:

```json
{
  "lock": false,
  "stations": [
    { "id": "900100003", "name": "S+U Alexanderplatz", "walkTime": 4 },
    { "id": "900120005" }
  ],
  "apiProvider": "v6.bvg.transport.rest",
  "departureCount": 9,
  "refreshInterval": 45,
  "theme": "modern",
  "viewMode": "single",
  "kioskMode": false,
  "filters": { "bus": false, "ferry": false }
}
```

| Key | Description |
|-----|-------------|
| `stations` | Default stations. `name` and `walkTime` are optional — a missing name is looked up from the API on first load |
| `lock` | `true` makes this file win over the client's own saved settings — for dedicated wall displays that must always show the same stations |
| `apiProvider` | `v6.bvg.transport.rest`, `v6.vbb.transport.rest`, `v6.db.transport.rest` or `api.transitous.org` |
| `departureCount` | 1–15 |
| `refreshInterval` | 10–120 seconds |
| `theme` | `dark` or `modern` |
| `viewMode` | `single`, `split`, `journey`, `map` or `led` |
| `kioskMode` | `true` hides header and footer |
| `ledScrollEnabled` / `ledScrollSpeed` | LED view scrolling (1500–8000 ms) |
| `filters` | Either explicit flags (`{"bus": false}`) or a whitelist (`["subway","tram"]`, everything else off) |
| `activeStationId`, `splitLeftId`, `splitRightId`, `homeStationId` | Which station each view starts on |
| `mapLive` | Poll live vehicle positions in the map view (default `true`) |
| `useGeocoder` | `false` switches off the OpenStreetMap place lookup (see [Finding places](#finding-places)) |
| `destination` | Journey destination the planner starts with, `"<id>"` or `"<id>\|<name>"` |
| `homeAddress` | Journey origin as an address — `{"latitude": …, "longitude": …, "address": "…"}` or the string form `"lat,lng\|Label"` |
| `mapTileUrl`, `mapAttribution` | Point the map at a different tile server. Deployment-only — deliberately not accepted from the URL, where a link could otherwise repoint the map at any host |

Every key is optional, and unknown or malformed values are ignored rather than
applied — a typo falls back to the previous layer instead of breaking the board.
A missing `config.json` is a supported state too; the app simply has no presets.

> `config.json` is fetched with revalidation and served network-first by the
> service worker, so an edit takes effect on the next load — no cache bust needed.

### URL parameters — per-embed config

The same settings can be passed in the query string. These win over everything
else, and — unless you add `persist=1` — they are **not** written to
localStorage, so embedding the board somewhere never overwrites the settings
that browser already has.

```
https://jako-dev.github.io/abfahrtsmonitor/?stop=900100003:4&stop=900120005&view=split&kiosk=1
```

| Parameter | Alias | Example |
|-----------|-------|---------|
| `stop` (repeatable) | — | `stop=900100003`, `stop=900100003\|S%2BU%20Alexanderplatz:4` |
| `stops` | — | `stops=900100003,900120005` (comma-separated) |
| `view` | — | `view=single` / `split` / `journey` / `map` / `led` |
| `kiosk` | — | `kiosk=1` |
| `theme` | — | `theme=modern` |
| `count` | `departures` | `count=9` |
| `refresh` | `interval` | `refresh=45` |
| `provider` | `source` | `provider=v6.db.transport.rest` |
| `filter` | `filters` | `filter=subway,tram` (everything else off) |
| `scroll` / `scrollSpeed` | — | `scroll=0`, `scrollSpeed=5000` |
| `left` / `right` | — | Station IDs for the split panes |
| `active` | — | Station ID the single view starts on |
| `home` | — | Station ID the journey planner departs from |
| `address` | — | Journey origin as an address: `lat,lng` or `lat,lng\|Label` |
| `to` | `destination` | Journey destination, `<id>` or `<id>\|<name>` |
| `live` | — | `live=0` turns off live vehicles on the map |
| `geocoder` | — | `geocoder=0` switches off the OpenStreetMap place lookup |
| `persist` | — | `persist=1` saves the URL config to localStorage |

A stop is `<id>`, `<id>:<walkMinutes>`, `<id>|<name>` or `<id>|<name>:<walkMinutes>`.
The name is optional — with the ID alone the app resolves the real station name
from the API in the background. The numeric IDs in these examples are BVG/VBB IDs, which you can look up at
`https://v6.bvg.transport.rest/locations?query=Alexanderplatz&stops=true`.
Transitous uses different IDs; a station given with an ID from another source
is re-resolved by its name at startup, so pass the name along when you can
(see [Station IDs are not portable](docs/data-sources.md#station-ids-are-not-portable)).

> URL-encode the name: `+` means a space in a query string, so `S+U Alexanderplatz`
> has to be written `S%2BU%20Alexanderplatz`.

### Finding places

The destination search covers stops, addresses and points of interest. On the
transport.rest sources the operator's own POI index is thin outside well-known landmarks — *Brandenburger
Tor* resolves, a particular market hall usually does not — so when it returns no
actual place, the query falls back to [Photon](https://photon.komoot.io), an
OpenStreetMap geocoder. No API key and no registration.

Photon rather than Nominatim deliberately: Nominatim's usage policy forbids
autocomplete-style querying, which is exactly what a search field does.

The fallback is a third-party request, so it is deliberately narrow: it only
fires when the transport index found no place (never on every keystroke), it is
throttled to one request a second, and it can be switched off under
**Einstellungen → Ortssuche**. What gets sent is the text typed into the
destination field. While Transitous is selected the fallback is not used at
all, because its own index already covers addresses and places.

### Favourites

The star next to the destination saves it; saved destinations appear as chips
under the search and are kept in localStorage. Eight at most — a list you have
to scroll is no faster than typing the name.

### Showing a line on the map

Type a line name into the map toolbar, for example `M10`, `U5` or `S41`, and
pick a result. Its route and stops are drawn.

How far the search reaches depends on the data source:

| Source | Line search |
|--------|-------------|
| BVG, VBB | Searches the whole network, so a line is found wherever the map is looking. Only lines that are currently running are found |
| Transitous | Searches the routes around what is on screen. A line on the other side of the country is not found until you pan there. Lines that are not running right now are still found |
| DB | Not available; the search field is hidden |

### Starting journeys from your front door

Set **Zuhause (Adresse)** in the settings panel and type your address — it is
resolved through the selected data source and stored in that
browser's localStorage. The planner then offers it as an origin and every
connection begins with the walk to the departure stop, and a home marker shows
on the map so you can see where you are relative to whatever is drawn.

For a kiosk or an embedded view, pass it in the URL instead:

```
?address=52.52151,13.41127|Alexanderplatz&to=900120025&view=journey
```

> Deliberately not part of the shipped `config.json`: this repo and its Pages
> deployment are public, and a home address committed there is a home address
> published. Keep it in localStorage or in a URL you don't share.

### Embedding in Home Assistant

Because the config travels in the URL, no per-client setup is needed — add a
**Webpage card** (or an `iframe` panel) pointing at the board:

```yaml
type: iframe
url: >-
  https://jako-dev.github.io/abfahrtsmonitor/?stop=900100003:4&stop=900120005&view=split&kiosk=1&theme=modern&refresh=60
aspect_ratio: 50%
```

`kiosk=1` drops the header and footer so only the departure board is left, and
each card can carry its own stations — the same Home Assistant instance can show
different stops on different dashboards without any of them interfering.

Inside a card the app switches to its compact layout by itself: one header
row, tighter rows, no clock and no footer. That happens whenever the card is
shorter than 761 px or narrower than 621 px, so a card on a phone dashboard and
a card on a wall tablet both show as many departures as fit. Opened as a page
of its own, the same layout is used on phones only (`css/compact.css` lists the
exact sizes).

### Data sources

| Source | Coverage | Live vehicles | Line search |
|--------|----------|---------------|-------------|
| `api.transitous.org` **(default)** | Germany and neighbours | yes | yes, around the map view |
| `v6.db.transport.rest` | Germany (DB) | no | no |
| `v6.bvg.transport.rest` | Berlin (BVG) | yes | yes, whole network |
| `v6.vbb.transport.rest` | Berlin + Brandenburg (VBB) | yes | yes, whole network |

None of them needs an API key or a registration. Departure boards, journey
planning, station search and route shapes work on all four; controls a source
cannot serve are hidden rather than left to fail.

All four are **free, community-run services without a service-level
guarantee**, and each has conditions of use:

- [Transitous](https://transitous.org/api/) asks for attribution, restrained
  polling and contact information on the site that uses it. The app shows the
  attribution link and polls live vehicles no faster than every 30 seconds.
  **Contact information is up to you:** if you deploy this with Transitous
  enabled, add a way to reach you to your deployment, and get in touch with
  the Transitous project before running many displays. Transitous is for
  open-source, **non-commercial** projects only. What this means for the
  hardware display is under
  [Data sources of the display](#data-sources-of-the-display).
- [transport.rest](https://transport.rest/) (BVG, VBB, DB) is a hobby-run
  service with a rate limit of 100 requests per minute; the app spaces its
  requests to stay under it.
- Map tiles come from OpenStreetMap, whose
  [tile usage policy](https://operations.osmfoundation.org/policies/tiles/)
  is fine for a personal dashboard and not for anything high-traffic. Point
  `mapTileUrl` in `config.json` at your own tile server if you need more.
- The optional place lookup uses [Photon](https://photon.komoot.io), throttled
  to one request per second.

How the sources differ under the hood, why station IDs are not portable
between them, how the line search and the live map work, and where the line
colours come from is written up in
**[docs/data-sources.md](docs/data-sources.md)**.

### When a data source is down

These services do fall over. `transport.rest` in particular usually stops
sending CORS headers with its error pages, so the browser reports a CORS
failure and an opaque `TypeError` rather than the actual status. That looks
like a bug in this app and is not.

The app handles it: requests are retried once, the board keeps showing the
last departures it loaded (dimmed, with the time they were fetched) instead of
blanking, and it offers to switch to another source. The sources are hosted
separately, so one being down rarely means the next one is.

### Deploying

The web app is published by the **Deploy Web App** workflow
(`.github/workflows/pages.yml`) to a `gh-pages` branch, which GitHub Pages
serves:

| Source | URL |
|--------|-----|
| `main` (on every push) | `https://jako-dev.github.io/abfahrtsmonitor/` |
| any branch (on demand) | `https://jako-dev.github.io/abfahrtsmonitor/preview/<branch>/` |

Both are live at the same time, so previewing a branch never takes the demo
down. `/preview/` lists whatever is currently published.

#### Publishing a branch without merging

Actions → **Deploy Web App** → *Run workflow* → pick the branch → *Run*.

The branch needs this workflow file on it to appear in that list; for a branch
that predates it, run the workflow from `main` and put the branch name in the
`ref` input instead.

Deleting a branch removes its preview automatically.

#### One-time setup

The workflow publishes to `gh-pages`, so Pages has to be pointed at it:

**Settings → Pages → Build and deployment → Source: Deploy from a branch →
Branch: `gh-pages` / `(root)`**

Until that switch is made, the workflow will push to `gh-pages` but the live
site will still be served from `main`. The `gh-pages` branch is created by the
first run — there is nothing to set up by hand.

#### What gets published

An allow-list, set as `SITE_PATHS` at the top of the workflow — the repo also
holds the ESP32 firmware, which has no business being served. Add new top-level
assets there when they appear.

Each deployment is a self-contained directory, so a preview's service worker is
scoped to its own subdirectory and cannot interfere with the live site.

To host it somewhere else, serve the files listed in `SITE_PATHS` from any
static web server over HTTPS (the service worker needs it).

---

## ESP32 hardware display

The `esp32/` directory holds firmware for a physical departure display built
from an ESP32 board and two HUB75 RGB LED matrix panels. Two boards are
supported: the Adafruit MatrixPortal S3, which plugs into the panel, and a
plain ESP32 DevKit wired by hand (see [Components](#components)). It is a
[PlatformIO](https://platformio.org/) project and independent of the web app:
the device fetches departures itself and serves its own configuration page.

![Rendering of the hardware display in its 3D-printed enclosure, with a tinted front sheet, standing on two feet](docs/images/enclosure.jpg)

*Rendering, not a photo: the 3D-printed enclosure with both panels, the
optional tinted front sheet, the firmware's pixel font and sample departures
in a single amber colour.* The printable enclosure (OpenSCAD source, STL and
3MF files, parts list) stands on two feet or hangs on the wall and has keys
for the buttons UP and DOWN. It lives in
[jako-dev/3d-prints](https://github.com/jako-dev/3d-prints/tree/main/modelle/abfahrtsmonitor-gehaeuse).

### What it does

- Shows the next departures on a **128×32 pixel** matrix (2× 64×32 panels):
  line, destination, minutes until departure. Two to four departures are
  visible, depending on the design; with scrolling switched on the display
  steps through all departures on the board (up to 30)
- **Thirteen designs** to choose from: one with the line badge in the line's
  colour, two in one LED colour like the displays on a Berlin platform, and
  ten modelled on the departure displays of other networks, from Rhine-Ruhr
  and Hamburg to München and London (see [Display designs](#display-designs))
- Up to **five stations**, merged into one list sorted by departure time, each
  with its own walk time and, if you like, only the **lines and destinations**
  you pick (see [Lines and destinations](#lines-and-destinations))
- Data from **BVG, VBB or Transitous**. BVG and VBB cover Berlin and
  Brandenburg and are asked every 30 seconds; Transitous covers stops across
  Europe and is asked every two minutes. Between two requests the display
  runs on its own clock: minutes count down and departed trains make room for
  the next ones, as far as the 30 departures it holds for all stations
  together reach (see [Data sources of the display](#data-sources-of-the-display))
- The same transport filters as the web app
- **Setup without a computer**: on first start the device opens its own WiFi
  network with a captive portal for entering WiFi credentials, and shows a
  **QR code** that joins it
- Configuration page in the local network at `http://abfahrtsmonitor.local`
  (mDNS) or the device's IP address
- Adjustable brightness and a **night mode** that dims the display or switches
  it and the polling off, between two full hours that can differ from one
  weekday to the next (German local time, fixed)
- **Buttons on the device**: display on and off, brightness (see
  [Buttons](#buttons))
- An empty display **says why**: no WiFi, no station, the source does not
  answer, or simply no departures
- **Keeps the last good data**: a failed poll leaves the previous departures
  on screen. A blinking dot in the bottom right corner means no poll has
  succeeded for more than five minutes
- A **test picture** and a setting that turns the picture by 180°, for a
  freshly wired panel
- **Firmware updates over WiFi**, from a GitHub release or by uploading a
  `.bin` file (see [Firmware updates](#firmware-updates))
- Watchdog that reboots the device if it hangs for 60 seconds
- Factory reset from the configuration page or with the buttons on the board,
  held for five seconds (UP and DOWN together on the MatrixPortal S3, BOOT on
  the DevKit)
- Password protection for the configuration page, set up together with the
  WiFi; requests from other websites and under foreign host names are refused

### Display designs

The design is chosen on the configuration page (card *Design*) and applies at
once, without a restart. The page shows a **live preview**: the picture the
panel is showing right now, refreshed every 1.5 seconds.

| Design | Looks like | |
|--------|------------|---|
| `led_matrix` (default) | Colourful: line badge in the line's colour, destination in capitals, three rows. Minutes turn red for a delay of more than two minutes, `JETZT` is green, a cancelled trip shows a red `X` | ![LED matrix design](docs/images/display/led_matrix.png) |
| `bvg_platform` | A platform display in one colour: two rows, line and minutes twice as large, destination in upper and lower case on one or two lines | ![BVG platform design](docs/images/display/bvg_platform.png) |
| `bvg_compact` | The platform look with three rows of normal-sized text | ![BVG compact design](docs/images/display/bvg_compact.png) |

The two one-colour designs `bvg_platform` and `bvg_compact` take their LED
colour from a theme:

| Theme | Colour | |
|-------|--------|---|
| `bvg` (default) | BVG signal yellow | see above |
| `bvg_white` | White | ![White](docs/images/display/bvg_platform_white.png) |
| `amber` | Amber, the classic dot-matrix look | ![Amber](docs/images/display/bvg_platform_amber.png) |
| `red` | Red | ![Red](docs/images/display/bvg_platform_red.png) |
| `green` | Green | ![Green](docs/images/display/bvg_platform_green.png) |
| `custom` | Any colour from the colour picker; very dark colours are refused because the panel would look switched off | ![Custom colour](docs/images/display/bvg_compact_custom.png) |

In the one-colour designs a vehicle that is leaving shows `sofort`, a
cancelled trip `fällt aus`. Optionally the row of a vehicle that is leaving
**blinks**.

The designs `led_matrix` and `bvg_platform`, the themes `bvg`, `bvg_white` and
`amber` and the blinking are named as in the
[Home Assistant BVG display card](https://github.com/jako-dev/homeassistant-bvg-display),
so both can be set up to look alike. `bvg_compact`, the
[designs of other networks](#designs-of-other-networks) and the themes `red`,
`green` and `custom` exist on the device only. The card's `led_color` replaces
the colour of whatever theme is set; on the device the colour picker belongs
to the theme `custom`.

Destinations that do not fit are shortened and end in a dot. Every design
but `led_matrix` first drops a leading `S`, `U`, `S+U` or `U+S` from a
destination that does not fit; if that is not enough, `bvg_platform` puts it
on two lines. `db`, `sbahn_berlin` and `hochbahn` drop it as soon as the
destination does not fit in their large or bold letters.

#### Designs of other networks

Ten more designs follow the departure displays of other networks. Each was
drawn from photographs of the original: what stands where, how the minutes
are written, which colours it has. They have the colours of their original,
so the theme does not apply to them.

| Design | Modelled on | |
|--------|-------------|---|
| `vrr` | The amber displays of Rhine-Ruhr (Düsseldorf, Essen, Dortmund): four rows, `sofort` and `6 Min` with the units in one column | ![Rhine-Ruhr design](docs/images/display/vrr.png) |
| `bogestra` | Bochum and Gelsenkirchen: weekday, date and clock above a thin line, three rows with `in  3 Min` | ![Bochum design](docs/images/display/bogestra.png) |
| `schwebebahn` | The Wuppertal suspension railway, displays of 2026: two rows with `3 min`, a line down the panel and a big clock whose colon blinks | ![Wuppertal design](docs/images/display/schwebebahn.png) |
| `kvb` | Köln, the screens of 2021: three rows, white on dark blue and black in turn, the line in a light box. The row of a tram that is leaving is turned round, dark on light, with `Sofort` | ![Köln design](docs/images/display/kvb.png) |
| `mvg` | München U-Bahn: white on blue, `Min.` above a rule, two rows (the original has three) with the minutes as bare numbers (`0` for a train that is leaving), the line in a box of its München colour | ![München design](docs/images/display/mvg.png) |
| `hochbahn` | Hamburg U-Bahn, the red and green LED displays of 1996: one train with its destination in bold capitals and `in 5 Minuten` or `fährt sofort`; the train after it between the two green rules. A destination that the bold letters would cut is written in thin ones if they fit it whole | ![Hamburg design](docs/images/display/hochbahn.png) |
| `vgf` | Frankfurt U-Bahn: yellow capitals under `NÄCHSTE ABFAHRT ... MIN`, two rows, the minutes as bare numbers | ![Frankfurt design](docs/images/display/vgf.png) |
| `db` | Deutsche Bahn: white on blue and clock times instead of minutes. The next train with its destination in big letters; if it is late, the new time stands beside the planned one in a white box. The bottom line, in a paler white, is the train after it with the time it is now expected at | ![Deutsche Bahn design](docs/images/display/db.png) |
| `sbahn_berlin` | S-Bahn Berlin: white on blue, the next train with a big number of minutes and its line in a rounded box of the line's colour, the train after it small underneath | ![S-Bahn Berlin design](docs/images/display/sbahn_berlin.png) |
| `london` | London Underground: amber, three trains, each with its number in the order they come, `1 min` and `5 mins`, a bold clock underneath | ![London design](docs/images/display/london.png) |

What a 128×32 matrix or the departure data cannot give is left out or
replaced:

- The originals name stops on the way, the length of a train or its
  platform. The departure data has none of these. Where Hamburg's display
  lists the stops on the way, this design shows the train after the first.
- London's clock counts seconds on the original. Here it shows hours and
  minutes: the picture stands still for a second or two whenever the device
  asks for new departures.
- A vehicle that is leaving is written as on the original where a photograph
  shows it: `sofort` (`vrr`), `Sofort` (`kvb`), `fährt sofort` (`hochbahn`),
  or no time at all (`sbahn_berlin`, `london`). No photograph shows it for
  `bogestra`, `schwebebahn`, `mvg` and `vgf`: the first two write `sofort`
  like their neighbours, the other two `0`, because their column holds bare
  numbers. `db` keeps showing the clock time. With blinking switched on the
  row blinks; in `hochbahn` only the words `fährt sofort` of the first train
  do.
- A cancelled trip shows `fällt aus`, in `london` `Cancelled`.
- `schwebebahn` and `london` show no line on the original, because only one
  line stops there. They leave the line out when every departure on the board
  is of the same line, and show it otherwise.
- With scrolling switched on, `london` numbers each train by its place among
  all departures, so the top row is not always number 1. In `hochbahn`, `db`
  and `sbahn_berlin` the train shown large is then the one at the top of the
  scrolling window, not always the next to leave.
- The date of `bogestra` has a four-digit year, as on the original, where
  that fits beside any clock time. Otherwise the year is written with two
  digits, and a long weekday is shortened (`Do, 31.12.26`).
- `vgf` writes everything in capitals, `hochbahn` only the destination of the first train; both write `SS` for `ß` there.
- Without the time from the internet the device fetches no departures, and
  every design shows `Warte auf die Uhrzeit...`, also those with a clock.
- The line colours of `mvg` are München's for U1 to U8, and every other line
  there has the colour of its kind of vehicle. Those of `sbahn_berlin` are
  Berlin's. Both write the line in white as their originals do, and in black
  only on a colour as light as the yellow of Berlin's U4.
- `mvg`, `db` and `sbahn_berlin` light every LED of the panel in a dim blue,
  and `kvb` has light boxes, blue rows and a whole light row while a tram is
  leaving. Estimated from the pictures, not measured, their LEDs take 0.8 to
  1.3 A at full brightness: about as much as `led_matrix` or a little more,
  and more than most designs on a dark panel. The reference power supply
  covers that with room to spare.
- Status texts ("Zurzeit keine Abfahrten") stand on a dark panel in the design's
  text colour.

The pictures above are drawn by the firmware's own code, compiled for the
computer: `python3 esp32/tools/preview/render.py` refreshes them, and with an
output directory as argument it renders more scenes (long names,
cancellations, status texts) to look at a layout change without flashing. It
needs a C++ compiler (`g++` or `clang++`) and the Python package Pillow.

### Components

| Component | Notes |
|-----------|-------|
| Controller board | One of the two boards below |
| HUB75 LED matrix 64×32 (×2) | P3 or P4 pitch, chained for 128×32 |
| 5 V power supply (≥ 4 A) | Each panel draws up to 2 A at full white |
| Jumper wires / IDC ribbon | HUB75 connection |

**Boards.** The firmware is built once per board, and each build only fits
its own board:

| Board | Build target | Panel connection | Buttons |
|-------|--------------|------------------|---------|
| [Adafruit MatrixPortal S3](https://www.adafruit.com/product/5778) (ESP32-S3, 8 MB flash) | `matrixportal-s3` | Plugs into the panel's HUB75 socket, or sits on a ribbon cable | UP, DOWN |
| ESP32 DevKit V1 (30-pin) or any other ESP32-WROOM-32 board | `esp32dev` | Jumper wires, see [Wiring](#wiring) | BOOT |

The build target is also the board's name in the update files
(`abfahrtsmonitor-matrixportal-s3.bin`, `abfahrtsmonitor-esp32dev.bin`). A
device refuses firmware built for the other board, uploaded or downloaded
(see [Firmware updates](#firmware-updates)).

**Panel driver chips.** Panels with FM6126A-type driver chips stay dark until
they are sent a wake-up sequence. Both builds send it on every start; panels
with other chips ignore it. On the DevKit build it is the `FM6126A` setting
in `esp32/src/panel_i2s_dma.cpp`; a panel that shows artefacts with it may
need another value there.

**Two panel libraries.** The DevKit build drives the panels with
[ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrcodetastic/ESP32-HUB75-MatrixPanel-DMA).
The MatrixPortal S3 build uses Adafruit's own
[Protomatter](https://github.com/adafruit/Adafruit_Protomatter) instead,
because the first library's README advises against it on this very board
when WiFi is needed (users report the WiFi connection dropping while the
panel runs). Protomatter is plainer: 32 brightness steps per colour instead
of 256 and no brightness setting of its own, so the firmware dims by
darkening the colours. The colours are matched to the other build as closely
as 32 steps allow; the further the display is dimmed the coarser they get:

- Below a brightness of 13 the display does not get any darker.
- At the lowest settings an orange comes out red (`london` below 14,
  `schwebebahn` below 18).
- Below a brightness of 63 two dark colours next to each other can become
  one. In `sbahn_berlin` and `mvg` the box of a blue line then has the
  colour of the blue around it: the U8 up to 62, the other blue lines up to
  about 30. Text is never affected.

To try the other library on a MatrixPortal S3 anyway:

```bash
PLATFORMIO_BUILD_FLAGS="-DPANEL_DRIVER=PANEL_DRIVER_I2S_DMA" pio run -e matrixportal-s3 --target upload
```

The MatrixPortal S3 build compiles, and its dimming and the board check of
the update path are unit tested, but **it has not run on a board yet**.

### Wiring

Both boards drive the same chain: the board feeds the **input** of the first
panel, a ribbon cable goes from that panel's output to the input of the
second. Seen from the front, the panel at the board is the **right** one. If
the display has to hang upside down, tick *Bild um 180° drehen* on the
configuration page. (`-DPANEL_ROTATE_180` in the `build_flags` of
`esp32/platformio.ini` makes that the default of a fresh device.)

**Adafruit MatrixPortal S3.** Plug the board into the HUB75 input of the
first panel, or connect the two with a 16-pin ribbon cable (as the printed
enclosure does). No signal wires are needed. Leave the address-E solder
jumper on the back alone; it is for panels with 64 rows.

Power for two panels has to come from the 5 V supply, not through the board:

```
5V PSU ─────┬──► Panel 1 (5V / GND)
            ├──► Panel 2 (5V / GND)
            └──► MatrixPortal S3: the two screw terminals (5V / GND)
```

The board's screw terminals are wired straight to its USB socket. Adafruit
therefore advises against feeding the board through them: with the power
supply on **and** a USB cable to a computer plugged in, the supply pushes
into the computer's USB port, which can damage it. So with this wiring:

> Connect the board's USB socket to a computer only while the power supply
> is unplugged. The USB port then powers the panels as well.

The alternative without that rule is to leave the terminals unconnected and
power the board from a USB charger. The pins and buttons of the board are in
[Adafruit's guide](https://learn.adafruit.com/adafruit-matrixportal-s3/pinouts).

**ESP32 DevKit.**

```
ESP32 Pin    HUB75 Signal    HUB75 Pin
─────────    ────────────    ─────────
GPIO 25  ──► R1              1
GPIO 26  ──► G1              2
GPIO 27  ──► B1              3
GND      ──► GND             4
GPIO 14  ──► R2              5
GPIO 12  ──► G2              6
GPIO 13  ──► B2              7
GND      ──► GND             8
GPIO 23  ──► A               9
GPIO 19  ──► B               10
GPIO  5  ──► C               11
GPIO 17  ──► D               12
GPIO 16  ──► CLK             13
GPIO  4  ──► LAT (STB)       14
GPIO 15  ──► OE              15
GND      ──► GND             16
```

```
5V PSU ─────┬──► Panel 1 (5V / GND)
            ├──► Panel 2 (5V / GND)
            └──► ESP32 VIN / GND
```

> Do not power panels from the ESP32's 5V pin.

The pins of both boards are in `esp32/src/board.h`.

### Flashing

With [PlatformIO](https://platformio.org/install/cli) installed, build and
upload for your board and watch the serial output:

```bash
cd esp32
pio run -e matrixportal-s3 --target upload   # or: -e esp32dev
pio device monitor --baud 115200
```

On the **MatrixPortal S3**, put the board into its bootloader for the first
upload: hold BOOT, press RESET, release BOOT. When the upload has finished,
press RESET to start the firmware. Later uploads often work without the
buttons; if the upload cannot find the board, use them again.
The upload replaces what the board shipped with (Adafruit's demo program and
its UF2 bootloader, the drive that appears after a double-click on RESET) with
the firmware and the standard ESP32 bootloader: only that one can go back to
the previous firmware after a failed update. Adafruit's guide has a
[factory reset image](https://learn.adafruit.com/adafruit-matrixportal-s3/factory-reset)
that restores the original state.
The serial port of this board is its own USB socket, so nothing the firmware
prints before the monitor is connected can be seen. The firmware therefore
repeats its first two lines, the firmware version and whether the panel
driver started, each time a monitor connects.

Every push that touches `esp32/` is also built by the **Build & Release
Firmware** workflow, which keeps the images of both boards
(`abfahrtsmonitor-<board>.bin`) as a build artifact.

### First-time setup

1. Power on. The device opens the WiFi network **"Abfahrtsmonitor"** (no
   password) and the panel shows a QR code, the network name and the IP
   address.
2. Point a phone's camera at the code, or connect by hand. The captive portal
   opens.
3. Enter your WiFi credentials and choose a **device password** (at least 8
   characters). The device restarts and joins your network.
4. Open `http://abfahrtsmonitor.local` or the device's IP address and sign in
   with user `admin` and the device password.
5. Search for stations and add them. The panel starts showing departures.
   Until there is a station it shows a QR code with the page's address.

If the device cannot join the saved network within 15 seconds of starting, it
falls back to the setup network. The panel then names the network it is
looking for in turn with the QR code.

### Settings

Everything below is changed on the configuration page and stored on the
device. No reflashing is needed. The page works on any screen: one column on a
phone, two on a tablet or a phone held sideways, three on a desktop.

| Setting | Options |
|---------|---------|
| Stations | Up to 5; search by name, walk time 0–30 min per station |
| Lines | Per station: all, or the lines and destinations you tick (see [below](#lines-and-destinations)) |
| Data source | BVG, VBB or Transitous. After a change the saved stations are looked up in the new source |
| Number of departures | 3, 6, 9, 12 or 15 per station. With a single station, the four rows of `vrr` need 6 or more |
| Scrolling | On/off (off by default, showing the next two to four depending on the design), step time 1.5–8 s |
| Design | One of thirteen, with live preview (see [Display designs](#display-designs)) |
| LED colour | For the designs `bvg_platform` and `bvg_compact`: BVG yellow, white, amber, red, green or a colour of your own |
| Blinking | Optional: the row of a vehicle that is leaving blinks |
| Brightness | 5–230 (capped so two panels stay below 5 A, see `MAX_BRIGHTNESS` in `config.h`). On the MatrixPortal S3 the steps are coarser, see [Components](#components) |
| Transport filters | Per type, same set as the web app |
| Night mode | Between two full hours: display and polling off, or display dimmed to a brightness of its own. The same hours every day, or a night per weekday |
| Display on/off | Switches the display and the polling off until it is switched on again. Switched on during the night it stays lit until the morning. Not stored: after a power cut the display is on |
| Picture | Turned by 180° for a display that hangs upside down; a test picture that names the two panels and lights every LED in red, green, blue and white |
| Security | Password for the configuration page (HTTP Basic Auth, user `admin`), chosen during setup |
| Firmware | Check for a release, install it, or upload the `.bin` for this board |
| Factory reset | Wipes all settings, including WiFi credentials |

### Lines and destinations

*Linien* next to a saved station lists what leaves there within the next
hour. At first *Alle Linien, auch neue* is ticked and the station shows
everything. Untick what the display should not show, or untick *Alle Linien*
to clear the list and pick a few lines out of many.

- **Lines are chosen, destinations are left out.** Once some lines are
  unticked, only the ticked ones appear. A destination appears unless it was
  unticked, so that a train that ends short of its usual terminus still shows
  up.
- A line that does not run at the moment is not on the list. Night lines are
  best picked at night. What was picked before stays on the list either way,
  and only *Alle Linien* brings lines nobody has ticked.
- Long-distance trains are listed by kind (`ICE`, `IC`), because the number
  behind it belongs to a single train. BVG and VBB give FlixTrain nothing but
  such a number: those trains are *Weitere Fernzüge*. Transitous has real
  line names for them.
- The station then asks for up to 100 departures of the next hour (60 from
  Transitous) and keeps the ones you picked. At a very busy stop a line that
  runs once an hour can still be missing.
- The [transport filters](#settings) apply on top, for all stations.
- After a change of source the choice is kept, but the new source may spell a
  line differently. The page reminds you to check.

### Buttons

| | MatrixPortal S3 | ESP32 DevKit |
|---|---|---|
| Display on or off | tap UP | tap BOOT |
| Next brightness (100, 65, 35, 17, 7 %) | tap DOWN | configuration page only |
| Factory reset | hold UP and DOWN for five seconds | hold BOOT for five seconds |

While the reset is held the display counts down; letting go cancels it. There
is no reset without that countdown: if the device is busy when the buttons go
down, it starts a little later and the five seconds get longer. In a dimmed
night, DOWN changes the brightness of the night, up to that of the day. While
the device waits for a departure service it answers a tap a second or two
later.

### Controlling the display from Home Assistant

The integration
[homeassistant-bvg-display](https://github.com/jako-dev/homeassistant-bvg-display)
(1.13.0 or newer) adds the display as a device: switch it on and off, dim it,
change the design and the LED colour, switch the night mode, and see the WiFi
signal. It talks to the display directly, with its address and the device
password. So a motion sensor can light the display, or leaving home can
switch it off.

The same goes for scripts, with the user `admin` and the device password:

```bash
curl -u admin:PASSWORD http://abfahrtsmonitor.local/api/settings          # everything there is to set
curl -u admin:PASSWORD -d display_on=0 http://abfahrtsmonitor.local/api/settings
curl -u admin:PASSWORD -d brightness=40 -d style=bvg_platform http://abfahrtsmonitor.local/api/settings
```

### Data sources of the display

| Source | Coverage | Asked every | Conditions |
|--------|----------|-------------|------------|
| BVG **(default)** | Berlin | 30 s | [transport.rest](https://transport.rest/), hobby-run, rate limited |
| VBB | Berlin + Brandenburg | 30 s | as above |
| Transitous | Europe, wherever a timetable feed exists | 2 min | [Usage policy](https://transitous.org/api/): open-source, non-commercial projects only |

**Real time depends on the feed, not on the display.** Transitous passes on
delays and cancellations where the operator publishes them. That differs by
region and can differ from the other sources: in a test on 25 December 2026,
Stuttgart, Munich, Zurich, Paris, Prague and Copenhagen came with real time,
while Berlin's S-Bahn and U-Bahn had it through BVG but not through
Transitous. For Berlin, BVG or VBB is the better choice.

**Stations belong to a source.** A station ID from BVG means nothing to
Transitous and vice versa. When the source is changed, the configuration page
looks every saved station up in the new source and carries it over; the
station's position, stored with it, confirms that the hit is the same place.
A station the new source does not have stays saved, is marked on the page and
is shown again once its own source is selected. *Stationen übertragen* repeats
the lookup. Stations saved by firmware older than this have no position and
are matched by name only.

**What using Transitous asks of you.** The firmware does its part: it sends
a `User-Agent` with the project name, version and this repository's address
with every request, the configuration page links the
[list of sources](https://transitous.org/sources/), and one station costs 720
requests a day. The rest is yours:

- The policy excludes commercial use and wants the source code of the client
  published under an open-source licence.
- It asks to be told about automated requests beforehand, in the project's
  Matrix channel. A display that polls around the clock is that. Each
  further station adds another 720 requests a day.
- If you build from a fork, change `GITHUB_OWNER`/`GITHUB_REPO` in
  `esp32/src/config.h` or set `TRANSIT_USER_AGENT`, so the contact address in
  the `User-Agent` is yours.

**Your own server.** Transitous runs [MOTIS](https://github.com/motis-project/motis),
and the firmware talks to any other MOTIS server the same way. A build can add
one as a fourth source through build flags, with no change to the code. Add
them to the `build_flags` of the `[firmware]` section in
`esp32/platformio.ini`, which both boards share:

```ini
build_flags =
    -DCORE_DEBUG_LEVEL=1
    '-D TRANSIT_CUSTOM_HOST="motis.example.org"'
    '-D TRANSIT_CUSTOM_PATH="/transit"'
    '-D TRANSIT_CUSTOM_LABEL="Mein Server"'
    '-D TRANSIT_CUSTOM_REFRESH_MS=30000'
    '-D TRANSIT_DEFAULT_HOST="motis.example.org"'
    '-D TRANSIT_USER_AGENT="MyDisplay/1.0 (+https://example.org)"'
```

Only `TRANSIT_CUSTOM_HOST` is required. `TRANSIT_CUSTOM_PATH` is for a server
whose API is not at the root of the host, `TRANSIT_CUSTOM_LABEL` is the name
on the configuration page, `TRANSIT_CUSTOM_REFRESH_MS` the polling interval
(30 s if left out), and `TRANSIT_DEFAULT_HOST` makes it the source a fresh
device starts with. The server has to be reachable over HTTPS with a
certificate from a public authority.

`TRANSIT_CUSTOM_CREDIT` and `TRANSIT_CUSTOM_CREDIT_URL` add an attribution
link to the page. The address is a build setting rather than a field on the
page on purpose: the device only contacts hosts its firmware names.

The requests and the parsing live in `esp32/lib/transit` and are unit tested
against recorded answers of the real services (`pio test -e native`).

### Firmware updates

**From a GitHub release.** On the configuration page, click *Nach Updates
suchen* and then *Update installieren*. The device reads the manifest for its
board (`abfahrtsmonitor-<board>.json`, for example
`abfahrtsmonitor-matrixportal-s3.json`) of the latest
[release](https://github.com/jako-dev/abfahrtsmonitor/releases) of this
repository, and installs `abfahrtsmonitor-<board>.bin` only if the release is
newer than what is running, the image is built for this board and it has the
size and SHA-256 checksum the manifest states. The page shows the progress
and, if something fails, the reason; the device then keeps the firmware it
had. The address updates come from is fixed in the firmware (`config.h`) and
cannot be set through the page.

**By upload.** Choose the `.bin` file for this board under *Manuell flashen*;
the card names the board and the file. Any version can be uploaded, older
ones included, as long as it is built for this board.

**One image per board.** Every image names the board it was built for, and a
device checks that name before it writes anything: an image for the other
board, and a file that is not this firmware at all, is refused with a message
on the page. That also holds for images built before boards were told apart,
which carry no name; a device running this firmware or newer does not take
them.

How releases are made: publishing a GitHub release triggers the build
workflow, which builds the firmware for every board, stamps it with the
release tag as its version (`v1.2.0` becomes `1.2.0`) and attaches each
board's image and manifest to the release. Signing, the manifest format and
the rollback are described in
[docs/firmware-updates.md](docs/firmware-updates.md).

Things to know before relying on it:

- **Locally built firmware reports version `1.0.0`**, whatever the source
  state, because the version is only stamped by the release build.
- **A release without a manifest cannot be installed over the air.** This is
  the case for `v0.1.0`, the only release at the time of writing, and for any
  release made before the manifest existed.
- **Signatures are prepared but switched off.** The firmware can require an
  ECDSA signature on every update, online or uploaded. That takes a key pair
  which this repository does not contain; until one is set up, updates are
  protected by HTTPS certificate verification and the checksum only. See
  [docs/firmware-updates.md](docs/firmware-updates.md).
- **The list of trusted certificate authorities is the one built into the
  ESP32 Arduino core** (Mozilla's list as of that core's release). It is
  updated by updating the core.
- **None of the update path has been tried on a device yet.** It builds, and
  the signature check was tried on a PC against signatures made with OpenSSL.
- **A new firmware runs on probation.** It is kept once it has joined the WiFi
  and received the time. If it has not managed that within three minutes, or
  crashes before, the device goes back to the previous firmware by itself. So
  an update installed while the router is down is undone. A firmware uploaded
  through the setup network on a device without saved WiFi is kept as soon as
  it runs. This has been built and reviewed but not yet tried on a device.

---

## Project structure

```
abfahrtsmonitor/
├── index.html              # Web app entry
├── config.json             # Optional deployment defaults (preset stations)
├── manifest.json           # Web app manifest (install as app)
├── service-worker.js       # App-shell cache (never caches live data)
├── icons/                  # App icons (192/512/apple-touch)
├── css/
│   ├── styles.css          # Themes, layout, line colours, touch sizes
│   └── compact.css         # Compact mode: phones, short windows, Home Assistant cards
├── js/
│   ├── embed.js            # Runs first: tells a page of its own from a card in a frame (compact mode, scrolling)
│   ├── api.js              # Data source registry + transport.rest client
│   ├── motis.js            # Transitous (MOTIS) adapter
│   ├── config.js           # config.json + URL parameter config
│   ├── app.js              # Application logic
│   ├── journey.js          # Connection list rendering
│   ├── geocode.js          # Photon place lookup (OpenStreetMap)
│   ├── map.js              # Leaflet map + SVG schematic fallback
│   └── led-renderer.js     # Canvas LED panel emulator
├── vendor/
│   └── leaflet/            # Leaflet 1.9.4 (BSD-2-Clause), lazy-loaded
├── docs/
│   ├── data-sources.md     # Data sources and map internals
│   ├── firmware-updates.md # Release manifest, signing, rollback
│   └── images/             # Screenshots used in this README
│       └── display/        # The display designs, rendered by esp32/tools/preview
├── esp32/
│   ├── platformio.ini      # PlatformIO config, one environment per board; every version pinned exactly
│   ├── partitions/         # Flash layout of the MatrixPortal S3 build
│   ├── src/
│   │   ├── main.cpp        # Firmware (WiFi, API, LED, web server, OTA)
│   │   ├── board.h         # What differs between the boards: pins, panel driver, buttons, board ID
│   │   ├── config.h        # Constants shared by all boards
│   │   ├── panel.h         # The LED panel behind one interface ...
│   │   ├── panel_*.cpp     # ... and one implementation per panel library
│   │   ├── web_portal.h    # Linker symbols for the embedded configuration page
│   │   ├── update_key.h    # Public key for signed updates (empty = unsigned)
│   │   └── version.h       # Generated by CI on release builds, not committed
│   ├── web/
│   │   └── portal.html     # The configuration page, embedded at build time
│   ├── lib/
│   │   ├── core/           # Pure helpers (time, night plan, buttons, versions, request checks, which board an image is for) with no Arduino dependency
│   │   ├── display/        # The display designs: fonts, layouts, colours, QR codes; no Arduino dependency
│   │   ├── transit/        # Departure sources: BVG/VBB and Transitous requests and parsing
│   │   └── fwverify/       # Signature check for updates (mbedTLS only)
│   ├── tools/              # Helper scripts for the release workflow (signing key, board check of built images)
│   │   └── preview/        # Renders the display designs to PNG files on the computer
│   └── test/
│       ├── test_core/      # Host unit tests: pio test -e native
│       ├── test_display/   # ... of the display designs
│       └── test_transit/   # ... of the departure sources, against recorded API answers
├── tests/
│   └── web/                # Node tests for the web app and the line picker of the configuration page: node --test "tests/web/*.test.js"
└── .github/
    ├── dependabot.yml          # Keeps the GitHub Actions current
    ├── scripts/
    │   └── preview-index.sh    # Generates the /preview/ listing page
    └── workflows/
        ├── build-firmware.yml  # Tests and builds the firmware for every board; attaches the images to releases
        ├── test-web.yml        # Syntax check and unit tests for the web app
        └── pages.yml           # Publishes the web app + per-branch previews
```

The web app is plain HTML, CSS and JavaScript without a framework, a bundler
or a package manager. Leaflet is the only third-party code and is vendored.
The firmware depends on ESP32-HUB75-MatrixPanel-DMA or Adafruit Protomatter
(one per board), Adafruit GFX, ArduinoJson, ESPAsyncWebServer and AsyncTCP,
declared in `esp32/platformio.ini`.

## Troubleshooting

**Web app**

| Problem | What to check |
|---------|---------------|
| Board shows old, dimmed departures | The data source is not answering. Wait, or accept the offer to switch source |
| Console shows a CORS error | Usually the same thing: an outage, reported misleadingly. See [When a data source is down](#when-a-data-source-is-down) |
| A station disappeared after switching source | It has no counterpart with the same name on the new source; add it again by searching |
| Line search does not find a line | On Transitous, pan the map to where the line runs. On BVG/VBB, the line may not be running right now |
| No live vehicles | The DB source has none. Elsewhere, check that *Live* is ticked in the map toolbar |
| Map shows only *Ausschnitt* | More vehicles in view than one response carries; zoom in |

**Hardware display**

| Problem | What to check |
|---------|---------------|
| Panel stays dark | 5 V power; shared GND with the board; night mode; switched off with the button or on the page; panel driver chip (see [Components](#components)); whether the panel driver started: the serial monitor says so at start, and so does `panel_started` in `http://abfahrtsmonitor.local/api/status` |
| Not sure whether the panels are wired correctly | *Testbild zeigen* on the configuration page, also before the device is on your WiFi. It names the left and the right panel and lights every LED in each colour |
| Left and right half of the picture are swapped | The panels are chained in the other order: the board belongs on the right-hand panel, seen from the front |
| WiFi keeps dropping on a MatrixPortal S3 | Make sure the build uses Protomatter (the default): `panel_driver` in `http://abfahrtsmonitor.local/api/status` and the serial monitor name the driver. See [Components](#components) |
| Garbled display | HUB75 wiring, loose jumpers |
| "Kein WLAN, suche weiter" | The network named below it is out of reach. The device keeps trying |
| "Warte auf die Uhrzeit..." does not go away | The device is on the WiFi but gets no time from the internet (`pool.ntp.org`, UDP port 123) |
| "Fahrplan antwortet nicht" | The data source is down or there is no internet. The serial monitor shows the HTTP status |
| "Zurzeit keine Abfahrten" although something leaves | Check the station's lines, the transport filters and the walk time |
| A phone does not read the QR code | Go further away, dim the display, or join the network by hand: the name stands next to the code |
| Blinking dot in the bottom right corner | No successful poll for more than five minutes. Check WiFi and internet |
| Device shows the setup network after a power cut | It could not reach the WiFi within 15 seconds of starting (router still booting). It retries every 30 seconds and returns to normal on its own; retries pause while a phone is connected to the setup network |
| No WiFi network "Abfahrtsmonitor" | The device has joined a saved WiFi. Hold UP and DOWN together on the MatrixPortal S3, or BOOT on the DevKit, for five seconds to reset it |
| Upload fails when flashing | DevKit: hold BOOT when the upload starts; lower `upload_speed` in `platformio.ini`. MatrixPortal S3: hold BOOT, press RESET, release BOOT, then upload and press RESET afterwards |
| Destination looks wrong | The `led_matrix` design has capitals only and folds umlauts to ASCII (ä→a, ö→o, ü→u, ß→s) because its 4×7 font has no accented glyphs; `kvb` and `mvg` draw the line's name in that font too. Every other design shows lower case and umlauts, except that `vgf`, and `hochbahn` for the first train's destination, use capitals as on their originals. Other accented letters are folded to their base letter in every design (é→e, ł→l); other scripts (Greek, Cyrillic) show as `?`. Destinations that do not fit are shortened and end in a dot |
| Preview on the configuration page stays black or stops | Night mode is active or the display is switched off (the page says so). If the page says the preview is not available, the device is short of memory or busy for a moment; the preview catches up on its own |
| A station is marked *Andere Datenquelle* | It was saved with another data source and is not shown. Click *Stationen übertragen*, or search for it again |
| A station is marked *Kennung veraltet* | Transitous renamed the dataset the station's ID came from. The display keeps working by the station's position; *Stationen übertragen* fetches the new ID |
| No delays shown | Two designs mark a delay: `led_matrix` (red minutes when more than two minutes late) and `db` (the next train only: the new time in a white box from one minute late). The others show the real-time minutes without a mark. On Transitous the feed for that operator may carry no real time: in Berlin, use BVG or VBB |
| Departures stopped after an update or a source change | The serial monitor shows the HTTP status or the TLS error of each request |
| Update check finds a release but cannot install it | The release has no `abfahrtsmonitor-<board>.bin` asset for this board |
| Upload refused: *für ein anderes Board gebaut* | The file is the image of the other board. The firmware card names the file this device needs |
| Upload refused: *keine Firmware für dieses Gerät* | Not an image of this firmware, or one built before boards were told apart (it names no board) |

## Security

**Web app.** A static site without accounts or a backend. Settings, saved
stations, favourites and a home address stay in the browser's localStorage.
Requests go from the browser directly to the selected data source, to the map
tile server and, for the place lookup, to Photon. Do not put a home address
into a public `config.json`.

**Hardware display.** Treat it as a device for a trusted home network:

- The configuration page and its endpoints are protected by a **device
  password** (HTTP Basic Auth, user name `admin`) that is chosen during
  first-time setup. It can be changed or switched off in the *Sicherheit*
  card. A device that was set up with firmware older than this behaviour has
  no password until one is set there. After five wrong passwords in quick
  succession the device refuses logins for 30 seconds. There is no recovery for a lost
  password short of a factory reset (see [Buttons](#buttons)).
- The device only answers requests addressed to **its own IP address or
  `abfahrtsmonitor.local`**, and refuses changes that another website tries to
  send through your browser. If you put it behind a reverse proxy under a
  different host name, the proxy has to pass the device's own name as `Host`.
- The page is served over **plain HTTP**, so the password and the WiFi
  credentials entered during setup cross the network unencrypted.
- The **setup network is open**. While the device is in setup mode, anyone in
  radio range can connect and configure it.
- **Firmware updates are downloaded over verified HTTPS and checked against
  a checksum, but are not signed** unless a signing key is set up
  ([docs/firmware-updates.md](docs/firmware-updates.md)). Without one, anyone
  with write access to this repository's releases can supply a firmware, and
  anyone who can log in to the configuration page can upload one.
- **Departure data is fetched over verified HTTPS**, against the same list
  of certificate authorities as the updates. This has not been tried on a
  device yet; if a board cannot complete the check, building with
  `-D TRANSIT_VERIFY_TLS=0` turns it off, at the price that someone who can
  intercept the device's traffic could show false departures.
- WiFi credentials and the page password are stored **in plain text** in the
  ESP32's flash, readable by anyone with physical access and a serial cable.

Keep the device on a trusted LAN or a separate IoT VLAN, and do not expose
port 80 to the internet.

## Known limitations

- **The hardware display is made for Berlin first.** With Transitous it
  shows stops across Europe, but its time zone is fixed to German local time
  (this affects the night mode, and the clocks and clock times of the
  designs that show them: `london` shows German time too), and the line
  colours of the `led_matrix` design are Berlin's: a line called U2 or S1 is
  drawn in Berlin's colour for that name wherever it runs, every other line
  in the colour of its transport type. The same goes for `sbahn_berlin`.
  `mvg` knows München's colours for U1 to U8 and gives every other line the
  colour of its transport type. The other designs have no line colours.
- **Everything depends on free third-party services** with no availability
  guarantee and with usage conditions (see [Data sources](#data-sources)).
  Running this beyond personal use means talking to those projects or hosting
  the services yourself.
- **The line search on Transitous** draws branches and short workings along
  with the trunk, and only finds lines near the map view.
- **Test coverage is partial.** The pure logic of both parts is unit tested
  in CI (`pio test -e native`, `node --test "tests/web/*.test.js"`), and the
  firmware is build-checked. Nothing is tested on real hardware automatically.

## License

MIT. Leaflet, vendored under
`vendor/leaflet/`, is BSD-2-Clause (see `vendor/leaflet/LICENSE`).
