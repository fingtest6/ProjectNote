import crypto from 'node:crypto';
import {
  createCsrfToken,
  createPenaltyCookieValue,
  createSessionToken,
  getSecurityKeys,
  parsePenaltyCookieValue,
  verifyCsrfToken,
  verifyLoginPassword,
  verifySessionToken,
  verifySyncHmacHeaders,
} from './security/crypto.js';
import {
  detectSafeImageFormat,
  generateNoteId,
  hasForbiddenControlChars,
  MAX_ASSET_BYTES,
  MAX_AUTH_BYTES,
  MAX_NOTE_BYTES,
  MAX_SYNC_PUSH_BYTES,
  safeJsonParse,
  sha1Hex,
  validateAssetName,
  validateNoteContent,
  validateNoteId,
  validateProjectName,
} from './security/validate.js';
import { getStorage } from './storage/index.js';

const COOKIE_SESSION = 'pn_session';
const COOKIE_RATE_LIMIT = 'pn_rl';
const MAX_PULL_BATCH = 50;
const MAX_PUSH_BATCH = 30;

function setSecurityHeaders(res, { cacheControl = 'no-store' } = {}) {
  res.setHeader('X-Content-Type-Options', 'nosniff');
  res.setHeader('X-Frame-Options', 'DENY');
  res.setHeader('Referrer-Policy', 'no-referrer');
  res.setHeader('Permissions-Policy', 'camera=(), microphone=(), geolocation=()');
  res.setHeader('Cross-Origin-Opener-Policy', 'same-origin');
  res.setHeader('Cross-Origin-Resource-Policy', 'same-origin');
  res.setHeader(
    'Content-Security-Policy',
    "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; font-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'"
  );
  if (cacheControl) {
    res.setHeader('Cache-Control', cacheControl);
  }
}

function sendJson(res, status, data, extraHeaders = {}) {
  setSecurityHeaders(res, { cacheControl: 'no-store' });
  const payload = JSON.stringify(data);
  res.statusCode = status;
  res.setHeader('Content-Type', 'application/json; charset=utf-8');
  for (const [k, v] of Object.entries(extraHeaders)) {
    res.setHeader(k, v);
  }
  res.end(payload);
}

function sendBinary(res, status, buffer, contentType, extraHeaders = {}) {
  setSecurityHeaders(res, { cacheControl: 'private, max-age=3600' });
  res.setHeader('Content-Security-Policy', "default-src 'none'; sandbox");
  res.statusCode = status;
  res.setHeader('Content-Type', contentType);
  res.setHeader('Content-Length', String(buffer.length));
  for (const [k, v] of Object.entries(extraHeaders)) {
    res.setHeader(k, v);
  }
  res.end(buffer);
}

function parseCookies(req) {
  const raw = String(req.headers?.cookie || '');
  const out = Object.create(null);
  if (!raw || raw.length > 8192) return out;
  for (const pair of raw.split(';')) {
    const idx = pair.indexOf('=');
    if (idx <= 0) continue;
    const key = pair.slice(0, idx).trim();
    const val = pair.slice(idx + 1).trim();
    if (key && key !== '__proto__' && key !== 'constructor' && key !== 'prototype') {
      try {
        out[key] = decodeURIComponent(val);
      } catch {
        out[key] = val;
      }
    }
  }
  return out;
}

function isHttpsRequest(req, env) {
  if (env.VERCEL === '1') return true;
  if (req.socket?.encrypted) return true;
  const proto = String(req.headers?.['x-forwarded-proto'] || '').split(',')[0].trim().toLowerCase();
  return proto === 'https';
}

function formatCookie(name, value, { maxAgeSec, httpOnly = true, secure = false, sameSite = 'Strict', path = '/' } = {}) {
  const parts = [`${name}=${encodeURIComponent(value)}`, `Path=${path}`, `SameSite=${sameSite}`];
  if (typeof maxAgeSec === 'number') {
    parts.push(`Max-Age=${Math.max(0, Math.floor(maxAgeSec))}`);
  }
  if (httpOnly) parts.push('HttpOnly');
  if (secure) parts.push('Secure');
  return parts.join('; ');
}

function appendSetCookie(res, cookieStr) {
  const prev = res.getHeader('Set-Cookie');
  if (!prev) {
    res.setHeader('Set-Cookie', [cookieStr]);
  } else if (Array.isArray(prev)) {
    res.setHeader('Set-Cookie', [...prev, cookieStr]);
  } else {
    res.setHeader('Set-Cookie', [String(prev), cookieStr]);
  }
}

