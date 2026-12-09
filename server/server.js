'use strict';
// Live Collab relay server. Zero dependencies, Node 16+.
// Run:  node server.js     (PORT=8080 by default)
// It only relays level edits, cursors and chat. It never talks to any GD server,
// so it works with official GD, RGDPS, and every other private server.

const http = require('http');
const crypto = require('crypto');

const PORT = +process.env.PORT || 8080;
const PROTO = 1;       // protocol this server speaks
const MIN_PROTO = 1;   // oldest client protocol still accepted
const MAX_BODY = 64 * 1024 * 1024;
const MAX_PLAYERS = +process.env.MAX_PLAYERS || 8;
const LOG_CAP = 20000;

const sessions = new Map(); // sid  -> session
const codes = new Map();    // code -> sid
const requests = new Map(); // rid  -> join request
const joinAttempts = new Map(); // ip -> {n, t}

const ALPHA = 'ABCDEFGHJKMNPQRSTUVWXYZ23456789';
const rnd = (n, a = ALPHA) => {
  const b = crypto.randomBytes(n);
  let s = '';
  for (let i = 0; i < n; i++) s += a[b[i] % a.length];
  return s;
};
const hex = (n) => crypto.randomBytes(n).toString('hex');
const clean = (n) => String(n || 'Player').replace(/[\u0000-\u001f]/g, '').slice(0, 20).trim() || 'Player';
const compat = (p) => Number.isInteger(p) && p >= MIN_PROTO;
const newCode = () => { let c; do { c = rnd(8); } while (codes.has(c)); return c; };

function newPlayer(s, name, host) {
  const cid = 'p' + (++s.n);
  const p = { cid, key: hex(16), name: clean(name), host, canEdit: true, col: (s.n - 1) % 8,
              mail: [], pres: null, presAt: 0, last: Date.now() };
  s.players.set(cid, p);
  return p;
}

function push(s, ev) {
  ev.q = ++s.seq;
  s.log.push(ev);
  if (s.log.length > LOG_CAP) { s.log.splice(0, 5000); s.base += 5000; }
}

function closeSession(s) {
  sessions.delete(s.id);
  codes.delete(s.code);
}

// ───────── handlers ─────────

function create(b) {
  if (!compat(b.proto)) return { error: `Your Live Collab version is too old for this server (needs protocol ${MIN_PROTO}+)` };
  const s = { id: hex(8), n: 0, players: new Map(), log: [], base: 0, seq: 0, snapQueue: [],
              settings: { gda: true, locked: false, max: MAX_PLAYERS }, code: newCode(), created: Date.now() };
  const h = newPlayer(s, b.name, true);
  sessions.set(s.id, s);
  codes.set(s.code, s.id);
  return { sid: s.id, cid: h.cid, key: h.key, code: s.code, proto: PROTO };
}

function join(b, req) {
  const ip = (req.headers['x-forwarded-for'] || req.socket.remoteAddress || '?').toString().split(',')[0].trim();
  const a = joinAttempts.get(ip) || { n: 0, t: Date.now() };
  if (Date.now() - a.t > 60000) { a.n = 0; a.t = Date.now(); }
  if (++a.n > 20) return { error: 'Too many attempts, wait a minute' };
  joinAttempts.set(ip, a);

  if (!compat(b.proto)) return { error: `Your Live Collab version is too old for this server (needs protocol ${MIN_PROTO}+)` };
  const code = String(b.code || '').toUpperCase().replace(/[^A-Z0-9]/g, '');
  const s = sessions.get(codes.get(code));
  if (!s) return { error: 'Invalid or expired code' };
  if (s.settings.locked) return { error: 'The host has locked joining' };
  if (s.players.size >= s.settings.max) return { error: 'Session is full' };
  const rid = hex(12);
  requests.set(rid, { rid, sid: s.id, name: clean(b.name), status: 'pending', t: Date.now() });
  return { rid };
}

function joinstatus(b) {
  const r = requests.get(b.rid);
  if (!r) return { status: 'expired' };
  if (r.status === 'accepted') {
    requests.delete(r.rid);
    const s = sessions.get(r.sid);
    const host = s && [...s.players.values()].find((p) => p.host);
    return { status: 'accepted', sid: r.sid, cid: r.cid, key: r.key, seq: r.seq, host: host ? host.name : 'Host' };
  }
  if (r.status === 'denied') { requests.delete(r.rid); return { status: 'denied' }; }
  return { status: 'pending' };
}

function handleOp(s, p, op) {
  if (!op || typeof op !== 'object') return;
  switch (op.t) {
    case 'place':
    case 'upd':
      if (!p.canEdit || typeof op.id !== 'string' || typeof op.s !== 'string' || op.s.length > 20000) return;
      push(s, { t: op.t, id: op.id, s: op.s, c: p.cid });
      break;
    case 'del':
      if (!p.canEdit || typeof op.id !== 'string') return;
      if (!p.host && !s.settings.gda && op.id.split('-')[0] !== p.cid) return;
      push(s, { t: 'del', id: op.id, c: p.cid });
      break;
    case 'chat': {
      const m = String(op.m || '').slice(0, 200);
      if (m) push(s, { t: 'chat', m, n: p.name, col: p.col, c: p.cid });
      break;
    }
    case 'snap': {
      if (!p.host) return;
      const t = s.players.get(op.to);
      if (t) t.mail.push({ t: 'snap', ids: op.ids, s: op.s, hdr: op.hdr });
      break;
    }
    default: break; // unknown op from a newer client: ignore (forward compatibility)
  }
}

