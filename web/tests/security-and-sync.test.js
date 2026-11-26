import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { Readable } from 'node:stream';
import test from 'node:test';
import { renderSafeMarkdownHtml } from '../public/markdown.js';
import { createApiHandler } from '../src/app.js';
import { computeSyncSignatureHex, getSecurityKeys, hashPasswordScrypt } from '../src/security/crypto.js';
import { sha1Hex } from '../src/security/validate.js';
import { BlobStorage } from '../src/storage/blobStore.js';
import { detectStorageDriver } from '../src/storage/index.js';
import { LocalFileStorage } from '../src/storage/localStore.js';
import { UpstashStorage } from '../src/storage/upstashStore.js';

const TEST_PASSWORD = 'Tr0ub4dor&3-VeryStrongTestPassword!';

function makeMockBlobSdk({ storeAccess = 'private' } = {}) {
  const map = new Map(); // pathname -> { buf, contentType, etag, uploadedAt }
  let seq = 1;
  return {
    map,
    sdk: {
      async put(pathname, body, options) {
        if (options.access !== storeAccess) {
          const err = new Error(`Cannot use ${options.access} access on a ${storeAccess} store`);
          err.name = 'BlobAccessError';
          throw err;
        }
        if (options.allowOverwrite === false && map.has(pathname)) {
          throw new Error('Vercel Blob: This blob already exists');
        }
        const buf = Buffer.isBuffer(body) ? Buffer.from(body) : Buffer.from(body);
        const etag = `"etag-${seq++}"`;
        map.set(pathname, {
          buf,
          contentType: options.contentType || 'application/octet-stream',
          etag,
          uploadedAt: new Date(),
        });
        return {
          url: `https://mock.blob.local/${pathname}`,
          downloadUrl: `https://mock.blob.local/${pathname}?download=1`,
          pathname,
          contentType: options.contentType || 'application/octet-stream',
          contentDisposition: 'inline',
          etag,
        };
      },
      async get(pathname, options) {
        if (options.access !== storeAccess) {
          const err = new Error(`Cannot use ${options.access} access on a ${storeAccess} store`);
          err.name = 'BlobAccessError';
          throw err;
        }
        const item = map.get(pathname);
        if (!item) return null;
        const stream = new ReadableStream({
          start(controller) {
            controller.enqueue(new Uint8Array(item.buf));
            controller.close();
          },
        });
        return {
          statusCode: 200,
          stream,
          headers: new Headers(),
          blob: {
            url: `https://mock.blob.local/${pathname}`,
            downloadUrl: `https://mock.blob.local/${pathname}?download=1`,
            pathname,
            contentType: item.contentType,
            size: item.buf.length,
            contentDisposition: 'inline',
            cacheControl: 'no-cache',
            uploadedAt: item.uploadedAt,
            etag: item.etag,
          },
        };
      },
      async list({ prefix = '' } = {}) {
        const blobs = [];
        for (const [pathname, item] of map.entries()) {
          if (pathname.startsWith(prefix)) {
            blobs.push({
              url: `https://mock.blob.local/${pathname}`,
              downloadUrl: `https://mock.blob.local/${pathname}?download=1`,
              pathname,
              size: item.buf.length,
              uploadedAt: item.uploadedAt,
              etag: item.etag,
            });
          }
        }
        return { blobs, hasMore: false };
      },
      async del(pathOrList) {
        const list = Array.isArray(pathOrList) ? pathOrList : [pathOrList];
        for (const p of list) map.delete(p);
      },
    },
  };
}

