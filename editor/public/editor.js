// Preset editor — every preset param is a node with an inline editor.
//
// Layout per preset:
//   • Sources column (left):  OSC input nodes (editable mapping)  + 2 LFO nodes
//   • Params columns (right): one node per settings.ui entry, grouped by category
//
// Routes (modRoutes[]) are rendered as connections between source.output → param.input.
// Each connection's depth / multiply / argIndex live in `routeMeta` (keyed by
// "<srcKind>:<srcKey>->target") and are edited via the right sidebar when a
// connection is clicked.

// ─── State ──────────────────────────────────────────────────────────────────
let settings      = null;            // full settings.json
let editor        = null;            // Drawflow
let currentPreset = null;
let uiSchema      = {};              // name -> ui entry { min, max, type, step, stepMax, default }
let dirty         = false;
let routeMeta     = new Map();       // "kind:key->target" -> { depth, multiply, argIndex }
let selectedConn  = null;            // { srcId, dstId, srcKey, target } or null

// Node bookkeeping for the current preset (re-built every renderGraph())
let nodes = { osc: {}, lfo: {}, param: {} };

// ─── Status helper ──────────────────────────────────────────────────────────
const status = (msg, kind = '') => {
  const el = document.getElementById('status');
  el.textContent = msg;
  el.className = kind;
};

// ─── Param categorisation (drives the right-side column layout) ─────────────
const CATEGORIES = [
  { label: 'audio',     names: ['targetFrequency','phaseOffset','volumeL','volumeR','waveformL','waveformR','freqMultiplierR'] },
  { label: 'env L',     names: ['volWaveformL','volEnvMinL','volEnvMaxL','volLoopSecL'] },
  { label: 'env R',     names: ['volWaveformR','volEnvMinR','volEnvMaxR','volLoopSecR'] },
  { label: 'strobe',    names: ['strobeRatio','strobeDutyRatio','strobePhaseUs','strobeBrightness'] },
  { label: 'leap',      names: ['leapOccupationDecay','leapActivityDecay','leapStressDecay'] },
  { label: 'bz L',      names: ['bezierL0','bezierL1','bezierL1x','bezierL2','bezierL2x','bezierL3','bezierL3x','bezierL4'] },
  { label: 'bz R',      names: ['bezierR0','bezierR1','bezierR1x','bezierR2','bezierR2x','bezierR3','bezierR3x','bezierR4'] },
  { label: 'bz env L',  names: ['volBezierL0','volBezierL1','volBezierL1x','volBezierL2','volBezierL2x','volBezierL3','volBezierL3x','volBezierL4'] },
  { label: 'bz env R',  names: ['volBezierR0','volBezierR1','volBezierR1x','volBezierR2','volBezierR2x','volBezierR3','volBezierR3x','volBezierR4'] },
];
// Skip these — they're either represented as LFO nodes or are global (not per-preset).
const SKIP_NAMES = new Set([
  'modLfo0Type','modLfo0Rate','modLfo0Static',
  'modLfo1Type','modLfo1Rate','modLfo1Static',
  'volumeFrequencyMultiplierMin','volumeFrequencyMultiplierShaper',
]);

const LFO_TYPES = ['static','sine','square','ramp','triangle'];
const WAVEFORMS = ['sine','square','saw','bezier','noise','triangle'];
const CURVES    = ['linear','sin','sqrt','quad','cubic','smoothstep','pow'];

// ─── Load / Save ────────────────────────────────────────────────────────────
async function loadSettings() {
  const res = await fetch('/settings');
  settings = await res.json();
  buildUiSchema();
  renderTabs();
  const firstPreset = Object.keys(settings.presets || {})[0];
  if (firstPreset) selectPreset(firstPreset);
  dirty = false;
  status('loaded');
}

