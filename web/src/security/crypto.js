import crypto from 'node:crypto';

const DEFAULT_SESSION_TTL_SEC = 7 * 24 * 60 * 60; // 7 days
const SYNC_TIMESTAMP_TOLERANCE_SEC = 120;

let cachedConfigSig = '';
let cachedKeys = null;

function constantTimeBufferEqual(a, b) {
  const ba = Buffer.isBuffer(a) ? a : Buffer.from(String(a || ''), 'utf8');
  const bb = Buffer.isBuffer(b) ? b : Buffer.from(String(b || ''), 'utf8');
  if (ba.length === 0 || bb.length === 0 || ba.length !== bb.length) {
    // Still perform dummy comparison to avoid leaking length-check shortcut timing
    const ha = crypto.createHash('sha256').update(ba).digest();
    const hb = crypto.createHash('sha256').update(bb).digest();
    crypto.timingSafeEqual(ha, hb);
    return false;
  }
  return crypto.timingSafeEqual(ba, bb);
}

export function parseScryptHash(encoded) {
  if (typeof encoded !== 'string') return null;
  const parts = encoded.trim().split('$');
  if (parts.length !== 3 || parts[0] !== 'scrypt') return null;
  if (!/^[a-f0-9]{16,64}$/i.test(parts[1]) || !/^[a-f0-9]{64,128}$/i.test(parts[2])) {
    return null;
  }
  return {
    saltHex: parts[1].toLowerCase(),
    hashHex: parts[2].toLowerCase(),
  };
}

export function hashPasswordScrypt(password, saltHex = crypto.randomBytes(16).toString('hex')) {
  const derived = crypto.scryptSync(String(password), Buffer.from(saltHex, 'hex'), 32, { N: 16384, r: 8, p: 1 });
  return `scrypt$${saltHex}$${derived.toString('hex')}`;
}

export function verifyPasswordAgainstScrypt(password, encodedHash) {
  const parsed = parseScryptHash(encodedHash);
  if (!parsed || typeof password !== 'string' || password.length === 0 || password.length > 512) {
    return false;
  }
  const actual = crypto.scryptSync(password, Buffer.from(parsed.saltHex, 'hex'), 32, { N: 16384, r: 8, p: 1 });
  const expected = Buffer.from(parsed.hashHex, 'hex');
  return constantTimeBufferEqual(actual, expected);
}

/**
 * Resolves cryptographic keys from environment variables without ever falling back to a weak hardcoded password.
 */
export function getSecurityKeys(env = process.env) {
  const appPassword = typeof env.APP_PASSWORD === 'string' ? env.APP_PASSWORD : '';
  const appPasswordHash = typeof env.APP_PASSWORD_HASH === 'string' ? env.APP_PASSWORD_HASH : '';
  const syncPasswordOverride = typeof env.SYNC_PASSWORD === 'string' ? env.SYNC_PASSWORD : '';
  const sessionSecretOverride = typeof env.SESSION_SECRET === 'string' ? env.SESSION_SECRET : '';
  const vaultSecretOverride = typeof env.VAULT_ENCRYPTION_KEY === 'string' ? env.VAULT_ENCRYPTION_KEY : '';
  const blobToken = typeof env.BLOB_READ_WRITE_TOKEN === 'string' ? env.BLOB_READ_WRITE_TOKEN : '';
  const blobStoreId = typeof env.BLOB_STORE_ID === 'string' ? env.BLOB_STORE_ID : '';

  const sig = [
    appPassword,
    appPasswordHash,
    syncPasswordOverride,
    sessionSecretOverride,
    vaultSecretOverride,
    blobToken.slice(-12),
    blobStoreId,
  ].join('\0');

  if (cachedKeys && cachedConfigSig === sig) {
    return cachedKeys;
  }

  let passwordVerifierHash = '';
  let syncSourceSecret = syncPasswordOverride || appPassword;

  if (appPasswordHash && parseScryptHash(appPasswordHash)) {
    passwordVerifierHash = appPasswordHash;
  } else if (appPassword.length > 0) {
    const saltHex = crypto.createHash('sha256').update('pn-auth-salt-v1|' + appPassword, 'utf8').digest('hex').slice(0, 32);
    passwordVerifierHash = hashPasswordScrypt(appPassword, saltHex);
  }

  if (!passwordVerifierHash) {
    return null;
  }

  const masterMaterial = sessionSecretOverride || appPassword || passwordVerifierHash;
  const sessionKey = Buffer.from(
    crypto.hkdfSync('sha256', Buffer.from(masterMaterial, 'utf8'), Buffer.from('pn-session-salt-v1', 'utf8'), Buffer.from('session-hmac', 'utf8'), 32)
  );
  const csrfKey = Buffer.from(
    crypto.hkdfSync('sha256', Buffer.from(masterMaterial, 'utf8'), Buffer.from('pn-csrf-salt-v1', 'utf8'), Buffer.from('csrf-hmac', 'utf8'), 32)
  );
  const syncKey = syncSourceSecret
    ? crypto.createHash('sha256').update('PN-SYNC-AUTH-V1|' + syncSourceSecret, 'utf8').digest()
    : null;

  const vaultSeed = vaultSecretOverride || appPassword || passwordVerifierHash;
  const vaultEncKey = Buffer.from(
    crypto.hkdfSync('sha256', Buffer.from(vaultSeed, 'utf8'), Buffer.from('pn-vault-enc-v1', 'utf8'), Buffer.from('aes-256-gcm', 'utf8'), 32)
  );
  const vaultNameKey = Buffer.from(
    crypto.hkdfSync('sha256', Buffer.from(vaultSeed, 'utf8'), Buffer.from('pn-vault-name-v1', 'utf8'), Buffer.from('hmac-key', 'utf8'), 32)
  );

  // Version fingerprint invalidates old cookies immediately when password changes
  const pwdGeneration = crypto
    .createHmac('sha256', sessionKey)
    .update(passwordVerifierHash)
    .digest('hex')
    .slice(0, 16);

  const ttlSec = Math.max(300, Math.min(30 * 24 * 3600, Number(env.SESSION_TTL_SEC) || DEFAULT_SESSION_TTL_SEC));

  cachedKeys = {
    configured: true,
    passwordVerifierHash,
    sessionKey,
    csrfKey,
    syncKey,
    vaultEncKey,
    vaultNameKey,
    pwdGeneration,
    sessionTtlSec: ttlSec,
    hasSyncAuth: Boolean(syncKey),
  };
  cachedConfigSig = sig;
  return cachedKeys;
}