function roster(s, me) {
  const now = Date.now();
  return [...s.players.values()].filter((p) => p.cid !== me.cid).map((p) => ({
    cid: p.cid, name: p.name, col: p.col, host: p.host, edit: p.canEdit,
    pres: p.pres && now - p.presAt < 6000 ? p.pres : undefined,
  }));
}

function sync(b) {
  const s = sessions.get(b.sid);
  if (!s) return { error: 'closed' };
  const p = s.players.get(b.cid);
  if (!p || p.key !== b.key) return { error: 'kicked' };
  p.last = Date.now();
  if (b.pres && typeof b.pres === 'object') { p.pres = b.pres; p.presAt = Date.now(); }
  for (const op of Array.isArray(b.out) ? b.out : []) handleOp(s, p, op);

  const since = Math.max(0, b.since | 0);
  const gap = since < s.base;
  const events = s.log.slice(Math.max(0, since - s.base)).filter((e) => e.c !== p.cid);
  const mail = p.mail; p.mail = [];
  const res = { seq: s.seq, gap, you: { edit: p.canEdit }, set: { gda: s.settings.gda, locked: s.settings.locked },
                players: roster(s, p), events, mail };
  if (p.host) {
    res.pending = [...requests.values()].filter((r) => r.sid === s.id && r.status === 'pending').map((r) => ({ rid: r.rid, name: r.name }));
    res.snapFor = s.snapQueue.splice(0);
  }
  return res;
}

function admin(b) {
  const s = sessions.get(b.sid);
  const p = s && s.players.get(b.cid);
  if (!p || p.key !== b.key || !p.host) return { error: 'not allowed' };
  switch (b.act) {
    case 'accept': {
      const r = requests.get(b.rid);
      if (!r || r.sid !== s.id || r.status !== 'pending') return { ok: false };
      if (s.players.size >= s.settings.max) { r.status = 'denied'; return { error: 'Session is full' }; }
      const pl = newPlayer(s, r.name, false);
      r.status = 'accepted'; r.cid = pl.cid; r.key = pl.key; r.seq = s.seq;
      s.snapQueue.push(pl.cid);
      break;
    }
    case 'deny': { const r = requests.get(b.rid); if (r && r.sid === s.id) r.status = 'denied'; break; }
    case 'kick': { const t = s.players.get(b.cid); if (t && !t.host) s.players.delete(t.cid); break; }
    case 'perm': { const t = s.players.get(b.cid); if (t && !t.host) t.canEdit = !!b.edit; break; }
    case 'setting': if (b.k === 'gda' || b.k === 'locked') s.settings[b.k] = !!b.v; break;
    case 'regen': codes.delete(s.code); s.code = newCode(); codes.set(s.code, s.id); return { ok: true, code: s.code };
    case 'close': closeSession(s); break;
    default: break;
  }
  return { ok: true };
}

function leave(b) {
  const s = sessions.get(b.sid);
  const p = s && s.players.get(b.cid);
  if (!p || p.key !== b.key) return { ok: true };
  if (p.host) closeSession(s); else s.players.delete(p.cid);
  return { ok: true };
}

const routes = { '/v1/create': create, '/v1/join': join, '/v1/joinstatus': joinstatus,
                 '/v1/sync': sync, '/v1/admin': admin, '/v1/leave': leave };

// ───────── http ─────────

function send(res, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(200, { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body) });
  res.end(body);
}

http.createServer((req, res) => {
  const url = req.url.split('?')[0];
  if (req.method === 'GET') return send(res, { ok: true, name: 'live-collab-relay', proto: PROTO, minProto: MIN_PROTO });
  if (req.method !== 'POST' || !routes[url]) { res.writeHead(404); return res.end(); }

  let size = 0;
  const chunks = [];
  req.on('data', (c) => {
    size += c.length;
    if (size > MAX_BODY) { req.destroy(); return; }
    chunks.push(c);
  });
  req.on('end', () => {
    let b;
    try { b = JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}'); } catch { return send(res, { error: 'Bad JSON' }); }
    let out;
    try { out = routes[url](b, req); } catch (e) { console.error(e); out = { error: 'Server error' }; }
    send(res, out);
  });
}).listen(PORT, () => console.log(`Live Collab relay listening on :${PORT} (proto ${PROTO}, min ${MIN_PROTO})`));

// ───────── cleanup ─────────
setInterval(() => {
  const now = Date.now();
  for (const s of [...sessions.values()]) {
    const host = [...s.players.values()].find((p) => p.host);
    if (!host || now - host.last > 90000) { closeSession(s); continue; }
    for (const p of [...s.players.values()]) if (!p.host && now - p.last > 45000) s.players.delete(p.cid);
  }
  for (const r of [...requests.values()]) if (now - r.t > 5 * 60000) requests.delete(r.rid);
  for (const [ip, a] of [...joinAttempts]) if (now - a.t > 120000) joinAttempts.delete(ip);
}, 15000);