async function saveSettings() {
  if (currentPreset) serializePreset();
  status('saving…');
  try {
    const res = await fetch('/settings', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(settings, null, 2),
    });
    if (!res.ok) throw new Error(await res.text());
    dirty = false;
    status('saved', 'ok');
  } catch (e) {
    status('error: ' + e.message, 'err');
  }
}

function buildUiSchema() {
  uiSchema = {};
  for (const e of (settings.ui || [])) {
    if (e.type === 'border' || e.type === 'preset') continue;
    uiSchema[e.name] = e;
  }
}

// ─── Tabs ───────────────────────────────────────────────────────────────────
function renderTabs() {
  const root = document.getElementById('tabs');
  root.innerHTML = '';
  for (const name of Object.keys(settings.presets || {})) {
    const tab = document.createElement('button');
    tab.className = 'tab' + (name === currentPreset ? ' active' : '');
    tab.textContent = name;
    tab.onclick = () => {
      if (currentPreset) serializePreset();
      selectPreset(name);
    };
    root.appendChild(tab);
  }
}

function selectPreset(name) {
  currentPreset = name;
  selectedConn = null;
  renderTabs();
  renderGraph();
  renderInspector();
}

// ─── Drawflow init ──────────────────────────────────────────────────────────
function ensureEditor() {
  if (editor) return;
  editor = new Drawflow(document.getElementById('drawflow'));
  editor.reroute = true;
  editor.start();

  editor.on('connectionCreated',  onConnectionCreated);
  editor.on('connectionRemoved',  onConnectionRemoved);
  editor.on('connectionSelected', onConnectionSelected);
  editor.on('nodeMoved',          () => { dirty = true; });
  editor.on('nodeRemoved',        () => { dirty = true; });

  // Inline input changes → mark dirty (data already kept in node.data via df-* keys)
  const df = document.getElementById('drawflow');
  df.addEventListener('input',  onNodeInput);
  df.addEventListener('change', onNodeInput);
}

// ─── Node HTML builders ─────────────────────────────────────────────────────
// Each editable field uses class df-<key> so we can serialise from node.data
// without writing per-input handlers.
function paramNodeHtml(name, value) {
  const u = uiSchema[name] || { type: 'float', min: 0, max: 1, step: 0.01 };
  let input;
  if (name === 'waveformL' || name === 'waveformR' || name === 'volWaveformL' || name === 'volWaveformR') {
    const opts = WAVEFORMS.map((w, i) => `<option value="${i}" ${i==value?'selected':''}>${i}: ${w}</option>`).join('');
    input = `<select class="df-value">${opts}</select>`;
  } else {
    const step = u.step ?? (u.type === 'int' ? 1 : 0.01);
    input = `<input type="number" class="df-value" min="${u.min}" max="${u.max}" step="${step}" value="${value ?? u.default ?? 0}">`;
  }
  return `
    <div class="node-body">
      <div class="title">${name}</div>
      ${input}
      <div class="range">${u.min} … ${u.max}</div>
    </div>`;
}

function lfoNodeHtml(idx, type, rate, staticVal) {
  const typeOpts = LFO_TYPES.map((t, i) => `<option value="${i}" ${i==type?'selected':''}>${i}: ${t}</option>`).join('');
  return `
    <div class="node-body">
      <div class="title">LFO ${idx} <span class="lfo-rate-in">← rate</span></div>
      <label>type <select class="df-type">${typeOpts}</select></label>
      <label>rate <input type="number" class="df-rate" min="0.01" max="20" step="0.01" value="${rate}"></label>
      <label>static <input type="number" class="df-static" min="0" max="1" step="0.01" value="${staticVal}"></label>
    </div>`;
}

function oscNodeHtml(cfg) {
  const addr = cfg.address || '';
  return `
    <div class="node-body">
      <div class="title">${addr}</div>
      <label>argIdx <input type="number" class="df-argIndex" min="0" max="8" step="1" value="${cfg.argIndex ?? 0}"></label>
      <label>default <input type="number" class="df-default" step="0.01" value="${cfg.default ?? ''}" placeholder="—"></label>
    </div>`;
}

