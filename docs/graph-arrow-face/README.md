# Graph, value and arrow face

A clock face for Nightscout Clock on the Ulanzi TC001. It shows a glucose graph, the current value and the trend arrow together on the 32 × 8 display. With Nightscout or Gluroo as the data source, it also marks boluses and carbs on the graph and shows insulin on board with the time.

<img src="rising.png" width="560" alt="The face showing a rising graph, the value 168 in green and a diagonal up arrow">

**[Open the interactive preview](https://claude.ai/artifact/RaZojfXw5Qzmf7jxABbBFC)**, which compares it with the built-in face and lets you try the graph span setting. To view it offline, download [`preview.html`](preview.html) and open it in a browser.

## What it shows

<img src="layout.png" width="560" alt="The display with colored bars under the graph, value and arrow zones">

| Zone | Columns | What it shows |
|---|---|---|
| Graph (green bar) | 0–13 with a 3-digit value, 0–17 with 2 digits | Recent readings, newest on the right, one row per range band like the built-in graph faces |
| Value (yellow bar) | up to the column before the arrow | The latest reading in its range color: green in range, yellow low or high, red urgent |
| Arrow (white bar) | 27–31 | The 5 × 5 trend arrow, or a cross when the reading is too old |
| Bottom row, under the value | | One dot per minute since the last reading, up to five |
| Top and bottom rows of the graph | | Boluses and carbs, with a Nightscout or Gluroo source (see below) |

### Compared with the built-in "Graph and BG" face

<img src="compare.png" width="560" alt="Top: built-in Graph and BG face with a one-column trend bar. Bottom: the new face with a 5 by 5 arrow">

The built-in face (top) shows the trend as a one-column colored bar. This face (bottom) shows the same arrow as the Simple face, so the trend reads at a glance across a room. The cost is 4 graph columns.

### More examples

| Steady | Dropping | Urgent low | Reading too old |
|---|---|---|---|
| <img src="steady.png" width="200" alt="Steady 112, flat arrow"> | <img src="dropping.png" width="200" alt="74 dropping, down arrow"> | <img src="urgent-low.png" width="200" alt="52 in red, double down arrow"> | <img src="old-data.png" width="200" alt="131 in gray with a cross instead of the arrow"> |

## Boluses, carbs and insulin on board

With **Nightscout** as the data source, which is also how Gluroo connects, the face reads the last 6 hours of treatments from the Nightscout API (`/api/v1/treatments`), with each new reading and at least every 5 minutes. Dexcom Share, LibreLinkUp and the other sources have no treatments, and the simplified API (xDrip+ Open Web Service) is left out.

| Meal bolus and carbs | Automatic boluses while high |
|---|---|
| <img src="treatments-meal.png" width="380" alt="A rising graph with a 2-row blue bolus mark hanging from the top and a 2-row orange carb mark rising from the bottom in the same column, an hour back"> | <img src="treatments-auto.png" width="380" alt="A high graph with a 3-row bolus and 3-row carb mark, then three single dim blue dots on the top row for automatic boluses"> |

- **Boluses** hang from the top row in blue, in the graph column of their time: 1 row under 2 units, 2 rows under 5 units, 3 rows from 5 units. A pump's automatic bolus is one dimmer blue dot.
- **Carbs** rise from the bottom row in orange: 1 row under 20 g, 2 rows under 50 g, 3 rows from 50 g.
- The glucose line draws over a mark where they meet. A column covers about 8 minutes at the 2-hour span, so the marks show roughly when, and two treatments close together share a column.

### Insulin on board, with the time

| IOB screen | IOB unavailable |
|---|---|
| <img src="iob.png" width="380" alt="12:55 in white and 3.4U in blue"> | <img src="iob-unavailable.png" width="380" alt="12:55 in white and two gray dashes"> |

For 3 seconds of every 15, the face shows the time in white and the insulin on board in blue, `0.0U` included, so the clock stays a clock. The IOB is the source's own figure, so the clock shows the same number as the app and its insulin settings stay in one place. The clock reads it from the latest Nightscout device status: Gluroo's `glurooIob`, else the IOB a Loop, AAPS/OpenAPS or pump uploader posts. Only when the source gives none does the clock work IOB out from the boluses itself, on the exponential insulin curve Loop and oref use (activity peak at 75 minutes, **Insulin duration** as its length, basal not counted). `--` in the old-data color means neither could be read in the last 15 minutes. The clock's `/api/status` reports the last request as `treatmentsStatus`: `ok`, `http_<code>`, `invalid_response` or `not_read`. `/api/treatments` lists the boluses and carbs it read, the source's IOB (`sourceIob`) and the one worked out from the boluses (`iob`), to compare.

### When the pump's data stops arriving

With a looping pump, the phone uploads a Temp Basal at least every 30 minutes and each bolus as it happens. When the phone is out of reach, only the CGM's readings still arrive, and the IOB is the last figure the app worked out. After **45 minutes** with neither a Temp Basal nor a bolus, the face:

- draws a faint dark-red line along the top row of the graph, from the last pump data to now (across the whole graph when that is older than the graph shows). It is as dark as the LEDs can show at the display's brightness: very dark red in a lit room, brighter only as far as a dark room needs;
- shows the IOB in the old-data color instead of blue.

The glucose value stays as it is, because the CGM's readings are still current. With no Temp Basal or bolus at all in the last day, the clock takes it that there is no pump and shows neither. `/api/treatments` reports `pumpLink` (`connected`, `lost` or `none`) and `pumpMinutesAgo`.

### Using Gluroo as the data source

On the settings page, under **Glucose**:

| Setting | Value |
|---|---|
| Data source | **Nightscout** |
| Protocol | HTTPS |
| Nightscout hostname | The host of Gluroo's Nightscout address, such as `xxxx.ns.gluroo.com`. Pasting the whole address fills it in. |
| Port | Empty |
| API secret | The token from Gluroo's Global Connect settings |
| Use simplified API | Off |

### No glucose in a column

<img src="no-data.png" width="380" alt="A steady graph with a gap, under which every other column of the bottom row shows a gray dot">

A value outside 1–401 mg/dL is a sensor error code, not glucose. It is left out of a column's average, and a column with only error codes shows a gray dot on every other column of the bottom row, so the gap can't be taken for urgent-low readings on the same row. The built-in graph faces draw it the same way.

## Settings

On the settings page, under **Clock faces**, while the face is active:

| Setting | Values | Default |
|---|---|---|
| Graph span | 1, 2 or 3 hours | 2 |
| Boluses and carbs | On or off | On |
| Insulin on board | On or off | On |
| Insulin duration | 3, 4, 5 or 6 hours | 5 |

Each graph column averages the readings in its share of the span. A column never covers less than 5 minutes, so a short span never leaves gaps between Dexcom readings. With a 3-digit value, 1 hour shows 70 minutes. The insulin duration only matters when the source gives no IOB of its own; then match it to your pump or app.

## Installing

This face is in this fork's own releases ([Releases](https://github.com/vortecguy/nightscout-clock/releases), tags `arrow-b<N>`), not in an official Nightscout Clock release.

- **The first time**, write the release's complete image (`nightscout-clock-…-full.bin`) at address `0x0` over USB, or build it yourself. [Flashing a Ulanzi TC001 over USB](../flashing-tc001.md) walks through every step, including a backup of the original firmware and carrying settings over. Flashing replaces your settings, so save a backup under **WiFi & system → Backup and restore** first and restore it afterwards.
- **After that, update over WiFi** at `http://CLOCK-IP/update` (also linked from **WiFi & system → Version**). **Download and install** fetches the newest release; **Install a file** takes a `…-update.bin` you picked, and **Automatic updates** has the clock install new releases by itself. The settings are kept. See [Updating over WiFi](../flashing-tc001.md#updating-over-wifi).

Then, in the settings, turn on **Graph, value and arrow** under **Clock faces** and pick it as the default face if you like.

## Hardware

The [Ulanzi TC001 Smart Pixel Clock](https://www.amazon.com/dp/B0CXX91TY5) (about $42). Back up its original firmware before replacing it, as described in [Flashing a Ulanzi TC001 over USB](../flashing-tc001.md#1-back-up-the-original-firmware).

## Images

The pictures on this page are drawn by [`render_png.mjs`](render_png.mjs) with the drawing code of `preview.html`, which follows the firmware's font, arrows, colors, graph rows and treatment marks. The readings and treatments in them are made-up examples. To redraw them after changing the preview, run `node docs/graph-arrow-face/render_png.mjs docs/graph-arrow-face/preview.html docs/graph-arrow-face` (macOS).

---

Nightscout Clock is a hobby project, not a medical device. Don't dose insulin from the clock's IOB figure. Keep using your Dexcom or Gluroo app and its alarms. This face is not affiliated with Dexcom, Gluroo or Ulanzi.
