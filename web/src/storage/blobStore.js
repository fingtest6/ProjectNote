import * as defaultBlobSdk from '@vercel/blob';
import {
  decryptBufferAtRest,
  decryptJsonAtRest,
  encryptBufferAtRest,
  encryptJsonAtRest,
  hmacStorageKey,
} from '../security/crypto.js';
import {
  buildNoteSummaryRecord,
  detectSafeImageFormat,
  extractTitle,
  sha1Hex,
  validateAssetName,
  validateNoteContent,
  validateNoteId,
  validateProjectName,
} from '../security/validate.js';
import { createMemoryGuards, DEFAULT_PROJECT, sortNoteSummaries, sortProjects } from './common.js';

const PREFIX_NOTES = 'pn/v1/n/';
const PREFIX_PROJECTS = 'pn/v1/p/';
const PREFIX_ASSETS = 'pn/v1/a/';
const CACHE_MANIFEST_PATH = 'pn/v1/cache/manifest.bin';

async function streamToBuffer(readableStream) {
  if (!readableStream) return Buffer.alloc(0);
  const chunks = [];
  const reader = readableStream.getReader();
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    if (value) chunks.push(Buffer.from(value));
  }
  return Buffer.concat(chunks);
}

export class BlobStorage {
  constructor(keys, { token = process.env.BLOB_READ_WRITE_TOKEN || '', access = '', sdk = defaultBlobSdk } = {}) {
    this.driverName = 'blob';
    this.keys = keys;
    this.token = token || undefined;
    this.sdk = sdk;
    this.forcedAccess = access === 'public' || access === 'private' ? access : '';
    this.accessMode = this.forcedAccess || 'private';
    this.guards = createMemoryGuards();
    this.memManifest = new Map(); // pathname -> { etag, summary }
    this.memAssets = new Map(); // pathname -> { etag, name }
    this.initialized = false;
  }

  _notePath(project, noteId) {
    return `${PREFIX_NOTES}${hmacStorageKey(this.keys, `${project}\0${noteId}`)}.bin`;
  }

  _projectPath(project) {
    return `${PREFIX_PROJECTS}${hmacStorageKey(this.keys, project)}.bin`;
  }

  _assetPath(assetName) {
    return `${PREFIX_ASSETS}${hmacStorageKey(this.keys, assetName)}.bin`;
  }

  async _withAccessRetry(fn) {
    try {
      return await fn(this.accessMode);
    } catch (err) {
      const msg = String(err?.message || '');
      const isAccessMismatch =
        !this.forcedAccess &&
        (err?.name === 'BlobAccessError' ||
          /cannot use (?:private|public) access/i.test(msg) ||
          /store is (?:public|private)/i.test(msg) ||
          /forbidden/i.test(msg));
      if (isAccessMismatch) {
        this.accessMode = this.accessMode === 'private' ? 'public' : 'private';
        return await fn(this.accessMode);
      }
      throw err;
    }
  }

  async _putEncrypted(pathname, plainBuffer, { allowOverwrite = true } = {}) {
    return this._withAccessRetry((access) =>
      this.sdk.put(pathname, plainBuffer, {
        access,
        addRandomSuffix: false,
        allowOverwrite,
        contentType: 'application/octet-stream',
        cacheControlMaxAge: 60,
        token: this.token,
      })
    );
  }

  async _getDecryptedBuffer(pathname) {
    try {
      const res = await this._withAccessRetry((access) =>
        this.sdk.get(pathname, {
          access,
          useCache: false,
          token: this.token,
        })
      );
      if (!res || res.statusCode !== 200 || !res.stream) return null;
      const packed = await streamToBuffer(res.stream);
      return decryptBufferAtRest(packed, this.keys);
    } catch (err) {
      if (err?.name === 'BlobNotFoundError' || /not found/i.test(String(err?.message || ''))) {
        return null;
      }
      throw err;
    }
  }

  async _getDecryptedJson(pathname) {
    const buf = await this._getDecryptedBuffer(pathname);
    if (!buf) return null;
    return JSON.parse(buf.toString('utf8'));
  }

  async _listAll(prefix) {
    const all = [];
    let cursor;
    do {
      const page = await this.sdk.list({
        prefix,
        cursor,
        limit: 1000,
        token: this.token,
      });
      if (Array.isArray(page?.blobs)) {
        all.push(...page.blobs);
      }
      cursor = page?.hasMore ? page.cursor : undefined;
    } while (cursor);
    return all;
  }