// ─── Build the graph for the current preset ─────────────────────────────────
function renderGraph() {
  ensureEditor();
  editor.clear();
  nodes = { osc: {}, lfo: {}, param: {} };
  routeMeta = new Map();

  const p = settings.presets[currentPreset];
  if (!p) return;

  // -- Sources: OSC inputs (any address appearing in oscInputs or modRoutes)
  const oscAddrs = new Set();
  for (const i of (p.oscInputs || [])) if (i.address) oscAddrs.add(i.address);
  for (const r of (p.modRoutes || [])) if (r.oscAddress) oscAddrs.add(r.oscAddress);

  let y = 30;
  for (const addr of oscAddrs) {
    const cfg = (p.oscInputs || []).find(o => o.address === addr) || { address: addr };
    const id = editor.addNode('osc', 0, 1, 30, y, 'osc',
      { kind: 'osc', address: addr, ...cfg },
      oscNodeHtml(cfg));
    nodes.osc[addr] = id;
    y += 230;
  }

  // -- Sources: 2 LFOs
  for (let i = 0; i < 2; i++) {
    const type = p[`modLfo${i}Type`]   ?? 0;
    const rate = p[`modLfo${i}Rate`]   ?? 1;
    const sv   = p[`modLfo${i}Static`] ?? 1;
    const id = editor.addNode('lfo', 1, 1, 30, y, 'lfo',
      { kind: 'lfo', idx: i, type, rate, static: sv },
      lfoNodeHtml(i, type, rate, sv));
    nodes.lfo[i] = id;
    y += 160;
  }

  // -- Targets: every UI param as a node, laid out in columns by category
  const COL_X0 = 380, COL_W = 220, ROW_H = 130;
  CATEGORIES.forEach((cat, ci) => {
    const x = COL_X0 + ci * COL_W;
    let yy = 30;
    for (const name of cat.names) {
      if (!(name in uiSchema)) continue;
      if (SKIP_NAMES.has(name)) continue;
      const val = (name in p) ? p[name] : (uiSchema[name].default ?? 0);
      const id = editor.addNode('param', 1, 0, x, yy, 'param',
        { kind: 'param', name, value: val },
        paramNodeHtml(name, val));
      nodes.param[name] = id;
      yy += ROW_H;
    }
  });

  // -- Connections + route metadata
  for (const r of (p.modRoutes || [])) {
    if (!r.target) continue;
    let dstId = nodes.param[r.target];
    if (!dstId) {
      for (let i = 0; i < 2; i++) {
        if (r.target === `modLfo${i}Rate`) { dstId = nodes.lfo[i]; break; }
      }
    }
    if (!dstId) continue;
    let srcId = null, srcKind, srcKey;
    if (r.oscAddress) { srcId = nodes.osc[r.oscAddress]; srcKind = 'osc'; srcKey = r.oscAddress; }
    else if (typeof r.lfo === 'number') { srcId = nodes.lfo[r.lfo]; srcKind = 'lfo'; srcKey = r.lfo; }
    if (!srcId) continue;
    editor.addConnection(srcId, dstId, 'output_1', 'input_1');
    routeMeta.set(routeKey(srcKind, srcKey, r.target), {
      depth:    r.depth    ?? 1.0,
      multiply: r.multiply ?? false,
      argIndex: r.argIndex ?? 0,
      remapInMin:   r.remapInMin,
      remapInMax:   r.remapInMax,
      remapOutMin:  r.remapOutMin,
      remapOutMax:  r.remapOutMax,
      remapCurve:   r.remapCurve,
      remapExponent: r.remapExponent,
    });
  }
}

const routeKey = (kind, key, target) => `${kind}:${key}->${target}`;