function getClientIpHash(req, env, keys) {
  let rawIp = '';
  if (env.VERCEL === '1') {
    rawIp =
      String(req.headers?.['x-vercel-forwarded-for'] || '').split(',')[0].trim() ||
      String(req.headers?.['x-real-ip'] || '').trim();
  } else {
    rawIp = String(req.socket?.remoteAddress || 'local');
  }
  if (!rawIp) rawIp = 'unknown';
  return crypto.createHmac('sha256', keys.sessionKey).update(`ip|${rawIp}`).digest('hex').slice(0, 32);
}

function checkSameOriginRequest(req, env) {
  const secFetch = String(req.headers?.['sec-fetch-site'] || '').trim().toLowerCase();
  if (secFetch && secFetch !== 'same-origin' && secFetch !== 'same-site' && secFetch !== 'none') {
    return false;
  }
  const hostHdr = env.VERCEL === '1'
    ? (req.headers?.['x-forwarded-host'] || req.headers?.host || '')
    : (req.headers?.host || '');
  const host = String(hostHdr).split(',')[0].trim().toLowerCase();
  const origin = String(req.headers?.origin || '').trim();
  if (origin) {
    if (origin === 'null') return false;
    try {
      const parsed = new URL(origin);
      return parsed.host.toLowerCase() === host;
    } catch {
      return false;
    }
  }
  const referer = String(req.headers?.referer || '').trim();
  if (referer) {
    try {
      const parsed = new URL(referer);
      return parsed.host.toLowerCase() === host;
    } catch {
      return false;
    }
  }
  return true;
}

async function readRawBody(req, maxBytes) {
  if (Buffer.isBuffer(req.body)) {
    if (req.body.length > maxBytes) throw new Error('payload_too_large');
    return req.body;
  }
  if (typeof req.body === 'string') {
    const buf = Buffer.from(req.body, 'utf8');
    if (buf.length > maxBytes) throw new Error('payload_too_large');
    return buf;
  }

  return new Promise((resolve, reject) => {
    const chunks = [];
    let total = 0;
    let settled = false;
    const onData = (chunk) => {
      if (settled) return;
      const b = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk);
      total += b.length;
      if (total > maxBytes) {
        settled = true;
        req.destroy?.();
        reject(new Error('payload_too_large'));
        return;
      }
      chunks.push(b);
    };
    const onEnd = () => {
      if (settled) return;
      settled = true;
      resolve(Buffer.concat(chunks));
    };
    const onErr = (err) => {
      if (settled) return;
      settled = true;
      reject(err);
    };
    req.on('data', onData);
    req.on('end', onEnd);
    req.on('error', onErr);
  });
}

function parseRequestTarget(req) {
  const rawUrl = String(req.url || '/');
  if (rawUrl.includes('\0')) return null;
  let parsed;
  try {
    parsed = new URL(rawUrl, 'http://localhost');
  } catch {
    return null;
  }

  let pathname = parsed.pathname;
  if ((pathname === '/api/index' || pathname === '/api/index.js') && parsed.searchParams.has('__route')) {
    const route = parsed.searchParams.get('__route') || '';
    pathname = '/api/' + route.replace(/^\/+/, '');
    parsed.searchParams.delete('__route');
  }

  try {
    const decoded = decodeURIComponent(pathname);
    if (hasForbiddenControlChars(decoded) || decoded.includes('..') || decoded.includes('\\')) {
      return null;
    }
    pathname = decoded.replace(/\/+$/, '') || '/';
  } catch {
    return null;
  }

  return {
    pathname,
    searchParams: parsed.searchParams,
  };
}

