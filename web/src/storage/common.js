export const DEFAULT_PROJECT = '项目便签';

export function sortProjects(list) {
  return [...list].sort((a, b) => {
    if (a.name === DEFAULT_PROJECT) return -1;
    if (b.name === DEFAULT_PROJECT) return 1;
    return a.name.localeCompare(b.name, 'zh-CN');
  });
}

export function sortNoteSummaries(list) {
  return [...list].sort((a, b) => {
    if (Boolean(a.pinned) !== Boolean(b.pinned)) {
      return a.pinned ? -1 : 1;
    }
    if ((b.updatedMs || 0) !== (a.updatedMs || 0)) {
      return (b.updatedMs || 0) - (a.updatedMs || 0);
    }
    return String(a.noteId).localeCompare(String(b.noteId));
  });
}

export function createMemoryGuards() {
  const rateLimits = new Map();
  const nonces = new Map();

  function prune(nowMs) {
    if (nonces.size > 2000) {
      for (const [k, exp] of nonces.entries()) {
        if (exp <= nowMs) nonces.delete(k);
      }
    }
    if (rateLimits.size > 2000) {
      for (const [k, rec] of rateLimits.entries()) {
        if (rec.lockUntilMs <= nowMs && nowMs - rec.firstFailMs > 3600_000) {
          rateLimits.delete(k);
        }
      }
    }
  }

  return {
    checkRateLimit(bucketKey, nowMs = Date.now()) {
      prune(nowMs);
      const rec = rateLimits.get(bucketKey);
      if (!rec) return { allowed: true, retryAfterSec: 0, failCount: 0 };
      if (rec.lockUntilMs > nowMs) {
        return {
          allowed: false,
          retryAfterSec: Math.max(1, Math.ceil((rec.lockUntilMs - nowMs) / 1000)),
          failCount: rec.failCount,
        };
      }
      if (nowMs - rec.firstFailMs > 15 * 60_000) {
        rateLimits.delete(bucketKey);
        return { allowed: true, retryAfterSec: 0, failCount: 0 };
      }
      return { allowed: true, retryAfterSec: 0, failCount: rec.failCount };
    },
    recordAuthFailure(bucketKey, nowMs = Date.now()) {
      prune(nowMs);
      const prev = rateLimits.get(bucketKey);
      let failCount = 1;
      let firstFailMs = nowMs;
      if (prev && nowMs - prev.firstFailMs <= 15 * 60_000) {
        failCount = prev.failCount + 1;
        firstFailMs = prev.firstFailMs;
      }
      let lockMs = 0;
      if (failCount >= 12) lockMs = 15 * 60_000;
      else if (failCount >= 8) lockMs = 5 * 60_000;
      else if (failCount >= 5) lockMs = 60_000;
      const rec = {
        failCount,
        firstFailMs,
        lockUntilMs: lockMs > 0 ? nowMs + lockMs : 0,
      };
      rateLimits.set(bucketKey, rec);
      return rec;
    },
    clearAuthFailures(bucketKey) {
      rateLimits.delete(bucketKey);
    },
    recordNonceIfFresh(nonce, expiresMs, nowMs = Date.now()) {
      prune(nowMs);
      const existing = nonces.get(nonce);
      if (existing && existing > nowMs) return false;
      nonces.set(nonce, expiresMs);
      return true;
    },
  };
}