// ─── Event handlers ─────────────────────────────────────────────────────────
function onNodeInput(e) {
  const nodeEl = e.target.closest('.drawflow-node');
  if (!nodeEl) return;
  // Class df-<key> → write back to node data
  const dfClass = [...e.target.classList].find(c => c.startsWith('df-'));
  if (!dfClass) return;
  const key    = dfClass.slice(3);
  const nodeId = nodeEl.id.replace('node-', '');
  // getNodeFromId returns a deep copy — access internal data directly so the
  // change is visible to serializePreset's editor.export() call
  const node = editor.drawflow.drawflow[editor.module].data[nodeId];
  if (!node) return;
  let v = e.target.type === 'checkbox' ? e.target.checked : e.target.value;
  if (e.target.type === 'number' || e.target.tagName === 'SELECT') {
    if (v === '' || v === null) v = null;
    else v = Number(v);
  }
  node.data[key] = v;
  dirty = true;
}

function connTarget(dstData) {
  if (dstData.kind === 'param') return dstData.name;
  if (dstData.kind === 'lfo')   return `modLfo${dstData.idx}Rate`;
  return null;
}

function onConnectionCreated(info) {
  const src = editor.getNodeFromId(info.output_id);
  const dst = editor.getNodeFromId(info.input_id);
  if (!src || !dst) return;
  const targetName = connTarget(dst.data);
  if (!targetName) return;
  const k = src.data.kind === 'osc' ? src.data.address : src.data.idx;
  routeMeta.set(routeKey(src.data.kind, k, targetName), {
    depth: 1.0, multiply: false, argIndex: 0,
    remapInMin: undefined, remapInMax: undefined,
    remapOutMin: undefined, remapOutMax: undefined,
    remapCurve: undefined, remapExponent: undefined,
  });
  dirty = true;
}

function onConnectionRemoved(info) {
  const src = editor.getNodeFromId(info.output_id);
  const dst = editor.getNodeFromId(info.input_id);
  if (!src || !dst) return;
  const targetName = connTarget(dst.data);
  if (!targetName) return;
  const k = src.data.kind === 'osc' ? src.data.address : src.data.idx;
  routeMeta.delete(routeKey(src.data.kind, k, targetName));
  selectedConn = null;
  renderInspector();
  dirty = true;
}

function onConnectionSelected(info) {
  const src = editor.getNodeFromId(info.output_id);
  const dst = editor.getNodeFromId(info.input_id);
  if (!src || !dst) return;
  const targetName = connTarget(dst.data);
  if (!targetName) return;
  const k = src.data.kind === 'osc' ? src.data.address : src.data.idx;
  selectedConn = {
    srcKind:  src.data.kind,
    srcKey:   k,
    srcLabel: src.data.kind === 'osc' ? src.data.address : `LFO ${src.data.idx}`,
    target:   targetName,
  };
  renderInspector();
}

// ─── Right inspector ────────────────────────────────────────────────────────
function parseRouteKey(rk) {
  // "kind:key->target"  where key may contain colons (OSC addresses don't, but just in case)
  const arrow  = rk.indexOf('->');
  const target = rk.slice(arrow + 2);
  const kindKey = rk.slice(0, arrow);
  const colon  = kindKey.indexOf(':');
  const kind   = kindKey.slice(0, colon);
  const key    = kindKey.slice(colon + 1);
  return { kind, key, target };
}