async function invokeHandler(handler, urlPath, { method = 'GET', headers = {}, body = null } = {}) {
  const rawBuf = body === null
    ? Buffer.alloc(0)
    : Buffer.isBuffer(body)
      ? body
      : Buffer.from(String(body), 'utf8');

  const req = new Readable({
    read() {
      if (rawBuf.length > 0) this.push(rawBuf);
      this.push(null);
    },
  });
  req.method = method;
  req.url = urlPath;
  req.socket = { remoteAddress: '127.0.0.1', encrypted: false };
  const lowerHeaders = { host: 'notes.local' };
  for (const [k, v] of Object.entries(headers)) {
    lowerHeaders[k.toLowerCase()] = v;
  }
  req.headers = lowerHeaders;

  const resHeaders = new Map();
  let statusCode = 200;
  let bodyBuf = Buffer.alloc(0);

  const res = {
    statusCode: 200,
    headersSent: false,
    setHeader(name, val) {
      resHeaders.set(String(name).toLowerCase(), val);
    },
    getHeader(name) {
      return resHeaders.get(String(name).toLowerCase());
    },
    end(chunk) {
      statusCode = this.statusCode;
      this.headersSent = true;
      if (chunk) {
        bodyBuf = Buffer.isBuffer(chunk) ? chunk : Buffer.from(String(chunk), 'utf8');
      }
      resolveDone();
    },
  };

  let resolveDone;
  const donePromise = new Promise((r) => {
    resolveDone = r;
  });
  await handler(req, res);
  await donePromise;

  return {
    status: statusCode,
    headers: {
      get(name) {
        const val = resHeaders.get(String(name).toLowerCase());
        return Array.isArray(val) ? val[0] : (val ?? null);
      },
    },
    buffer: bodyBuf,
    async json() {
      return JSON.parse(bodyBuf.toString('utf8'));
    },
  };
}

function makeSignedSyncHeaders(keys, method, apiPath, rawBody = '') {
  const ts = String(Math.floor(Date.now() / 1000));
  const nonce = crypto.randomBytes(12).toString('hex');
  const buf = Buffer.isBuffer(rawBody) ? rawBody : Buffer.from(rawBody, 'utf8');
  const bodySha256Hex = crypto.createHash('sha256').update(buf).digest('hex');
  const sig = computeSyncSignatureHex(keys.syncKey, {
    ts,
    nonce,
    method,
    path: apiPath,
    bodySha256Hex,
  });
  return {
    'X-PN-Ts': ts,
    'X-PN-Nonce': nonce,
    'X-PN-Sig': sig,
  };
}

