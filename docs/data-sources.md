# Data sources and map internals

How the web app talks to its data sources, what each one can and cannot do, and
why the map behaves the way it does. This is background for people changing the
code or running their own deployment; the [README](../README.md) covers
day-to-day use.

**Contents**

- [Providers](#providers)
- [Transitous (MOTIS) specifics](#transitous-motis-specifics)
- [Capabilities](#capabilities)
- [Station IDs are not portable](#station-ids-are-not-portable)
- [Using Transitous](#using-transitous)
- [transport.rest endpoints used](#transportrest-endpoints-used)
- [Live vehicles](#live-vehicles)
- [What the line search does not do](#what-the-line-search-does-not-do)
- [Line colours](#line-colours)
- [Map tiles](#map-tiles)
- [The hardware display](#the-hardware-display)

## Providers

The web app uses the public [transport.rest](https://transport.rest/) endpoints
and [Transitous](https://transitous.org/):

| Endpoint | Coverage | Live vehicles | Search by line |
|----------|----------|---------------|----------------|
| `api.transitous.org` **(default)** | Germany and neighbours | yes | yes, map-scoped |
| `v6.db.transport.rest` | Germany (DB) | no | no |
| `v6.bvg.transport.rest` | Berlin (BVG) | yes | yes |
| `v6.vbb.transport.rest` | Berlin + Brandenburg (VBB) | yes | yes |

Transitous is the default because a client that has never been configured has
no way to say where it is, and a Berlin-only source is wrong everywhere else.
A browser that has already picked a source keeps its choice — the saved setting
is restored over the default. Berlin users who want line search should select
BVG or VBB.

Live vehicles poll every 30 seconds on every source. `radarIntervalMs` in
`PROVIDERS` can slow an individual one further; nothing polls faster.

- No API key required, no registration
- CORS enabled (browser-friendly)

The three transport.rest endpoints speak one request and response shape;
switching between them is a base-URL swap. They are not the same backend,
though: BVG and VBB are HAFAS deployments, while the DB one was migrated to
`db-vendo-client` after Deutsche Bahn retired its HAFAS endpoint, and that
client has no equivalent for `/radar` or `/trips?lineName=`.

## Transitous (MOTIS) specifics

Transitous is a different system again — a community-run
[MOTIS](https://github.com/motis-project/motis) instance — and is translated in
`js/motis.js`, which maps its vocabulary onto the same objects the rest of the
app renders. Two things there are worth knowing:

- Its geocoder returns stops, points of interest and addresses from one index,
  so the separate Photon lookup is switched off while it is selected.
- `map/trips` returns trip *segments* with a departure, an arrival and a shape,
  not vehicle positions. A position is interpolated along the shape for the
  current moment, the way MOTIS's own map does it. Its `precision` parameter —
  which sets how many decimal places the shapes are encoded with — is
  deliberately left alone: the response does not say which value was used, so
  asking for fewer places to save bandwidth means decoding against a number the
  client only assumes, and being wrong by one divides every coordinate by ten.
  Positions that land outside the requested box are discarded rather than
  drawn, so a mis-scale shows up as "no vehicles" instead of a fleet in the
  Atlantic.
- There is no search-by-line-name endpoint, so the line lookup reads
  `map/routes` — every route in a box around what is on screen — and filters by
  name locally. That makes it **map-scoped rather than network-wide**: a line
  running on the other side of the country is not found until you pan there.
  In exchange it draws the *scheduled* route rather than a running vehicle's
  track, so a line that is not operating right now still shows where it goes.
  `getCapabilities().lineSearchScope` is `'map'` there and `'network'` on the
  transport.rest endpoints; the field's placeholder and its empty state say
  which is in force.
- MOTIS holds one line as **several routes** — one per distinct stop sequence,
  so each direction and every short working is its own entry. Drawing any one
  of them draws part of the line. The search pools their segments,
  deduplicates the shared hops and offers **one row per line**, drawn end to
  end. Pooling is keyed on the route's own id rather than the name printed on
  it: two operators can both run an "M10", and pooling by name drew one line's
  arms onto the other.
- Hops not connected to the rest of the line are dropped — a depot spur kept as
  its own pattern, a corridor left over from an old routing. A line is one
  connected thing, so only its largest connected group of hops is drawn.
- A line is **not always one path**. RNV 5 in Mannheim is a ring, and plenty of
  lines have a branch or a spur, so the pooled hops are chained into as few
  continuous runs as possible and every one of them is drawn — reducing a line
  to its single longest walk drew a ring as a semicircle. Stops that end the
  line (degree one in the pooled hops) are labelled permanently; a ring has
  none and gets none.
- The search request is deliberately small — a box of a few kilometres up to
  ~20 × 20 km around the view. It only has to *find* the line: when one is
  picked, its full geometry is fetched per stop pattern from
  `map/route-details`, which is **not box-limited**, so the drawn line runs to
  its real ends however far away they are. (An earlier design fetched geometry
  from the search request itself and grew the box to ~55 × 60 km to
  compensate, which asked MOTIS for every route in a quarter of a Bundesland
  and made searches slow and prone to timeouts.) At most four patterns are
  fetched in full per line; the search response's own partial data is merged
  in as a supplement, and if `route-details` is unavailable — it is an
  experimental endpoint — the line degrades to what the search saw instead of
  to nothing. Assembled lines are cached, so re-drawing one costs no requests.
- Matching is **ranked substring**: exact short name, then prefix, then
  substring, and the long name last. So "5" still puts line 5 above RNV 5,
  "rnv" finds every RNV line, and "ringlinie" finds one by its description.
  Capped at the closest eight lines.

## Capabilities

Rather than let unsupported calls fail, each provider declares what it supports
in `PROVIDERS` (`js/api.js`). `TransitApi.getCapabilities()` reports it, calls to an
unsupported endpoint are refused before a request goes out, and
`applyProviderCapabilities()` (`js/app.js`) hides the map controls that depend
on them. Departure boards, journey planning, station and place search and route
shapes work on every source.

## Station IDs are not portable

transport.rest uses bare numeric HAFAS IDs (`900120025`); MOTIS uses the source
dataset's ID behind a feed tag (`de-DELFI_de:11000:900120025`). A board saved
against one shows nothing at all against the other, so switching source
re-resolves each saved station by the name it was stored under
(`remapStationsForProvider()` in `js/app.js`). Names and walking times are kept;
only IDs change. A station with no counterpart is dropped and named in a
message rather than left in the list loading nothing.

This also runs at startup, so a `config.json` or a URL that names BVG IDs works
when pointed at another source.

## Using Transitous

Transitous is donated infrastructure. Its [usage
policy](https://transitous.org/api/) sets conditions this app already meets in
part, and one it cannot meet for you:

- **Attribution.** A link to `https://transitous.org/sources/` is shown in the
  footer whenever Transitous is the selected source — including inside a short
  embedded card, where the rest of the footer is hidden.
- **Polling.** Live vehicles poll every 30 s, and Transitous pins that value
  rather than inheriting the default, so raising the default later will not
  quietly speed it up. The policy asks you to get in touch before making many
  requests; if you run this on a wall display all day, do that.
- **Contact information.** A browser app cannot set a `User-Agent`, so the
  policy accepts the `Referer` header instead — on the condition that the site
  carries contact information. **If you deploy this with Transitous enabled,
  add a way to reach you** (a repository link or an email in the footer or
  README of your deployment). This repository does not add one for you.

## transport.rest endpoints used

On the BVG, VBB and DB endpoints. Transitous has its own, translated in
`js/motis.js`.

| Endpoint | Used for |
|----------|----------|
| `/locations` | Station search |
| `/stops/:id` | Resolving names and coordinates for stations given by ID |
| `/stops/:id/departures` | The departure board |
| `/journeys` | Journey planner (with `polylines=true` for the map) |
| `/trips` | Finding a line by name (`lineName=M10&onlyCurrentlyRunning=true`) |
| `/trips/:id` | A single trip's route shape (`polyline=true`) |
| `/radar` | Live vehicle positions in the visible area |

## Live vehicles

The map polls for live vehicles every 30 s (`/radar` on BVG and VBB, `map/trips` on
Transitous) — one request per tick regardless of how many
vehicles are in view, which is what keeps the live map inside the rate limit.
Panning does not trigger a poll; the bounding box just follows the map and the
next scheduled tick picks up wherever you moved to. Trip routes are fetched on
demand (when you click a departure or look up a line), not for every row on the
board.

**Live vehicles follow what you are looking at.** With a line or a connection on
screen, only that line's vehicles are drawn — the whole city's traffic at once is
noise. With nothing shown, everything passes, subject to the product filter in
the map toolbar.

`/radar` caps a response at 256 vehicles. A wide view over central Berlin hits
that, and what comes back is then an arbitrary slice that differs poll to poll —
so the toolbar says *Ausschnitt* when the cap is reached. Zooming in narrows the
bounding box and gets you a complete picture of a smaller area.

A poll covers one bounding box — the map's own view widened by a quarter of its
span on each side, so vehicles just off the edge are already loaded and a small
pan does not blank them in. Scroll far enough that the view leaves that box and
a **Fahrzeuge hier laden** button appears over the map; the vehicles on screen
came from somewhere else, and without the offer an empty map reads as a bug
rather than a boundary.

The reload is a button rather than an automatic re-poll on every pan. Driving
the fetch from map movement is what previously made a single click fire several
requests, because a programmatic fit to a new route moves the map exactly as a
drag does.

It also clears the line focus. While a line or a connection is shown, live
vehicles are narrowed to it — so somewhere that line does not run, a reload
would fetch a full response and draw none of it. The route stays on the map;
the narrowing does not.

## What the line search does not do

A line's own data still holds more than the line most people mean: branches and
short workings are drawn along with the trunk, because nothing in `map/routes`
says which is which. Telling them apart properly needs trip frequencies — how
many services actually run each pattern — which this endpoint does not carry.
Two heuristics were tried and both made it worse: the longest walk through the
hops cuts a ring in half, and preferring the straightest continuation at a
junction follows a branch wherever the line doubles back on itself.

Long-distance geometry now comes from `map/route-details` rather than the
search box, so a line is no longer clipped at the box edge. The remaining limit
is *finding* the line: it has to run somewhere near what is on screen for the
search to see it at all.

## Line colours

They live in one place: `.line-tint` in `css/styles.css`. Seven product
families plus every individual U-Bahn and S-Bahn line, taken from BVG's own
palette and held one step back from full saturation so a full board does not
turn into a colour chart.

The map reads that same rule rather than keeping a table of its own — a probe
element is given the badge's classes and its computed background is read back
(`TransitMap.lineColor`). A second table is what made a U5 brown on the board
and blue on the map. Change the CSS and the badge, the journey chip, the drawn
route and the live vehicle labels all follow.

A line with no rule of its own falls back to its product's colour, and an
unknown product to a neutral grey.

## Map tiles

Map tiles come from OpenStreetMap by default. That is a shared, donated
resource with a [tile usage policy](https://operations.osmfoundation.org/policies/tiles/) —
fine for a personal dashboard, not for anything high-traffic. Point
`mapTileUrl` in `config.json` at your own tile server if you need more.

If tiles can't be reached at all — offline, blocked, or the tile server is
down — the map falls back to a self-contained SVG schematic drawn from the same
coordinates. Routes, stops and vehicles still render; only the streets are
missing.

## The hardware display

The ESP32 firmware does not share code with the web app; its sources are
implemented in `esp32/lib/transit` (requests and parsing, unit tested on the
host against recorded answers) and wired up in `esp32/src/main.cpp`. It asks
BVG, VBB or Transitous, and what is written above about the two vocabularies
applies to it as well. Where it differs:

- **Station IDs.** The firmware stores each station's position with it. On a
  change of source a station is searched by name near that position and only
  accepted within one kilometre of it, so a same-named stop in another town is
  not adopted. A station without a counterpart is kept and marked instead of
  dropped. MOTIS IDs carry the name of the dataset they came from, and some of
  those names change when the dataset is replaced; when Transitous answers 404
  for a saved ID, the firmware asks for the board at the station's position
  (`center` and `radius` instead of `stopId`) until the station is looked up
  again.
- **Duplicates.** Transitous merges overlapping feeds, so one train can be
  listed twice, with the destination spelled differently or filed under
  another line. The firmware collapses two entries that share the timetable
  time and either the train number (for buses and trams together with the
  line) or the line together with the destination, by name or by a terminus
  within 200 m, and keeps the copy with real-time data. The rules are narrow
  on purpose: the two directions of a short line can leave a stop in the same
  minute, and a train shown twice is better than one not shown.
- **Polling.** Transitous is asked every two minutes, 720 requests a day per
  station. The firmware fetches more departures than it shows (three more per
  30 s of the interval, at most 24 per station and request) and picks the
  board from them every second, so rows count down and move up in between.
  The pool holds 30 departures for all stations together and is shared out
  evenly: there is no reserve once the rows per station reach 30 divided by
  the number of stations (15, 10, 7, 6 rows for two to five stations), and a
  row that leaves is then only replaced by the next request. A station that
  fails for one round keeps the rows the previous round fetched for it.
- **Contact information.** Unlike a browser, the firmware can set a
  `User-Agent`, and does: project name, version and repository address.
- **Responses.** Asked with HTTP/1.1, Transitous answers with chunked
  encoding, which cannot be handed to the JSON parser straight from the
  socket; transport.rest sends a `Content-Length`. The firmware asks every
  source with HTTP/1.0, gets a plain body from all of them and parses it
  while receiving.
- **Another MOTIS server** is one more row in the provider table, added
  through build flags (see the README).