function renderInspector() {
  const root = document.getElementById('inspector');
  if (!currentPreset) { root.innerHTML = ''; return; }

  let html = '<h3>routes</h3>';

  if (routeMeta.size === 0) {
    html += '<div class="hint">no routes — drag from a source output to a param input.</div>';
  } else {
    for (const [rk, meta] of routeMeta) {
      const { kind, key, target } = parseRouteKey(rk);
      const srcLabel = kind === 'osc' ? key : `LFO ${key}`;
      const selKey = selectedConn
        ? routeKey(selectedConn.srcKind, selectedConn.srcKey, selectedConn.target)
        : null;
      const isSel = selKey === rk;
      html += `
        <div class="route-row${isSel ? ' route-selected' : ''}">
          <div class="route-label">${srcLabel}<br>→ ${target}</div>
          <label>depth
            <input type="number" class="ri-depth" data-rk="${rk}" step="0.01" value="${meta.depth}">
          </label>
          <label>
            <input type="checkbox" class="ri-multiply" data-rk="${rk}" ${meta.multiply ? 'checked' : ''}>
            multiply
          </label>
          ${kind === 'osc' ? `
          <label>argIndex
            <input type="number" class="ri-argIndex" data-rk="${rk}" step="1" min="0" max="8" value="${meta.argIndex ?? 0}">
          </label>` : ''}
          <div class="route-remap">
            <div class="grid2">
              <label>inMin <input type="number" class="ri-remapInMin" data-rk="${rk}" step="0.01" value="${meta.remapInMin ?? 0}"></label>
              <label>inMax <input type="number" class="ri-remapInMax" data-rk="${rk}" step="0.01" value="${meta.remapInMax ?? 1}"></label>
              <label>outMin <input type="number" class="ri-remapOutMin" data-rk="${rk}" step="0.01" value="${meta.remapOutMin ?? 0}"></label>
              <label>outMax <input type="number" class="ri-remapOutMax" data-rk="${rk}" step="0.01" value="${meta.remapOutMax ?? 1}"></label>
              <label>curve <select class="ri-remapCurve" data-rk="${rk}">
                ${CURVES.map(c => `<option value="${c}" ${c==(meta.remapCurve||'linear')?'selected':''}>${c}</option>`).join('')}
              </select></label>
              <label>exp <input type="number" class="ri-remapExp" data-rk="${rk}" step="0.1" value="${meta.remapExponent ?? 2}"></label>
            </div>
          </div>
        </div>`;
    }
  }

  html += '<hr><h3>transitions</h3><div id="transitions-list"></div>';
  root.innerHTML = html;

  root.querySelectorAll('.ri-depth').forEach(el => {
    el.oninput = e => {
      const m = routeMeta.get(e.target.dataset.rk);
      if (m) { m.depth = parseFloat(e.target.value); dirty = true; }
    };
  });
  root.querySelectorAll('.ri-multiply').forEach(el => {
    el.onchange = e => {
      const m = routeMeta.get(e.target.dataset.rk);
      if (m) { m.multiply = e.target.checked; dirty = true; }
    };
  });
  root.querySelectorAll('.ri-argIndex').forEach(el => {
    el.oninput = e => {
      const m = routeMeta.get(e.target.dataset.rk);
      if (m) { m.argIndex = parseInt(e.target.value); dirty = true; }
    };
  });
  const remapNum = (cls, key) => {
    root.querySelectorAll(cls).forEach(el => {
      el.oninput = e => {
        const m = routeMeta.get(e.target.dataset.rk);
        if (m) { m[key] = parseFloat(e.target.value) || 0; dirty = true; }
      };
    });
  };
  remapNum('.ri-remapInMin',  'remapInMin');
  remapNum('.ri-remapInMax',  'remapInMax');
  remapNum('.ri-remapOutMin', 'remapOutMin');
  remapNum('.ri-remapOutMax', 'remapOutMax');
  remapNum('.ri-remapExp',    'remapExponent');
  root.querySelectorAll('.ri-remapCurve').forEach(el => {
    el.onchange = e => {
      const m = routeMeta.get(e.target.dataset.rk);
      if (m) { m.remapCurve = e.target.value === 'linear' ? undefined : e.target.value; dirty = true; }
    };
  });

  renderTransitionsList();
}

