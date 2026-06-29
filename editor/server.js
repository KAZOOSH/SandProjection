// Tiny HTTP server: serves /public and exposes GET/POST /settings.
// No dependencies — just Node's built-in http/fs/path modules.
const http = require('http');
const fs   = require('fs');
const path = require('path');

const SETTINGS_PATH = path.resolve(__dirname, '../bin/data/settings.json');
const PUBLIC_DIR    = path.join(__dirname, 'public');
const PORT          = 8080;

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js':   'application/javascript; charset=utf-8',
  '.css':  'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
};

function sendJson(res, code, obj) {
  res.writeHead(code, { 'Content-Type': 'application/json; charset=utf-8' });
  res.end(JSON.stringify(obj));
}

const server = http.createServer((req, res) => {
  // --- API: settings.json ---
  if (req.url === '/settings' && req.method === 'GET') {
    fs.readFile(SETTINGS_PATH, 'utf8', (err, data) => {
      if (err) return sendJson(res, 500, { error: err.message });
      res.writeHead(200, { 'Content-Type': 'application/json; charset=utf-8' });
      res.end(data);
    });
    return;
  }
  if (req.url === '/settings' && req.method === 'POST') {
    let body = '';
    req.on('data', chunk => { body += chunk; });
    req.on('end', () => {
      try {
        JSON.parse(body); // validate
      } catch (e) {
        return sendJson(res, 400, { error: 'Invalid JSON: ' + e.message });
      }
      // Write atomically: tmp file + rename
      const tmp = SETTINGS_PATH + '.tmp';
      fs.writeFile(tmp, body, err => {
        if (err) return sendJson(res, 500, { error: err.message });
        fs.rename(tmp, SETTINGS_PATH, err => {
          if (err) return sendJson(res, 500, { error: err.message });
          sendJson(res, 200, { ok: true });
        });
      });
    });
    return;
  }

  // --- Static files (under PUBLIC_DIR only — no path traversal) ---
  const urlPath  = req.url === '/' ? '/index.html' : req.url.split('?')[0];
  const safePath = path.normalize(path.join(PUBLIC_DIR, urlPath));
  if (!safePath.startsWith(PUBLIC_DIR)) {
    res.writeHead(403); res.end('Forbidden'); return;
  }
  fs.readFile(safePath, (err, data) => {
    if (err) { res.writeHead(404); res.end('Not found'); return; }
    const ext = path.extname(safePath);
    res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
    res.end(data);
  });
});

server.listen(PORT, () => {
  console.log(`Preset editor:  http://localhost:${PORT}`);
  console.log(`Editing file:   ${SETTINGS_PATH}`);
});