  async _loadManifestCache() {
    if (this.memManifest.size > 0 || this.memAssets.size > 0) return;
    try {
      const cached = await this._getDecryptedJson(CACHE_MANIFEST_PATH);
      if (cached && typeof cached.notes === 'object') {
        for (const [p, entry] of Object.entries(cached.notes)) {
          if (entry && typeof entry.etag === 'string' && entry.summary) {
            this.memManifest.set(p, entry);
          }
        }
      }
      if (cached && typeof cached.assets === 'object') {
        for (const [p, entry] of Object.entries(cached.assets)) {
          if (entry && typeof entry.etag === 'string' && typeof entry.name === 'string') {
            this.memAssets.set(p, entry);
          }
        }
      }
    } catch {
      // ignore stale cache
    }
  }

  async _saveManifestCache() {
    const notesObj = Object.create(null);
    for (const [p, entry] of this.memManifest.entries()) {
      notesObj[p] = entry;
    }
    const assetsObj = Object.create(null);
    for (const [p, entry] of this.memAssets.entries()) {
      assetsObj[p] = entry;
    }
    const packed = encryptJsonAtRest({ v: 1, notes: notesObj, assets: assetsObj }, this.keys);
    await this._putEncrypted(CACHE_MANIFEST_PATH, packed, { allowOverwrite: true });
  }

  async _readAllProjectRecords() {
    const blobs = await this._listAll(PREFIX_PROJECTS);
    const items = await Promise.all(
      blobs.map(async (b) => {
        try {
          const obj = await this._getDecryptedJson(b.pathname);
          if (!obj) return null;
          const pCheck = validateProjectName(obj.name);
          if (!pCheck.ok) return null;
          return {
            pathname: b.pathname,
            name: pCheck.value,
            createdMs: Number(obj.createdMs) || 0,
            updatedMs: Number(obj.updatedMs) || 0,
          };
        } catch {
          return null;
        }
      })
    );
    return items.filter(Boolean);
  }

  async init() {
    if (this.initialized) return;
    const projects = await this._listAll(PREFIX_PROJECTS);
    if (projects.length === 0) {
      const notes = await this._listAll(PREFIX_NOTES);
      if (notes.length === 0) {
        const now = Date.now();
        const packed = encryptJsonAtRest({ name: DEFAULT_PROJECT, createdMs: now, updatedMs: now }, this.keys);
        await this._putEncrypted(this._projectPath(DEFAULT_PROJECT), packed, { allowOverwrite: true });
      }
    }
    this.initialized = true;
  }

  async listProjects() {
    await this.init();
    const [projRecords, noteSummaries] = await Promise.all([
      this._readAllProjectRecords(),
      this.listNoteSummaries(),
    ]);
    const map = new Map();
    for (const pr of projRecords) {
      map.set(pr.name, { name: pr.name, noteCount: 0, updatedMs: pr.updatedMs || 0 });
    }
    for (const n of noteSummaries) {
      const cur = map.get(n.project) || { name: n.project, noteCount: 0, updatedMs: 0 };
      cur.noteCount += 1;
      cur.updatedMs = Math.max(cur.updatedMs, n.updatedMs || 0);
      map.set(n.project, cur);
    }
    if (map.size === 0) {
      const created = await this.createProject(DEFAULT_PROJECT);
      map.set(created.name, created);
    }
    return sortProjects([...map.values()]);
  }