function renderTransitionsList() {
  const el = document.getElementById('transitions-list');
  if (!el || !currentPreset) return;
  const p = settings.presets[currentPreset];
  if (!p.transitions) p.transitions = [];

  const presetNames = Object.keys(settings.presets || {});

  let html = '';
  p.transitions.forEach((t, i) => {
    const cond    = t.condition || 'time';
    const target  = Array.isArray(t.target) ? t.target.join(', ') : (t.target || '');
    const condOpts = ['time', 'stress'].map(c =>
      `<option value="${c}" ${c === cond ? 'selected' : ''}>${c}</option>`).join('');
    html += `
      <div class="tr-row" data-i="${i}">
        <div class="tr-header">
          <select class="tr-cond">${condOpts}</select>
          <button class="tr-del" data-i="${i}">✕</button>
        </div>
        ${cond === 'stress'
          ? `<label>threshold <input type="number" class="tr-threshold" step="0.1" value="${t.threshold ?? 10}"></label>`
          : `<label>duration (s) <input type="number" class="tr-duration" step="1" min="1" value="${t.duration ?? 60}"></label>`}
        <label>target presets
          <input type="text" class="tr-target" value="${target}" placeholder="name or name1, name2, …">
        </label>
        <label>xfade (s) <input type="number" class="tr-xfade" step="0.5" min="0" value="${t.transitionDuration ?? 0}"></label>
      </div>`;
  });

  html += `<button id="tr-add-btn">+ add transition</button>`;
  el.innerHTML = html;

  // helpers that write back to settings
  const getRow = el => el.closest('.tr-row');
  const idx    = el => parseInt(getRow(el).dataset.i);
  const tr     = i  => p.transitions[i];

  const rebuildCondRow = (rowEl, i) => {
    const cond = tr(i).condition;
    const condInputEl = rowEl.querySelector('.tr-threshold, .tr-duration');
    if (condInputEl) {
      const newLabel = cond === 'stress'
        ? `<label>threshold <input type="number" class="tr-threshold" step="0.1" value="${tr(i).threshold ?? 10}"></label>`
        : `<label>duration (s) <input type="number" class="tr-duration" step="1" min="1" value="${tr(i).duration ?? 60}"></label>`;
      condInputEl.closest('label').outerHTML = newLabel;
      wireRow(rowEl, i);
    }
  };

  const wireRow = (rowEl, i) => {
    const q = sel => rowEl.querySelector(sel);
    if (q('.tr-cond')) q('.tr-cond').onchange = e => {
      tr(i).condition = e.target.value;
      if (e.target.value === 'stress') { delete tr(i).duration;   tr(i).threshold = tr(i).threshold ?? 10; }
      else                             { delete tr(i).threshold; tr(i).duration   = tr(i).duration   ?? 60; }
      rebuildCondRow(rowEl, i); dirty = true;
    };
    if (q('.tr-threshold')) q('.tr-threshold').oninput = e => { tr(i).threshold = parseFloat(e.target.value); dirty = true; };
    if (q('.tr-duration'))  q('.tr-duration').oninput  = e => { tr(i).duration  = parseFloat(e.target.value); dirty = true; };
    if (q('.tr-target'))    q('.tr-target').oninput    = e => {
      const parts = e.target.value.split(',').map(s => s.trim()).filter(Boolean);
      tr(i).target = parts.length === 1 ? parts[0] : parts;
      dirty = true;
    };
    if (q('.tr-xfade'))     q('.tr-xfade').oninput     = e => { tr(i).transitionDuration = parseFloat(e.target.value); dirty = true; };
  };

  el.querySelectorAll('.tr-row').forEach(rowEl => wireRow(rowEl, parseInt(rowEl.dataset.i)));

  el.querySelectorAll('.tr-del').forEach(btn => {
    btn.onclick = e => {
      p.transitions.splice(parseInt(e.target.dataset.i), 1);
      dirty = true;
      renderTransitionsList();
    };
  });

  document.getElementById('tr-add-btn').onclick = () => {
    p.transitions.push({ condition: 'time', duration: 60, target: '', transitionDuration: 0 });
    dirty = true;
    renderTransitionsList();
  };
}