function delayMs(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

export function createApiHandler({ env = process.env, storageOverride = null } = {}) {
  return async function handleApiRequest(req, res) {
    const method = String(req.method || 'GET').toUpperCase();
    if (!['GET', 'POST', 'PUT', 'DELETE', 'HEAD'].includes(method)) {
      return sendJson(res, 405, { error: 'method_not_allowed' });
    }

    const target = parseRequestTarget(req);
    if (!target) {
      return sendJson(res, 400, { error: 'invalid_request_path' });
    }

    const keys = getSecurityKeys(env);
    let store = null;
    if (keys) {
      store = storageOverride || getStorage(keys, env);
    }

    if (target.pathname === '/api/health' && method === 'GET') {
      return sendJson(res, 200, {
        ok: true,
        configured: Boolean(keys && store),
        driver: store ? store.driverName : 'unconfigured',
      });
    }

    if (!keys) {
      return sendJson(res, 503, {
        error: 'server_password_not_configured',
        message: '请在环境变量中设置 APP_PASSWORD（或 APP_PASSWORD_HASH）后重新部署。',
      });
    }
    if (!store) {
      return sendJson(res, 503, {
        error: 'storage_not_configured',
        message: '请在 Vercel 项目中绑定 Vercel Blob、Neon Postgres 或 Upstash Redis 存储。',
      });
    }

    const cookies = parseCookies(req);
    const https = isHttpsRequest(req, env);
    const ipHash = getClientIpHash(req, env, keys);

    // ------------------------------------------------------------------------
    // Auth endpoints
    // ------------------------------------------------------------------------
    if (target.pathname === '/api/auth/status' && method === 'GET') {
      const session = verifySessionToken(cookies[COOKIE_SESSION], keys);
      if (!session) {
        return sendJson(res, 200, { authenticated: false, driver: store.driverName });
      }
      return sendJson(res, 200, {
        authenticated: true,
        csrfToken: createCsrfToken(session.sid, keys),
        expMs: session.exp,
        driver: store.driverName,
      });
    }

    if (target.pathname === '/api/auth/login' && method === 'POST') {
      if (!checkSameOriginRequest(req, env)) {
        return sendJson(res, 403, { error: 'forbidden_origin' });
      }

      const nowMs = Date.now();
      const [ipRl, globalRl] = await Promise.all([
        store.checkRateLimit(`ip:${ipHash}`, nowMs),
        store.checkRateLimit('global:login', nowMs),
      ]);
      const cookieRl = parsePenaltyCookieValue(keys, cookies[COOKIE_RATE_LIMIT]);
      const cookieWaitSec =
        cookieRl && cookieRl.until > nowMs ? Math.ceil((cookieRl.until - nowMs) / 1000) : 0;
      const retryAfterSec = Math.max(ipRl.retryAfterSec, globalRl.retryAfterSec, cookieWaitSec);
      if (retryAfterSec > 0) {
        return sendJson(
          res,
          429,
          { error: 'too_many_attempts', retryAfterSec },
          { 'Retry-After': String(retryAfterSec) }
        );
      }

      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_AUTH_BYTES);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }

      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
      if (!parsed.ok || typeof parsed.value.password !== 'string') {
        return sendJson(res, 400, { error: 'invalid_login_payload' });
      }

      const validPwd = verifyLoginPassword(parsed.value.password, keys);
      if (!validPwd) {
        const [recIp, recGlobal] = await Promise.all([
          store.recordAuthFailure(`ip:${ipHash}`, nowMs),
          store.recordAuthFailure('global:login', nowMs),
        ]);
        const nextFails = Math.max(recIp.failCount || 1, (cookieRl?.fails || 0) + 1);
        const lockMs = nextFails >= 12 ? 15 * 60_000 : nextFails >= 8 ? 5 * 60_000 : nextFails >= 5 ? 60_000 : 0;
        const lockUntil = Math.max(recIp.lockUntilMs || 0, recGlobal.lockUntilMs || 0, lockMs ? nowMs + lockMs : 0);
        const penaltyVal = createPenaltyCookieValue(keys, { fails: nextFails, until: lockUntil });
        appendSetCookie(
          res,
          formatCookie(COOKIE_RATE_LIMIT, penaltyVal, { maxAgeSec: 1800, httpOnly: true, secure: https })
        );
        await delayMs(140);
        const waitSec = lockUntil > nowMs ? Math.ceil((lockUntil - nowMs) / 1000) : 0;
        return sendJson(res, 401, {
          error: 'invalid_password',
          retryAfterSec: waitSec,
        });
      }

      await Promise.all([
        store.clearAuthFailures(`ip:${ipHash}`),
        store.clearAuthFailures('global:login'),
      ]);
      const session = createSessionToken(keys, nowMs);
      const csrfToken = createCsrfToken(session.sid, keys);
      appendSetCookie(
        res,
        formatCookie(COOKIE_SESSION, session.token, {
          maxAgeSec: keys.sessionTtlSec,
          httpOnly: true,
          secure: https,
          sameSite: 'Strict',
        })
      );
      appendSetCookie(
        res,
        formatCookie(COOKIE_RATE_LIMIT, '', { maxAgeSec: 0, httpOnly: true, secure: https })
      );
      return sendJson(res, 200, {
        authenticated: true,
        csrfToken,
        expMs: session.expMs,
        driver: store.driverName,
      });
    }

    if (target.pathname === '/api/auth/logout' && method === 'POST') {
      if (!checkSameOriginRequest(req, env)) {
        return sendJson(res, 403, { error: 'forbidden_origin' });
      }
      const session = verifySessionToken(cookies[COOKIE_SESSION], keys);
      if (session) {
        const csrfHeader = String(req.headers?.['x-csrf-token'] || '');
        if (!verifyCsrfToken(session.sid, csrfHeader, keys)) {
          return sendJson(res, 403, { error: 'invalid_csrf_token' });
        }
      }
      appendSetCookie(
        res,
        formatCookie(COOKIE_SESSION, '', { maxAgeSec: 0, httpOnly: true, secure: https })
      );
      return sendJson(res, 200, { ok: true });
    }

    // ------------------------------------------------------------------------
    // Native Client Sync API (/api/sync/*) — HMAC-SHA256 + Missing-Only / No Delete
    // ------------------------------------------------------------------------
    if (target.pathname.startsWith('/api/sync/')) {
      const nowMs = Date.now();
      const rl = await store.checkRateLimit(`sync:${ipHash}`, nowMs);
      if (!rl.allowed) {
        return sendJson(
          res,
          429,
          { error: 'sync_rate_limited', retryAfterSec: rl.retryAfterSec },
          { 'Retry-After': String(rl.retryAfterSec) }
        );
      }

      const maxSyncBytes = target.pathname === '/api/sync/asset/put' ? MAX_ASSET_BYTES : MAX_SYNC_PUSH_BYTES;
      let rawBody;
      try {
        rawBody = await readRawBody(req, maxSyncBytes);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }

      const hmacCheck = verifySyncHmacHeaders({
        syncKey: keys.syncKey,
        tsHeader: req.headers?.['x-pn-ts'],
        nonceHeader: req.headers?.['x-pn-nonce'],
        sigHeader: req.headers?.['x-pn-sig'],
        method,
        path: target.pathname,
        rawBody,
        nowSec: Math.floor(nowMs / 1000),
      });

      if (!hmacCheck.ok) {
        await store.recordAuthFailure(`sync:${ipHash}`, nowMs);
        return sendJson(
          res,
          401,
          { error: hmacCheck.error, serverTimeMs: nowMs },
          { 'X-PN-Server-Time': String(nowMs) }
        );
      }

      const fresh = await store.recordReplayNonceIfFresh(hmacCheck.nonce, (hmacCheck.ts + 180) * 1000, nowMs);
      if (!fresh) {
        return sendJson(res, 401, { error: 'replayed_nonce' });
      }
      await store.clearAuthFailures(`sync:${ipHash}`);

      if (target.pathname === '/api/sync/manifest' && method === 'GET') {
        const [projects, summaries, assets] = await Promise.all([
          store.listProjects(),
          store.listNoteSummaries(),
          store.listAssets(),
        ]);
        return sendJson(res, 200, {
          projects: projects.map((p) => p.name),
          notes: summaries.map((n) => ({
            project: n.project,
            noteId: n.noteId,
            updatedMs: n.updatedMs,
            pinned: n.pinned,
            sha1: n.sha1,
            assets: n.assets,
          })),
          assets,
          serverTimeMs: nowMs,
        });
      }

      if (target.pathname === '/api/sync/pull' && method === 'POST') {
        const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_SYNC_PUSH_BYTES });
        if (!parsed.ok || !Array.isArray(parsed.value.items)) {
          return sendJson(res, 400, { error: 'invalid_pull_payload' });
        }
        const items = parsed.value.items.slice(0, MAX_PULL_BATCH);
        const notes = [];
        for (const item of items) {
          if (!item || typeof item !== 'object') continue;
          const pCheck = validateProjectName(item.project);
          const idCheck = validateNoteId(item.noteId);
          if (!pCheck.ok || !idCheck.ok) continue;
          const note = await store.getNote(pCheck.value, idCheck.value);
          if (note) {
            notes.push({
              project: note.project,
              noteId: note.noteId,
              content: note.content,
              updatedMs: note.updatedMs,
              pinned: note.pinned,
            });
          }
        }
        return sendJson(res, 200, { notes });
      }

      if (target.pathname === '/api/sync/push' && method === 'POST') {
        const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_SYNC_PUSH_BYTES });
        if (!parsed.ok || !Array.isArray(parsed.value.notes)) {
          return sendJson(res, 400, { error: 'invalid_push_payload' });
        }
        if (parsed.value.notes.length > MAX_PUSH_BATCH) {
          return sendJson(res, 400, { error: 'batch_limit_exceeded' });
        }
        const inserted = [];
        const skipped = [];
        const rejected = [];

        for (const item of parsed.value.notes) {
          if (!item || typeof item !== 'object') {
            rejected.push({ error: 'invalid_item' });
            continue;
          }
          const pCheck = validateProjectName(item.project);
          const idCheck = validateNoteId(item.noteId);
          const cCheck = validateNoteContent(item.content);
          if (!pCheck.ok || !idCheck.ok || !cCheck.ok) {
            rejected.push({
              project: String(item.project || '').slice(0, 64),
              noteId: String(item.noteId || '').slice(0, 80),
              error: pCheck.ok ? (idCheck.ok ? cCheck.error : idCheck.error) : pCheck.error,
            });
            continue;
          }
          const resIns = await store.insertMissingNote({
            project: pCheck.value,
            noteId: idCheck.value,
            content: cCheck.value,
            pinned: Boolean(item.pinned),
            updatedMs: Number(item.updatedMs) > 0 ? Number(item.updatedMs) : Date.now(),
          });
          if (resIns.status === 'inserted') {
            inserted.push({ project: pCheck.value, noteId: idCheck.value });
          } else {
            skipped.push({ project: pCheck.value, noteId: idCheck.value });
          }
        }
        return sendJson(res, 200, { inserted, skipped, rejected });
      }

      if (target.pathname === '/api/sync/asset/get' && method === 'POST') {
        const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
        if (!parsed.ok) return sendJson(res, 400, { error: 'invalid_asset_query' });
        const c = validateAssetName(parsed.value.assetName);
        if (!c.ok) return sendJson(res, 400, { error: c.error });
        const asset = await store.getAsset(c.value);
        if (!asset) return sendJson(res, 404, { error: 'asset_not_found' });
        return sendBinary(res, 200, asset.buffer, asset.mime, {
          'X-PN-Asset-Name': asset.name,
          'X-PN-Asset-Sha1': sha1Hex(asset.buffer),
        });
      }

      if (target.pathname === '/api/sync/asset/put' && method === 'POST') {
        const nameCheck = validateAssetName(String(req.headers?.['x-pn-asset-name'] || ''));
        if (!nameCheck.ok) return sendJson(res, 400, { error: nameCheck.error });
        const fmt = detectSafeImageFormat(rawBody);
        if (!fmt) return sendJson(res, 400, { error: 'invalid_image_binary' });
        const actualSha1 = sha1Hex(rawBody);
        const expectedStem = nameCheck.value.split('.')[0];
        if (!actualSha1.startsWith(expectedStem)) {
          return sendJson(res, 400, { error: 'asset_hash_mismatch' });
        }
        const saved = await store.saveAssetIfMissing(nameCheck.value, rawBody);
        return sendJson(res, 200, saved);
      }

      return sendJson(res, 404, { error: 'sync_endpoint_not_found' });
    }

    // ------------------------------------------------------------------------
    // Browser Session Required + CSRF Required on Mutations
    // ------------------------------------------------------------------------
    const session = verifySessionToken(cookies[COOKIE_SESSION], keys);
    if (!session) {
      return sendJson(res, 401, { error: 'unauthorized' });
    }

    if (method !== 'GET' && method !== 'HEAD') {
      if (!checkSameOriginRequest(req, env)) {
        return sendJson(res, 403, { error: 'forbidden_origin' });
      }
      const csrfHeader = String(req.headers?.['x-csrf-token'] || '');
      if (!verifyCsrfToken(session.sid, csrfHeader, keys)) {
        return sendJson(res, 403, { error: 'invalid_csrf_token' });
      }
    }

    // Asset Serving (GET /api/assets/<name>)
    if (target.pathname.startsWith('/api/assets/') && method === 'GET') {
      const rawName = target.pathname.slice('/api/assets/'.length);
      const nameCheck = validateAssetName(rawName);
      if (!nameCheck.ok) {
        return sendJson(res, 400, { error: nameCheck.error });
      }
      const asset = await store.getAsset(nameCheck.value);
      if (!asset) {
        return sendJson(res, 404, { error: 'asset_not_found' });
      }
      return sendBinary(res, 200, asset.buffer, asset.mime);
    }

    // Asset Upload (POST /api/assets)
    if (target.pathname === '/api/assets' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_ASSET_BYTES + 64 * 1024);
      } catch {
        return sendJson(res, 413, { error: 'asset_too_large' });
      }
      const ctype = String(req.headers?.['content-type'] || '').toLowerCase();
      let imgBuf = rawBody;
      if (ctype.includes('application/json')) {
        const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_ASSET_BYTES + 64 * 1024 });
        if (!parsed.ok || typeof parsed.value.base64 !== 'string') {
          return sendJson(res, 400, { error: 'invalid_asset_json' });
        }
        imgBuf = Buffer.from(parsed.value.base64, 'base64');
      }
      const fmt = detectSafeImageFormat(imgBuf);
      if (!fmt) {
        return sendJson(res, 400, { error: 'unsupported_or_unsafe_image' });
      }
      const canonicalName = `${sha1Hex(imgBuf).slice(0, 16)}.${fmt.ext}`;
      const resSave = await store.saveAssetIfMissing(canonicalName, imgBuf);
      return sendJson(res, 201, {
        assetName: resSave.name,
        relPath: `assets/${resSave.name}`,
        url: `/api/assets/${resSave.name}`,
        mime: resSave.mime,
      });
    }

    // Projects CRUD
    if (target.pathname === '/api/projects' && method === 'GET') {
      const projects = await store.listProjects();
      return sendJson(res, 200, { projects });
    }

    if (target.pathname === '/api/projects' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_AUTH_BYTES);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }
      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
      if (!parsed.ok) return sendJson(res, 400, { error: parsed.error });
      const pCheck = validateProjectName(parsed.value.name);
      if (!pCheck.ok) return sendJson(res, 400, { error: pCheck.error });
      const project = await store.createProject(pCheck.value);
      return sendJson(res, 201, { project });
    }

    if (target.pathname === '/api/projects/rename' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_AUTH_BYTES);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }
      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
      if (!parsed.ok) return sendJson(res, 400, { error: parsed.error });
      const oldCheck = validateProjectName(parsed.value.oldName);
      const newCheck = validateProjectName(parsed.value.newName);
      if (!oldCheck.ok || !newCheck.ok) {
        return sendJson(res, 400, { error: 'invalid_project_name' });
      }
      try {
        const renamed = await store.renameProject(oldCheck.value, newCheck.value);
        if (!renamed) return sendJson(res, 404, { error: 'project_not_found' });
        return sendJson(res, 200, { ok: true, name: newCheck.value });
      } catch (err) {
        if (err?.message === 'target_project_exists') {
          return sendJson(res, 409, { error: 'target_project_exists' });
        }
        throw err;
      }
    }

    if (target.pathname === '/api/projects' && method === 'DELETE') {
      const pCheck = validateProjectName(target.searchParams.get('name'));
      if (!pCheck.ok) return sendJson(res, 400, { error: pCheck.error });
      await store.deleteProject(pCheck.value);
      return sendJson(res, 200, { ok: true, webOnlyDelete: true });
    }

    // Notes CRUD
    if (target.pathname === '/api/notes' && method === 'GET') {
      const projParam = target.searchParams.get('project');
      let cleanProj = '';
      if (projParam !== null && projParam !== '') {
        const pCheck = validateProjectName(projParam);
        if (!pCheck.ok) return sendJson(res, 400, { error: pCheck.error });
        cleanProj = pCheck.value;
      }
      const notes = await store.listNoteSummaries(cleanProj);
      return sendJson(res, 200, { notes });
    }

    if (target.pathname === '/api/note' && method === 'GET') {
      const pCheck = validateProjectName(target.searchParams.get('project'));
      const idCheck = validateNoteId(target.searchParams.get('noteId'));
      if (!pCheck.ok || !idCheck.ok) {
        return sendJson(res, 400, { error: !pCheck.ok ? pCheck.error : idCheck.error });
      }
      const note = await store.getNote(pCheck.value, idCheck.value);
      if (!note) return sendJson(res, 404, { error: 'note_not_found' });
      return sendJson(res, 200, { note });
    }

    if (target.pathname === '/api/note' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_NOTE_BYTES + 16 * 1024);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }
      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_NOTE_BYTES + 16 * 1024 });
      if (!parsed.ok) return sendJson(res, 400, { error: parsed.error });

      const pCheck = validateProjectName(parsed.value.project);
      if (!pCheck.ok) return sendJson(res, 400, { error: pCheck.error });

      let noteId = '';
      if (parsed.value.noteId === undefined || parsed.value.noteId === null || parsed.value.noteId === '') {
        noteId = generateNoteId();
      } else {
        const idCheck = validateNoteId(parsed.value.noteId);
        if (!idCheck.ok) return sendJson(res, 400, { error: idCheck.error });
        noteId = idCheck.value;
      }

      const cCheck = validateNoteContent(parsed.value.content ?? '');
      if (!cCheck.ok) return sendJson(res, 400, { error: cCheck.error });

      const saved = await store.upsertNote({
        project: pCheck.value,
        noteId,
        content: cCheck.value,
        pinned: Boolean(parsed.value.pinned),
        updatedMs: Date.now(),
      });
      return sendJson(res, 200, { note: saved });
    }

    if (target.pathname === '/api/note/pin' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_AUTH_BYTES);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }
      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
      if (!parsed.ok || typeof parsed.value.pinned !== 'boolean') {
        return sendJson(res, 400, { error: 'invalid_pin_payload' });
      }
      const pCheck = validateProjectName(parsed.value.project);
      const idCheck = validateNoteId(parsed.value.noteId);
      if (!pCheck.ok || !idCheck.ok) {
        return sendJson(res, 400, { error: !pCheck.ok ? pCheck.error : idCheck.error });
      }
      const updated = await store.setNotePinned(pCheck.value, idCheck.value, parsed.value.pinned);
      if (!updated) return sendJson(res, 404, { error: 'note_not_found' });
      return sendJson(res, 200, { note: updated });
    }

    if (target.pathname === '/api/note/toggle-todo' && method === 'POST') {
      let rawBody;
      try {
        rawBody = await readRawBody(req, MAX_AUTH_BYTES);
      } catch {
        return sendJson(res, 413, { error: 'payload_too_large' });
      }
      const parsed = safeJsonParse(rawBody.toString('utf8'), { maxBytes: MAX_AUTH_BYTES });
      if (!parsed.ok || !Number.isInteger(parsed.value.lineIndex) || parsed.value.lineIndex < 0) {
        return sendJson(res, 400, { error: 'invalid_todo_payload' });
      }
      const pCheck = validateProjectName(parsed.value.project);
      const idCheck = validateNoteId(parsed.value.noteId);
      if (!pCheck.ok || !idCheck.ok) {
        return sendJson(res, 400, { error: !pCheck.ok ? pCheck.error : idCheck.error });
      }
      const note = await store.getNote(pCheck.value, idCheck.value);
      if (!note) return sendJson(res, 404, { error: 'note_not_found' });

      const lines = note.content.split('\n');
      const idx = parsed.value.lineIndex;
      if (idx >= lines.length) return sendJson(res, 400, { error: 'line_out_of_range' });
      const m = /^(\s*[-*+]\s+\[)([\sxX])(\].*)$/.exec(lines[idx]);
      if (!m) return sendJson(res, 400, { error: 'not_a_todo_line' });
      const nextMark = m[2].toLowerCase() === 'x' ? ' ' : 'x';
      lines[idx] = `${m[1]}${nextMark}${m[3]}`;
      const updated = await store.upsertNote({
        project: note.project,
        noteId: note.noteId,
        content: lines.join('\n'),
        pinned: note.pinned,
        updatedMs: Date.now(),
      });
      return sendJson(res, 200, { note: updated });
    }

    if (target.pathname === '/api/note' && method === 'DELETE') {
      const pCheck = validateProjectName(target.searchParams.get('project'));
      const idCheck = validateNoteId(target.searchParams.get('noteId'));
      if (!pCheck.ok || !idCheck.ok) {
        return sendJson(res, 400, { error: !pCheck.ok ? pCheck.error : idCheck.error });
      }
      const deleted = await store.deleteNote(pCheck.value, idCheck.value);
      if (!deleted) return sendJson(res, 404, { error: 'note_not_found' });
      return sendJson(res, 200, { ok: true, webOnlyDelete: true });
    }

    return sendJson(res, 404, { error: 'not_found' });
  };
}
