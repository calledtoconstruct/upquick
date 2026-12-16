# Writing an UpQuick card

A card is a directory the shell loads. It does not create an X window, open a socket, or read `config.json`. The shell paints the bar. The card paints one popup.

The five first-party cards are `calendar` (slot `date`), `volume`, `weather`, `world-clock`, and `battery`. A user card on the same slot replaces the first-party one. Any other slot is rejected.

## Layout

```
plugins/weather/upquick.json
plugins/weather/main.js
```

`upquick.json` is at most 4 KiB:

```json
{
  "id": "weather",
  "slot": "weather",
  "entry": "main.js"
}
```

`main.js` is at most 64 KiB. The shell calls `load(shell)` once. A PNG asset is at most 64 KiB and 256 px on a side.

First-party cards live in `/usr/local/share/upquick/plugins/<id>/`, or under `$UPQUICK_DATA` when that variable is set. A user card lives in `$XDG_CONFIG_HOME/upquick/plugins/<id>/` (default `~/.config/upquick/plugins/<id>/`).

## What the script may do

`load` receives one sealed `shell` object.

- `shell.onSurface = function (surface) { ... }` runs when the card opens.
- `surface.requestSize({ width, height })` asks for a content size. The shell clamps it.
- `surface.onDraw = function (ctx) { ... }` paints. `ctx.width` and `ctx.height` are the grant.
- `shell.data.get("weather")` reads the latest snapshot. `shell.data.subscribe("weather", function () {})` asks the shell to call back while this card is mapped.

There is no `std`, no `os`, no `eval`, and no `Function` constructor. A card cannot compile a string. `invoke` is for shell actions such as the volume card's mute control, at most four times a second. A pointer drag's `volume-set-N` calls are not in that four-per-second window. A second `invoke` in the same pointer event still is refused.

While the card is closed, snapshot updates do not enter the runtime. The weather and world-clock bars are shell text. Opening the card reads the current snapshot with `get`.

## Weather

The weather card draws the snapshot. It does not choose a host or send HTTP. The shell does one HTTPS GET to `https://api.open-meteo.com/v1/forecast` when both coordinates in `$XDG_CONFIG_HOME/upquick/config.json` are finite numbers in range (latitude -90..90, longitude -180..180). Missing or out-of-range coordinates stay `available: false` and cause no request.

```json
{
  "weather": {
    "place": "Town",
    "latitude": 40.5,
    "longitude": -73.25
  }
}
```

`shell.data.get("weather")` is `{ source, seq, available, place, condition, tempC, text, days }` when the forecast parsed. `days` has three objects `{ label, highC, lowC, condition }`. `label` is `Today` and then a short weekday. `condition` is `clear`, `cloudy`, `rain`, `snow`, `storm`, `fog`, or `unknown`. The object has no latitude, longitude, URL, or raw weather code.

The first-party card is the pattern: subscribe to `weather` and `theme`, request 336 by 180, and paint `—` when `available` is not true. See `plugins/weather/main.js`.

## World clock

`zones` in the same config file is at most six `{ "label", "tz" }` objects. An absent key uses UTC, New York (`America/New_York`), and Tokyo (`Asia/Tokyo`). A name must look like an IANA id. `EST5EDT` is rejected. `Etc/GMT+5` is accepted. The snapshot is `{ source, seq, available, zones: [{ label, hour, minute, text, dayOffset }] }`. `text` is `HH:MM`. `dayOffset` is -1, 0, or 1 against the local date. There is no zone path and no `epochMs`.

The first-party card paints the first three entries. Each column is the city name, a round dial, and a 7-segment `HH:MM` under the dial. List the three cities you want first in `zones`. The card asks for 468 by 276.

## Theme

Every card may read `theme`: `background`, `foreground`, `accent`, `urgent` as `#RRGGBB`, plus `fontFamily`, `iconFontFamily`, and `fontSize`. Treat a missing or `available: false` theme as the default palette in the weather card.