  async createProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const existing = await this._getDecryptedJson(this._projectPath(pCheck.value));
    const now = Date.now();
    if (!existing) {
      const packed = encryptJsonAtRest({ name: pCheck.value, createdMs: now, updatedMs: now }, this.keys);
      await this._putEncrypted(this._projectPath(pCheck.value), packed, { allowOverwrite: true });
    }
    return { name: pCheck.value, noteCount: 0, updatedMs: existing?.updatedMs || now };
  }

  async renameProject(oldProject, newProject) {
    await this.init();
    const oldCheck = validateProjectName(oldProject);
    const newCheck = validateProjectName(newProject);
    if (!oldCheck.ok || !newCheck.ok) throw new Error('invalid_project_name');
    if (oldCheck.value === newCheck.value) return false;

    const allProj = await this.listProjects();
    if (!allProj.some((p) => p.name === oldCheck.value)) return false;
    if (allProj.some((p) => p.name === newCheck.value)) throw new Error('target_project_exists');

    const summaries = await this.listNoteSummaries(oldCheck.value);
    await this.createProject(newCheck.value);
    for (const s of summaries) {
      const note = await this.getNote(oldCheck.value, s.noteId);
      if (!note) continue;
      await this.upsertNote({
        project: newCheck.value,
        noteId: note.noteId,
        content: note.content,
        pinned: note.pinned,
        updatedMs: note.updatedMs,
      });
      await this.deleteNote(oldCheck.value, note.noteId);
    }
    try {
      await this.sdk.del(this._projectPath(oldCheck.value), { token: this.token });
    } catch {
      // ignore if implicitly created
    }
    return true;
  }

  async deleteProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const summaries = await this.listNoteSummaries(pCheck.value);
    const pathsToDel = summaries.map((s) => this._notePath(pCheck.value, s.noteId));
    pathsToDel.push(this._projectPath(pCheck.value));
    for (const p of pathsToDel) {
      this.memManifest.delete(p);
    }
    if (pathsToDel.length > 0) {
      await this.sdk.del(pathsToDel, { token: this.token });
      await this._saveManifestCache().catch(() => {});
    }
    this.initialized = false;
    await this.init();
    return true;
  }

  async listNoteSummaries(projectOpt = '') {
    await this.init();
    let filterProj = '';
    if (projectOpt) {
      const c = validateProjectName(projectOpt);
      if (!c.ok) throw new Error(c.error);
      filterProj = c.value;
    }

    const [blobs] = await Promise.all([
      this._listAll(PREFIX_NOTES),
      this._loadManifestCache(),
    ]);

    const activePaths = new Set(blobs.map((b) => b.pathname));
    let cacheDirty = false;
    for (const cachedPath of this.memManifest.keys()) {
      if (!activePaths.has(cachedPath)) {
        this.memManifest.delete(cachedPath);
        cacheDirty = true;
      }
    }

    const missingOrStale = [];
    const results = [];
    for (const b of blobs) {
      const cached = this.memManifest.get(b.pathname);
      if (cached && cached.etag === b.etag && cached.summary) {
        results.push(cached.summary);
      } else {
        missingOrStale.push(b);
      }
    }

    if (missingOrStale.length > 0) {
      cacheDirty = true;
      const fetched = await Promise.all(
        missingOrStale.map(async (b) => {
          try {
            const obj = await this._getDecryptedJson(b.pathname);
            if (!obj) return null;
            const summary = buildNoteSummaryRecord(obj);
            this.memManifest.set(b.pathname, { etag: b.etag, summary });
            return summary;
          } catch {
            return null;
          }
        })
      );
      for (const s of fetched) {
        if (s) results.push(s);
      }
    }

    if (cacheDirty) {
      await this._saveManifestCache().catch(() => {});
    }

    const filtered = filterProj ? results.filter((r) => r.project === filterProj) : results;
    return sortNoteSummaries(filtered);
  }

  async getNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return null;
    const obj = await this._getDecryptedJson(this._notePath(pCheck.value, idCheck.value));
    if (!obj) return null;
    return {
      ...buildNoteSummaryRecord(obj),
      content: obj.content,
    };
  }

  async upsertNote({ project, noteId, content, pinned = false, updatedMs = Date.now() }) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    const cCheck = validateNoteContent(content);
    if (!pCheck.ok) throw new Error(pCheck.error);
    if (!idCheck.ok) throw new Error(idCheck.error);
    if (!cCheck.ok) throw new Error(cCheck.error);

    await this.createProject(pCheck.value);
    const prev = await this.getNote(pCheck.value, idCheck.value);
    const ts = Number(updatedMs) > 0 ? Number(updatedMs) : Date.now();
    const rec = {
      project: pCheck.value,
      noteId: idCheck.value,
      content: cCheck.value,
      title: extractTitle(cCheck.value, idCheck.value),
      pinned: Boolean(pinned),
      updatedMs: ts,
      createdMs: prev?.createdMs || ts,
      sha1: sha1Hex(Buffer.from(cCheck.value, 'utf8')),
    };
    const pathname = this._notePath(pCheck.value, idCheck.value);
    const packed = encryptJsonAtRest(rec, this.keys);
    const putRes = await this._putEncrypted(pathname, packed, { allowOverwrite: true });
    const summary = buildNoteSummaryRecord(rec);
    this.memManifest.set(pathname, { etag: putRes?.etag || String(ts), summary });
    await this._saveManifestCache().catch(() => {});
    return { ...summary, content: rec.content };
  }

  async insertMissingNote({ project, noteId, content, pinned = false, updatedMs = Date.now() }) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    const cCheck = validateNoteContent(content);
    if (!pCheck.ok) throw new Error(pCheck.error);
    if (!idCheck.ok) throw new Error(idCheck.error);
    if (!cCheck.ok) throw new Error(cCheck.error);

    const ts = Number(updatedMs) > 0 ? Number(updatedMs) : Date.now();
    const rec = {
      project: pCheck.value,
      noteId: idCheck.value,
      content: cCheck.value,
      title: extractTitle(cCheck.value, idCheck.value),
      pinned: Boolean(pinned),
      updatedMs: ts,
      createdMs: ts,
      sha1: sha1Hex(Buffer.from(cCheck.value, 'utf8')),
    };
    const pathname = this._notePath(pCheck.value, idCheck.value);
    const packed = encryptJsonAtRest(rec, this.keys);
    let putRes;
    try {
      // allowOverwrite: false enforces atomic insert-if-absent in Vercel Blob
      putRes = await this._putEncrypted(pathname, packed, { allowOverwrite: false });
    } catch (err) {
      const msg = String(err?.message || '');
      if (err?.name === 'BlobPreconditionFailedError' || /already exist/i.test(msg)) {
        return { status: 'exists' };
      }
      throw err;
    }

    await this.createProject(pCheck.value);
    const summary = buildNoteSummaryRecord(rec);
    this.memManifest.set(pathname, { etag: putRes?.etag || String(ts), summary });
    await this._saveManifestCache().catch(() => {});
    return { status: 'inserted', note: { ...summary, content: rec.content } };
  }

  async setNotePinned(project, noteId, pinned) {
    const existing = await this.getNote(project, noteId);
    if (!existing) return null;
    return this.upsertNote({
      project: existing.project,
      noteId: existing.noteId,
      content: existing.content,
      pinned: Boolean(pinned),
      updatedMs: Date.now(),
    });
  }

  async deleteNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return false;
    const pathname = this._notePath(pCheck.value, idCheck.value);
    const existed = await this.getNote(pCheck.value, idCheck.value);
    if (!existed) return false;
    await this.sdk.del(pathname, { token: this.token });
    this.memManifest.delete(pathname);
    await this._saveManifestCache().catch(() => {});
    return true;
  }

  async listAssets() {
    await this.init();
    const [blobs] = await Promise.all([
      this._listAll(PREFIX_ASSETS),
      this._loadManifestCache(),
    ]);
    const activePaths = new Set(blobs.map((b) => b.pathname));
    let dirty = false;
    for (const p of this.memAssets.keys()) {
      if (!activePaths.has(p)) {
        this.memAssets.delete(p);
        dirty = true;
      }
    }
    const names = [];
    const stale = [];
    for (const b of blobs) {
      const cached = this.memAssets.get(b.pathname);
      if (cached && cached.etag === b.etag && cached.name) {
        names.push(cached.name);
      } else {
        stale.push(b);
      }
    }
    if (stale.length > 0) {
      dirty = true;
      const fetched = await Promise.all(
        stale.map(async (b) => {
          try {
            const dec = await this._getDecryptedBuffer(b.pathname);
            if (!dec) return null;
            const idx = dec.indexOf(0x0a);
            if (idx <= 0) return null;
            const header = JSON.parse(dec.subarray(0, idx).toString('utf8'));
            const c = validateAssetName(header?.name);
            if (!c.ok) return null;
            this.memAssets.set(b.pathname, { etag: b.etag, name: c.value });
            return c.value;
          } catch {
            return null;
          }
        })
      );
      for (const n of fetched) {
        if (n) names.push(n);
      }
    }
    if (dirty) {
      await this._saveManifestCache().catch(() => {});
    }
    return names.sort();
  }

  async getAsset(assetName) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) return null;
    const dec = await this._getDecryptedBuffer(this._assetPath(c.value));
    if (!dec) return null;
    const idx = dec.indexOf(0x0a);
    if (idx <= 0) return null;
    const rawBuf = dec.subarray(idx + 1);
    const fmt = detectSafeImageFormat(rawBuf);
    if (!fmt) return null;
    return { name: c.value, mime: fmt.mime, buffer: rawBuf };
  }

  async saveAssetIfMissing(assetName, buffer) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) throw new Error(c.error);
    const fmt = detectSafeImageFormat(buffer);
    if (!fmt) throw new Error('invalid_image_binary');

    const header = Buffer.from(JSON.stringify({ name: c.value, mime: fmt.mime }) + '\n', 'utf8');
    const packed = encryptBufferAtRest(Buffer.concat([header, buffer]), this.keys);
    try {
      const putRes = await this._putEncrypted(this._assetPath(c.value), packed, { allowOverwrite: false });
      this.memAssets.set(this._assetPath(c.value), { etag: putRes?.etag || String(Date.now()), name: c.value });
      await this._saveManifestCache().catch(() => {});
      return { status: 'inserted', name: c.value, mime: fmt.mime };
    } catch (err) {
      const msg = String(err?.message || '');
      if (err?.name === 'BlobPreconditionFailedError' || /already exist/i.test(msg)) {
        return { status: 'exists', name: c.value, mime: fmt.mime };
      }
      throw err;
    }
  }

  async checkRateLimit(bucketKey, nowMs) {
    return this.guards.checkRateLimit(bucketKey, nowMs);
  }
  async recordAuthFailure(bucketKey, nowMs) {
    return this.guards.recordAuthFailure(bucketKey, nowMs);
  }
  async clearAuthFailures(bucketKey) {
    return this.guards.clearAuthFailures(bucketKey);
  }
  async recordReplayNonceIfFresh(nonce, expiresMs, nowMs) {
    return this.guards.recordNonceIfFresh(nonce, expiresMs, nowMs);
  }
}