test('Markdown renderer blocks XSS, javascript: links, raw HTML, and preserves & query links', () => {
  const evilMd = [
    '# Hello <script>alert(1)</script>',
    '',
    '<img src=x onerror=alert(2)>',
    '',
    '[Evil](javascript:alert(3))',
    '[Good](https://example.com/search?a=1&b=2)',
    '[[<svg onload=alert(4)>]]',
    '![evil](assets/../../../etc/passwd)',
    '![fake](http://tracker.evil/pixel.png)',
    '- [ ] check <b>bold</b>',
  ].join('\n');

  const html = renderSafeMarkdownHtml(evilMd);
  assert.equal(html.includes('<script'), false);
  assert.equal(html.includes('<svg'), false);
  assert.equal(html.includes('<img'), false);
  assert.equal(/<[a-z][^>]*\son[a-z]+\s*=/i.test(html), false);
  assert.equal(/\shref\s*=\s*"\s*javascript:/i.test(html), false);
  assert.equal(html.includes('style='), false);
  assert.ok(html.includes('href="https://example.com/search?a=1&amp;b=2"'));
  assert.ok(html.includes('已过滤不安全图片地址'));
  assert.ok(html.includes('外链图片已拦截自动加载'));
});

test('Auth, CSRF, Brute-force lockout, Anti-Injection, and Sync Missing-Only rules', async () => {
  const tmpDir = await fs.mkdtemp(path.join(os.tmpdir(), 'pn-web-test-'));
  try {
    const env = {
      APP_PASSWORD: TEST_PASSWORD,
      LOCAL_DATA_DIR: tmpDir,
      NODE_ENV: 'test',
    };
    const keys = getSecurityKeys(env);
    const handler = createApiHandler({ env });

    // 1. Unauthenticated access must fail
    const rUnauth = await invokeHandler(handler, '/api/notes');
    assert.equal(rUnauth.status, 401);
    assert.equal(rUnauth.headers.get('x-frame-options'), 'DENY');
    assert.equal(rUnauth.headers.get('x-content-type-options'), 'nosniff');

    // 2. Wrong passwords trigger 429 lockout after 5 failures
    for (let i = 0; i < 5; i += 1) {
      const bad = await invokeHandler(handler, '/api/auth/login', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ password: `wrong-${i}` }),
      });
      assert.equal(bad.status, 401);
    }
    const locked = await invokeHandler(handler, '/api/auth/login', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ password: TEST_PASSWORD }),
    });
    assert.equal(locked.status, 429);

    // Use a fresh storage instance to verify positive login & API pipeline
    const store = new LocalFileStorage(tmpDir);
    const h2 = createApiHandler({ env, storageOverride: store });

    // 3. Valid login sets HttpOnly cookie & CSRF token
    const loginRes = await invokeHandler(h2, '/api/auth/login', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ password: TEST_PASSWORD }),
    });
    assert.equal(loginRes.status, 200);
    const setCookieHdr = loginRes.headers.get('set-cookie') || '';
    assert.ok(setCookieHdr.includes('pn_session='));
    assert.ok(setCookieHdr.includes('HttpOnly'));
    assert.ok(setCookieHdr.includes('SameSite=Strict'));
    const sessionCookie = setCookieHdr.split(';')[0];
    const loginJson = await loginRes.json();
    assert.ok(loginJson.csrfToken);

    // 4. CSRF & Origin injection protection
    const noCsrf = await invokeHandler(h2, '/api/note', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', Cookie: sessionCookie },
      body: JSON.stringify({ project: '项目便签', content: 'hi' }),
    });
    assert.equal(noCsrf.status, 403);

    const crossOrigin = await invokeHandler(h2, '/api/note', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Cookie: sessionCookie,
        'X-CSRF-Token': loginJson.csrfToken,
        Origin: 'https://evil.example',
      },
      body: JSON.stringify({ project: '项目便签', content: 'hi' }),
    });
    assert.equal(crossOrigin.status, 403);

    // 5. Path traversal, prototype pollution, and unsafe upload checks
    const trav1 = await invokeHandler(h2, '/api/note?project=..%2F..%2Fetc&noteId=passwd', {
      headers: { Cookie: sessionCookie },
    });
    assert.equal(trav1.status, 400);

    const protoPollute = await invokeHandler(h2, '/api/note', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Cookie: sessionCookie,
        'X-CSRF-Token': loginJson.csrfToken,
      },
      body: '{"project":"项目便签","content":"ok","__proto__":{"polluted":true}}',
    });
    assert.equal(protoPollute.status, 400);
    assert.equal(({}).polluted, undefined);

    const svgUpload = await invokeHandler(h2, '/api/assets', {
      method: 'POST',
      headers: {
        'Content-Type': 'image/svg+xml',
        Cookie: sessionCookie,
        'X-CSRF-Token': loginJson.csrfToken,
      },
      body: '<svg xmlns="http://www.w3.org/2000/svg"><script>alert(1)</script></svg>',
    });
    assert.equal(svgUpload.status, 400);

    // 6. Valid note creation & valid PNG upload (also tested via Vercel __route rewrite)
    const createRes = await invokeHandler(h2, '/api/index.js?__route=note', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/json',
        Cookie: sessionCookie,
        'X-CSRF-Token': loginJson.csrfToken,
      },
      body: JSON.stringify({
        project: '项目便签',
        noteId: 'note_web_1',
        content: '# Web Note\n\nOriginal web content',
        pinned: true,
      }),
    });
    assert.equal(createRes.status, 200);

    const validPng = Buffer.from(
      '89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4890000000a49444154789c63000100000500010d0a2db40000000049454e44ae426082',
      'hex'
    );
    const pngRes = await invokeHandler(h2, '/api/assets', {
      method: 'POST',
      headers: {
        'Content-Type': 'image/png',
        Cookie: sessionCookie,
        'X-CSRF-Token': loginJson.csrfToken,
      },
      body: validPng,
    });
    assert.equal(pngRes.status, 201);
    const pngJson = await pngRes.json();
    assert.ok(pngJson.assetName.endsWith('.png'));

    // 7. HMAC Sync API via Vercel rewrite path: missing-only insert, no overwrite, replay rejected
    const pushBody = JSON.stringify({
      notes: [
        {
          project: '项目便签',
          noteId: 'note_web_1',
          content: 'SHOULD NOT OVERWRITE EXISTING',
          updatedMs: Date.now() + 999999,
          pinned: false,
        },
        {
          project: '项目便签',
          noteId: 'note_app_only',
          content: '# App Only\n\nAdded from desktop app',
          updatedMs: Date.now(),
          pinned: false,
        },
      ],
    });
    const syncHdrs = makeSignedSyncHeaders(keys, 'POST', '/api/sync/push', pushBody);
    const pushRes = await invokeHandler(h2, '/api/index.js?__route=sync/push', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', ...syncHdrs },
      body: pushBody,
    });
    assert.equal(pushRes.status, 200);
    const pushJson = await pushRes.json();
    assert.equal(pushJson.skipped.length, 1);
    assert.equal(pushJson.skipped[0].noteId, 'note_web_1');
    assert.equal(pushJson.inserted.length, 1);
    assert.equal(pushJson.inserted[0].noteId, 'note_app_only');

    // Confirm note_web_1 stayed intact!
    const checkWeb1 = await invokeHandler(h2, `/api/note?project=${encodeURIComponent('项目便签')}&noteId=note_web_1`, {
      headers: { Cookie: sessionCookie },
    });
    const checkJson = await checkWeb1.json();
    assert.equal(checkJson.note.content, '# Web Note\n\nOriginal web content');

    // Replaying the exact same signed request must be blocked
    const replayRes = await invokeHandler(h2, '/api/sync/push', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json', ...syncHdrs },
      body: pushBody,
    });
    assert.equal(replayRes.status, 401);

    // Asset sync with mismatched SHA1 must be rejected
    const badAssetHdrs = makeSignedSyncHeaders(keys, 'POST', '/api/sync/asset/put', validPng);
    const badAssetRes = await invokeHandler(h2, '/api/sync/asset/put', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/octet-stream',
        'X-PN-Asset-Name': '0000000000000000.png',
        ...badAssetHdrs,
      },
      body: validPng,
    });
    assert.equal(badAssetRes.status, 400);

    const realAssetName = `${sha1Hex(validPng).slice(0, 16)}.png`;
    const okAssetHdrs = makeSignedSyncHeaders(keys, 'POST', '/api/sync/asset/put', validPng);
    const okAssetRes = await invokeHandler(h2, '/api/sync/asset/put', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/octet-stream',
        'X-PN-Asset-Name': realAssetName,
        ...okAssetHdrs,
      },
      body: validPng,
    });
    assert.equal(okAssetRes.status, 200);
  } finally {
    await fs.rm(tmpDir, { recursive: true, force: true });
  }
});

