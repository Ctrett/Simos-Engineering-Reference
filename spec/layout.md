# Layout format v1

A screen is one JSON file. The canvas is 466 × 466, origin top-left, centre (233, 233).
The phone app's editor renders the same JSON with the same rules, so what you see in the app is what the gauge draws.

```json
{
  "v": 1,
  "name": "Boost",
  "bg": "#000000",
  "widgets": [
    {"type": "arc",   "ch": "boost", "min": -100, "max": 200, "warn": 180,
     "r": 222, "w": 14, "start": 135, "sweep": 270, "color": "#00AAFF", "ticks": 50,
     "marker": "boost_target", "peak": true},
    {"type": "label", "text": "BOOST", "x": 233, "y": 150, "font": "m", "color": "accent"},
    {"type": "value", "ch": "boost", "x": 233, "y": 275, "font": "xl", "dec": 1},
    {"type": "unit",  "ch": "boost", "x": 233, "y": 312, "font": "m", "color": "sub"}
  ]
}
```

## Common fields

| Field | Meaning |
|---|---|
| `type` | widget type (below) |
| `ch` | channel key from channels.yaml |
| `x`, `y` | anchor point. Text: horizontal centre / baseline (`align` `"l"`, `"c"`, `"r"`) |
| `color` | `#RRGGBB` or a theme name: `text`, `sub`, `dim`, `accent`, `ok`, `warn`, `crit` |
| `min`, `max`, `warn`, `crit` | in **display units** for the user's unit settings. If missing, taken from channels.yaml + alert settings |
| `font` | `s` (14 px), `m` (18 px), `l` (42 px digits), `xl` (78 px digits), `xxl` (92 px digits) |

## Widget types

| Type | Extra fields | Draws |
|---|---|---|
| `arc` | `r`, `w`, `start` (deg, 0 = 3 o'clock, clockwise), `sweep`, `ticks` (major tick step), `labels` (bool), `marker` (second channel shown as a thin line), `peak` (bool) | Dial arc filled to the value, red past `warn` |
| `value` | `dec`, `font`, `align` | The number, coloured `warn`/`crit` past the limits |
| `unit` | – | Display unit of `ch` (psi, °F, …) |
| `label` | `text` | Fixed text |
| `bar` | `w`, `h`, `vertical` (bool) | Bar graph |
| `bars` | `chs` (array), `w`, `h`, `gap` | Several vertical bars side by side (e.g. knock per cylinder), with value and index under each |
| `graph` | `w`, `h`, `seconds` | Scrolling line of the last N seconds |
| `gear` | `font` | Gear number, `N` for 0 |
| `shift` | `r` | Shift-light ring driven by the `SHIFT` event |
| `peak` | `ch`, `dec`, `font` | Highest value since the last reset |
| `app` | `app`: `gmeter`, `perf`, `lap`, `status` | Built-in full-screen apps that aren't simple widgets. Must be the only widget |

Unknown widget types are skipped (so older firmware can show newer layouts, partly).
Limits: 32 widgets per screen, 12 screens per gauge, 8 KB per file.

## Touch

Tap: next screen (and other gauges in the same link group follow). Hold 1 s: reset peaks on this screen
(G-meter: zero; lap: set line; perf: hold 3 s to clear bests). Double tap: send a `MARK` (bookmark in the log).