export function verifyLoginPassword(password, keys) {
  if (!keys || !keys.passwordVerifierHash) return false;
  return verifyPasswordAgainstScrypt(password, keys.passwordVerifierHash);
}

function base64UrlEncode(buf) {
  return Buffer.from(buf).toString('base64').replace(/\+/g, '-').replace(/\//g, '_').replace(/=+$/g, '');
}

function base64UrlDecode(str) {
  if (typeof str !== 'string' || !/^[A-Za-z0-9_-]+$/.test(str)) return null;
  const pad = str.length % 4 === 0 ? '' : '='.repeat(4 - (str.length % 4));
  return Buffer.from(str.replace(/-/g, '+').replace(/_/g, '/') + pad, 'base64');
}

export function createSessionToken(keys, nowMs = Date.now()) {
  const sid = crypto.randomBytes(16).toString('hex');
  const expMs = nowMs + keys.sessionTtlSec * 1000;
  const payload = JSON.stringify({
    v: 1,
    sid,
    iat: nowMs,
    exp: expMs,
    gen: keys.pwdGeneration,
  });
  const payloadB64 = base64UrlEncode(Buffer.from(payload, 'utf8'));
  const sigHex = crypto.createHmac('sha256', keys.sessionKey).update(payloadB64).digest('hex');
  return {
    token: `${payloadB64}.${sigHex}`,
    sid,
    expMs,
  };
}

export function verifySessionToken(token, keys, nowMs = Date.now()) {
  if (!keys || typeof token !== 'string' || token.length > 512) return null;
  const parts = token.split('.');
  if (parts.length !== 2) return null;
  const [payloadB64, sigHex] = parts;
  if (!payloadB64 || !/^[a-f0-9]{64}$/i.test(sigHex)) return null;

  const expectedSig = crypto.createHmac('sha256', keys.sessionKey).update(payloadB64).digest();
  const providedSig = Buffer.from(sigHex, 'hex');
  if (!constantTimeBufferEqual(providedSig, expectedSig)) return null;

  const decodedBuf = base64UrlDecode(payloadB64);
  if (!decodedBuf) return null;
  let obj;
  try {
    obj = JSON.parse(decodedBuf.toString('utf8'));
  } catch {
    return null;
  }
  if (
    !obj ||
    obj.v !== 1 ||
    typeof obj.sid !== 'string' ||
    !/^[a-f0-9]{32}$/.test(obj.sid) ||
    typeof obj.exp !== 'number' ||
    obj.exp <= nowMs ||
    obj.gen !== keys.pwdGeneration
  ) {
    return null;
  }
  return obj;
}

export function createCsrfToken(sid, keys) {
  return crypto.createHmac('sha256', keys.csrfKey).update(`csrf|${sid}`).digest('hex');
}

export function verifyCsrfToken(sid, providedToken, keys) {
  if (!keys || !sid || typeof providedToken !== 'string' || !/^[a-f0-9]{64}$/i.test(providedToken)) {
    return false;
  }
  const expected = crypto.createHmac('sha256', keys.csrfKey).update(`csrf|${sid}`).digest();
  const actual = Buffer.from(providedToken, 'hex');
  return constantTimeBufferEqual(actual, expected);
}

/**
 * Verifies stateless HMAC-SHA256 request signing used by the Windows/Android sync client.
 * Canonical string: `${ts}\n${nonce}\n${method}\n${path}\n${bodySha256Hex}`
 */
export function computeSyncSignatureHex(syncKey, { ts, nonce, method, path, bodySha256Hex }) {
  const canonical = `${ts}\n${nonce}\n${String(method).toUpperCase()}\n${path}\n${bodySha256Hex}`;
  return crypto.createHmac('sha256', syncKey).update(canonical, 'utf8').digest('hex');
}

export function verifySyncHmacHeaders({ syncKey, tsHeader, nonceHeader, sigHeader, method, path, rawBody, nowSec = Math.floor(Date.now() / 1000) }) {
  if (!syncKey) return { ok: false, error: 'sync_not_configured' };
  const tsStr = String(tsHeader || '').trim();
  const nonce = String(nonceHeader || '').trim();
  const sigHex = String(sigHeader || '').trim();

  if (!/^\d{10,12}$/.test(tsStr)) return { ok: false, error: 'invalid_timestamp' };
  if (!/^[A-Za-z0-9_-]{16,64}$/.test(nonce)) return { ok: false, error: 'invalid_nonce' };
  if (!/^[a-f0-9]{64}$/i.test(sigHex)) return { ok: false, error: 'invalid_signature_format' };

  const ts = Number(tsStr);
  if (!Number.isSafeInteger(ts) || Math.abs(nowSec - ts) > SYNC_TIMESTAMP_TOLERANCE_SEC) {
    return { ok: false, error: 'timestamp_skew' };
  }

  const bodyBuf = Buffer.isBuffer(rawBody) ? rawBody : Buffer.from(rawBody || '', 'utf8');
  const bodySha256Hex = crypto.createHash('sha256').update(bodyBuf).digest('hex');
  const expectedHex = computeSyncSignatureHex(syncKey, {
    ts: tsStr,
    nonce,
    method,
    path,
    bodySha256Hex,
  });

  if (!constantTimeBufferEqual(Buffer.from(sigHex, 'hex'), Buffer.from(expectedHex, 'hex'))) {
    return { ok: false, error: 'bad_signature' };
  }
  return { ok: true, nonce, ts };
}

/**
 * Signed stateless rate-limit cookie token to complement persistent rate limits.
 */
export function createPenaltyCookieValue(keys, state) {
  const payloadB64 = base64UrlEncode(Buffer.from(JSON.stringify(state), 'utf8'));
  const sig = crypto.createHmac('sha256', keys.sessionKey).update(`rl|${payloadB64}`).digest('hex');
  return `${payloadB64}.${sig}`;
}

export function parsePenaltyCookieValue(keys, value) {
  if (!keys || typeof value !== 'string') return null;
  const parts = value.split('.');
  if (parts.length !== 2) return null;
  const [payloadB64, sig] = parts;
  if (!payloadB64 || !/^[a-f0-9]{64}$/i.test(sig)) return null;
  const expected = crypto.createHmac('sha256', keys.sessionKey).update(`rl|${payloadB64}`).digest();
  if (!constantTimeBufferEqual(Buffer.from(sig, 'hex'), expected)) return null;
  const raw = base64UrlDecode(payloadB64);
  if (!raw) return null;
  try {
    const obj = JSON.parse(raw.toString('utf8'));
    if (!obj || typeof obj.fails !== 'number' || typeof obj.until !== 'number') return null;
    return obj;
  } catch {
    return null;
  }
}

export function encryptBufferAtRest(plainBuf, keys) {
  const iv = crypto.randomBytes(12);
  const cipher = crypto.createCipheriv('aes-256-gcm', keys.vaultEncKey, iv);
  cipher.setAAD(Buffer.from('PNE1', 'ascii'));
  const encrypted = Buffer.concat([cipher.update(plainBuf), cipher.final()]);
  const tag = cipher.getAuthTag();
  return Buffer.concat([Buffer.from('PNE1', 'ascii'), iv, tag, encrypted]);
}

export function decryptBufferAtRest(packedBuf, keys) {
  if (!Buffer.isBuffer(packedBuf) || packedBuf.length < 4 + 12 + 16) {
    throw new Error('corrupt_encrypted_blob');
  }
  if (packedBuf.subarray(0, 4).toString('ascii') !== 'PNE1') {
    throw new Error('bad_blob_magic');
  }
  const iv = packedBuf.subarray(4, 16);
  const tag = packedBuf.subarray(16, 32);
  const ciphertext = packedBuf.subarray(32);
  const decipher = crypto.createDecipheriv('aes-256-gcm', keys.vaultEncKey, iv);
  decipher.setAAD(Buffer.from('PNE1', 'ascii'));
  decipher.setAuthTag(tag);
  return Buffer.concat([decipher.update(ciphertext), decipher.final()]);
}

export function encryptJsonAtRest(obj, keys) {
  const plain = Buffer.from(JSON.stringify(obj), 'utf8');
  return encryptBufferAtRest(plain, keys);
}

export function decryptJsonAtRest(packedBuf, keys) {
  const plain = decryptBufferAtRest(packedBuf, keys);
  return JSON.parse(plain.toString('utf8'));
}

export function hmacStorageKey(keys, rawKey) {
  return crypto.createHmac('sha256', keys.vaultNameKey).update(String(rawKey), 'utf8').digest('hex').slice(0, 40);
}