// ─── Serialise back into settings.presets[currentPreset] ────────────────────
function serializePreset() {
  if (!editor || !currentPreset) return;
  const p = settings.presets[currentPreset];
  const data = editor.export().drawflow.Home.data;

  // -- Param nodes → scalar preset keys
  for (const id in data) {
    const d = data[id].data || {};
    if (d.kind === 'param' && d.name) {
      const u = uiSchema[d.name];
      let v = d.value;
      if (v === null || v === undefined || v === '') continue;
      if (u && u.type === 'int') v = Math.round(Number(v));
      else                       v = Number(v);
      p[d.name] = v;
    }
  }

  // -- LFO nodes → modLfo<i>Type/Rate/Static
  for (const id in data) {
    const d = data[id].data || {};
    if (d.kind === 'lfo' && typeof d.idx === 'number') {
      p[`modLfo${d.idx}Type`]   = parseInt(d.type ?? 0);
      p[`modLfo${d.idx}Rate`]   = parseFloat(d.rate ?? 1);
      p[`modLfo${d.idx}Static`] = parseFloat(d.static ?? 1);
    }
  }

  // -- OSC nodes → oscInputs[] (address + argIndex + default only; remap is per-route)
  const oscOut = [];
  for (const id in data) {
    const d = data[id].data || {};
    if (d.kind !== 'osc' || !d.address) continue;
    const entry = { address: d.address };
    const copyNum = k => { if (d[k] !== null && d[k] !== undefined && d[k] !== '') entry[k] = Number(d[k]); };
    copyNum('argIndex'); copyNum('default');
    oscOut.push(entry);
  }
  p.oscInputs = oscOut;

  // -- Connections → modRoutes[]
  const routes = [];
  for (const id in data) {
    const node = data[id];
    const targetName = connTarget(node.data || {});
    if (!targetName) continue;
    for (const input of Object.values(node.inputs || {})) {
      for (const conn of (input.connections || [])) {
        const src = (data[conn.node] || {}).data;
        if (!src) continue;
        const k = src.kind === 'osc' ? src.address : src.idx;
        const meta = routeMeta.get(routeKey(src.kind, k, targetName)) || { depth: 1.0, multiply: false, argIndex: 0 };
        const r = { target: targetName, depth: meta.depth, multiply: !!meta.multiply };
        if (src.kind === 'osc') { r.oscAddress = src.address; r.argIndex = meta.argIndex ?? 0; }
        else                    { r.lfo        = src.idx; }
        r.remapInMin   = meta.remapInMin   ?? 0;
        r.remapInMax   = meta.remapInMax   ?? 1;
        r.remapOutMin  = meta.remapOutMin  ?? 0;
        r.remapOutMax  = meta.remapOutMax  ?? 1;
        r.remapCurve   = meta.remapCurve   || 'linear';
        r.remapExponent = meta.remapExponent ?? 2;
        routes.push(r);
      }
    }
  }
  p.modRoutes = routes;
}

// ─── Sidebar buttons ────────────────────────────────────────────────────────
document.getElementById('add-osc-btn').onclick = () => {
  if (!currentPreset) return;
  const addr = prompt('OSC address (e.g. /leap/active/closest/dist)');
  if (!addr) return;
  const cfg = { address: addr };
  const id = editor.addNode('osc', 0, 1, 30, 30, 'osc',
    { kind: 'osc', ...cfg }, oscNodeHtml(cfg));
  nodes.osc[addr] = id;
  dirty = true;
};

document.getElementById('save-btn').onclick = saveSettings;
document.getElementById('reload-btn').onclick = () => {
  if (dirty && !confirm('discard unsaved changes?')) return;
  loadSettings();
};
window.addEventListener('beforeunload', e => { if (dirty) e.returnValue = 'Unsaved changes'; });

loadSettings();