test('PostgresStorage source contains strictly parameterized SQL queries only', async () => {
  const pgSource = await fs.readFile(new URL('../src/storage/postgresStore.js', import.meta.url), 'utf8');
  assert.equal(/\.query\(\s*`[^`]*\$\{/.test(pgSource), false, 'Found unparameterized template interpolation in SQL query');
  assert.ok(pgSource.includes('ON CONFLICT (project, note_id) DO NOTHING'));
});

test('UpstashStorage encodes keys safely and rejects overwrite with SET NX', async () => {
  const kv = new Map();
  const hashes = new Map();
  const sets = new Map();
  const origFetch = globalThis.fetch;
  globalThis.fetch = async (url, init) => {
    const execCmd = (args) => {
      const [cmd, ...rest] = args;
      switch (cmd) {
        case 'HLEN': return (hashes.get(rest[0]) || new Map()).size;
        case 'HSET': {
          const h = hashes.get(rest[0]) || new Map();
          h.set(rest[1], rest[2]);
          hashes.set(rest[0], h);
          return 1;
        }
        case 'HSETNX': {
          const h = hashes.get(rest[0]) || new Map();
          if (h.has(rest[1])) return 0;
          h.set(rest[1], rest[2]);
          hashes.set(rest[0], h);
          return 1;
        }
        case 'HGETALL': {
          const h = hashes.get(rest[0]) || new Map();
          const flat = [];
          for (const [k, v] of h.entries()) flat.push(k, v);
          return flat;
        }
        case 'SMEMBERS': return Array.from(sets.get(rest[0]) || []);
        case 'SADD': {
          const s = sets.get(rest[0]) || new Set();
          s.add(rest[1]);
          sets.set(rest[0], s);
          return 1;
        }
        case 'SET': {
          const [key, val, ...flags] = rest;
          if (flags.includes('NX') && kv.has(key)) return null;
          kv.set(key, val);
          return 'OK';
        }
        case 'GET': return kv.get(rest[0]) ?? null;
        case 'MGET': return rest.map((k) => kv.get(k) ?? null);
        default: return null;
      }
    };
    const body = JSON.parse(init.body);
    if (String(url).endsWith('/pipeline')) {
      return new Response(JSON.stringify(body.map((c) => ({ result: execCmd(c) }))), { status: 200 });
    }
    return new Response(JSON.stringify({ result: execCmd(body) }), { status: 200 });
  };
  try {
    const up = new UpstashStorage('https://mock.upstash.local', 'tok');
    await assert.rejects(() => up.insertMissingNote({ project: 'p:1', noteId: 'id_1', content: 'bad proj' }), /invalid_project/);
    const first = await up.insertMissingNote({ project: '项目_1', noteId: 'id_1', content: 'first body' });
    assert.equal(first.status, 'inserted');
    const second = await up.insertMissingNote({ project: '项目_1', noteId: 'id_1', content: 'overwrite attempt' });
    assert.equal(second.status, 'exists');
    const got = await up.getNote('项目_1', 'id_1');
    assert.equal(got.content, 'first body');
  } finally {
    globalThis.fetch = origFetch;
  }
});

test('BlobStorage encrypts notes/assets at rest, auto-detects public/private store, and blocks overwrite on sync insert', async () => {
  const hash = hashPasswordScrypt(TEST_PASSWORD);
  const keys = getSecurityKeys({ APP_PASSWORD: TEST_PASSWORD, APP_PASSWORD_HASH: hash });
  // Simulate a Vercel PUBLIC Blob store (BlobStorage defaults to 'private', must auto-switch to 'public')
  const { map, sdk } = makeMockBlobSdk({ storeAccess: 'public' });
  const blobStore = new BlobStorage(keys, { token: 'mock_rw_token', sdk });

  const inserted = await blobStore.insertMissingNote({
    project: '机密项目',
    noteId: 'note_blob_1',
    content: '# Secret Title\n\nSuperSecretBodyContent12345',
    pinned: true,
    updatedMs: 1700000000000,
  });
  assert.equal(inserted.status, 'inserted');
  assert.equal(blobStore.accessMode, 'public');

  // Verify every stored blob payload is encrypted with PNE1 and contains NO plaintext leak
  assert.ok(map.size >= 2);
  for (const [pathname, blobEntry] of map.entries()) {
    assert.equal(blobEntry.buf.subarray(0, 4).toString('ascii'), 'PNE1');
    const asStr = blobEntry.buf.toString('utf8');
    assert.equal(asStr.includes('SuperSecretBodyContent12345'), false, `Plaintext leaked in ${pathname}`);
    assert.equal(asStr.includes('机密项目'), false, `Project name leaked in ${pathname}`);
  }

  // Second insertMissingNote on same key MUST skip without overwriting
  const duplicate = await blobStore.insertMissingNote({
    project: '机密项目',
    noteId: 'note_blob_1',
    content: 'OVERWRITTEN',
    pinned: false,
    updatedMs: 1800000000000,
  });
  assert.equal(duplicate.status, 'exists');

  const readBack = await blobStore.getNote('机密项目', 'note_blob_1');
  assert.equal(readBack.content, '# Secret Title\n\nSuperSecretBodyContent12345');
  assert.equal(readBack.pinned, true);
});

test('Node computeSyncSignatureHex matches Qt C++ WebSyncManager signature byte-for-byte', () => {
  const keys = getSecurityKeys({ APP_PASSWORD: 'StrongPwd!123' });
  const bodyHash = crypto.createHash('sha256').update('{"notes":[]}', 'utf8').digest('hex');
  const nodeSig = computeSyncSignatureHex(keys.syncKey, {
    ts: '1700000000',
    nonce: '0123456789abcdef01234567',
    method: 'POST',
    path: '/api/sync/push',
    bodySha256Hex: bodyHash,
  });
  assert.equal(nodeSig, '9795a7066922493d99d9dbf8f7b76f7a7557a451379e93f469ab493b14ab6a57');
});

test('Storage driver auto-detection supports OIDC BLOB_STORE_ID and DATABASE_URL', () => {
  assert.equal(detectStorageDriver({ VERCEL: '1', BLOB_STORE_ID: 'store_123' }), 'blob');
  assert.equal(detectStorageDriver({ VERCEL: '1', BLOB_READ_WRITE_TOKEN: 'vercel_blob_rw_x' }), 'blob');
  assert.equal(detectStorageDriver({ VERCEL: '1', DATABASE_URL: 'postgres://db' }), 'postgres');
  assert.equal(detectStorageDriver({ VERCEL: '1', KV_REST_API_URL: 'https://kv', KV_REST_API_TOKEN: 't' }), 'upstash');
  assert.equal(detectStorageDriver({ VERCEL: '1' }), 'unconfigured');
});
