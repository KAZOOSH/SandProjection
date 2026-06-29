# Preset Editor

Node-based editor for `bin/data/settings.json`.

## Run

```
node server.js
```

Open <http://localhost:8080>.

The server reads/writes `../bin/data/settings.json` directly. Hit **save** to write changes; **reload** discards local changes and re-fetches from disk.

## Layout

- Top bar: save / reload, status messages.
- Tabs: one per preset key in `settings.presets`.
- Sidebar: scalar params (volumes, frequency, strobe colors, leap decays, etc.) edited as plain inputs.
- Canvas: node graph for `modRoutes`.
  - **OSC** nodes (blue): one per address used in `oscInputs` / `modRoutes`.
  - **LFO** nodes (yellow): the two preset-fixed LFOs.
  - **Param** nodes (green): one per route target.
  - Drag from a source output to a param input to add a route; delete a connection to remove it.

## Notes

- The C++ app is not restarted on save — press `r` (or restart) in the running app to reload.
- Existing `depth` / `multiply` / `argIndex` on routes are preserved across save round-trips by matching `(source, target)` pairs. New connections default to `depth=1.0`, `multiply=false`.
- Stack: vanilla JS + [Drawflow](https://github.com/jerosoler/Drawflow) (loaded from jsDelivr CDN) + Node's built-in `http`. No bundler, no `npm install`.
