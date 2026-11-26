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
import { DEFAULT_PROJECT, sortNoteSummaries, sortProjects } from './common.js';

function b64Url(str) {
  return Buffer.from(str, 'utf8').toString('base64url');
}

function unB64Url(str) {
  return Buffer.from(str, 'base64url').toString('utf8');
}

export class UpstashStorage {
  constructor(restUrl, restToken) {
    this.driverName = 'upstash';
    this.restUrl = restUrl.replace(/\/+$/, '');
    this.restToken = restToken;
    this.initialized = false;
  }

  async _cmd(args) {
    const resp = await fetch(this.restUrl, {
      method: 'POST',
      headers: {
        Authorization: `Bearer ${this.restToken}`,
        'Content-Type': 'application/json',
      },
      body: JSON.stringify(args),
    });
    if (!resp.ok) {
      throw new Error(`upstash_http_${resp.status}`);
    }
    const data = await resp.json();
    if (data.error) throw new Error(`upstash_err_${data.error}`);
    return data.result;
  }

  async _pipeline(commands) {
    if (!commands.length) return [];
    const resp = await fetch(`${this.restUrl}/pipeline`, {
      method: 'POST',
      headers: {
        Authorization: `Bearer ${this.restToken}`,
        'Content-Type': 'application/json',
      },
      body: JSON.stringify(commands),
    });
    if (!resp.ok) {
      throw new Error(`upstash_pipeline_http_${resp.status}`);
    }
    const arr = await resp.json();
    return Array.isArray(arr) ? arr.map((r) => r.result) : [];
  }

  async init() {
    if (this.initialized) return;
    const count = await this._cmd(['HLEN', 'pn:v1:projects']);
    if (Number(count) === 0) {
      const now = Date.now();
      await this._cmd(['HSET', 'pn:v1:projects', DEFAULT_PROJECT, JSON.stringify({ createdMs: now, updatedMs: now })]);
    }
    this.initialized = true;
  }

  _noteKey(project, noteId) {
    return `pn:v1:note:${b64Url(project)}:${b64Url(noteId)}`;
  }

  async listProjects() {
    await this.init();
    const [rawProj, rawIdx] = await Promise.all([
      this._cmd(['HGETALL', 'pn:v1:projects']),
      this._cmd(['SMEMBERS', 'pn:v1:notes_idx']),
    ]);
    const counts = new Map();
    for (const member of rawIdx || []) {
      const parts = String(member).split(':');
      if (parts.length !== 2) continue;
      const proj = unB64Url(parts[0]);
      counts.set(proj, (counts.get(proj) || 0) + 1);
    }

    const list = [];
    const arr = Array.isArray(rawProj) ? rawProj : [];
    for (let i = 0; i < arr.length; i += 2) {
      const name = arr[i];
      const pCheck = validateProjectName(name);
      if (!pCheck.ok) continue;
      let meta = {};
      try {
        meta = JSON.parse(arr[i + 1]);
      } catch {
        meta = {};
      }
      list.push({
        name: pCheck.value,
        noteCount: counts.get(pCheck.value) || 0,
        updatedMs: Number(meta.updatedMs) || 0,
      });
    }
    if (list.length === 0) {
      list.push(await this.createProject(DEFAULT_PROJECT));
    }
    return sortProjects(list);
  }

  async createProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const now = Date.now();
    await this._cmd([
      'HSETNX',
      'pn:v1:projects',
      pCheck.value,
      JSON.stringify({ createdMs: now, updatedMs: now }),
    ]);
    return { name: pCheck.value, noteCount: 0, updatedMs: now };
  }

  async renameProject(oldProject, newProject) {
    await this.init();
    const oldCheck = validateProjectName(oldProject);
    const newCheck = validateProjectName(newProject);
    if (!oldCheck.ok || !newCheck.ok) throw new Error('invalid_project_name');
    if (oldCheck.value === newCheck.value) return false;

    const existingOld = await this._cmd(['HGET', 'pn:v1:projects', oldCheck.value]);
    if (!existingOld) return false;
    const existingNew = await this._cmd(['HGET', 'pn:v1:projects', newCheck.value]);
    if (existingNew) throw new Error('target_project_exists');

    const summaries = await this.listNoteSummaries(oldCheck.value);
    const now = Date.now();
    await this._cmd(['HSET', 'pn:v1:projects', newCheck.value, JSON.stringify({ createdMs: now, updatedMs: now })]);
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
    await this._cmd(['HDEL', 'pn:v1:projects', oldCheck.value]);
    return true;
  }

  async deleteProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const idx = (await this._cmd(['SMEMBERS', 'pn:v1:notes_idx'])) || [];
    const targetPrefix = `${b64Url(pCheck.value)}:`;
    const cmds = [['HDEL', 'pn:v1:projects', pCheck.value]];
    for (const m of idx) {
      if (String(m).startsWith(targetPrefix)) {
        const [, idB64] = String(m).split(':');
        cmds.push(['SREM', 'pn:v1:notes_idx', m]);
        cmds.push(['DEL', `pn:v1:note:${b64Url(pCheck.value)}:${idB64}`]);
      }
    }
    const res = await this._pipeline(cmds);
    const cnt = await this._cmd(['HLEN', 'pn:v1:projects']);
    if (Number(cnt) === 0) await this.createProject(DEFAULT_PROJECT);
    return Number(res[0]) > 0;
  }

  async listNoteSummaries(projectOpt = '') {
    await this.init();
    let filterProj = '';
    if (projectOpt) {
      const c = validateProjectName(projectOpt);
      if (!c.ok) throw new Error(c.error);
      filterProj = c.value;
    }
    const idx = (await this._cmd(['SMEMBERS', 'pn:v1:notes_idx'])) || [];
    const keys = [];
    for (const member of idx) {
      const parts = String(member).split(':');
      if (parts.length !== 2) continue;
      const proj = unB64Url(parts[0]);
      if (filterProj && proj !== filterProj) continue;
      keys.push(`pn:v1:note:${member}`);
    }
    if (keys.length === 0) return [];
    const values = await this._cmd(['MGET', ...keys]);
    const list = [];
    for (const raw of values || []) {
      if (!raw) continue;
      try {
        const obj = JSON.parse(raw);
        list.push(buildNoteSummaryRecord(obj));
      } catch {
        // skip corrupted record
      }
    }
    return sortNoteSummaries(list);
  }

  async getNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return null;
    const raw = await this._cmd(['GET', this._noteKey(pCheck.value, idCheck.value)]);
    if (!raw) return null;
    try {
      const obj = JSON.parse(raw);
      return {
        ...buildNoteSummaryRecord(obj),
        content: obj.content,
      };
    } catch {
      return null;
    }
  }

  async upsertNote({ project, noteId, content, pinned = false, updatedMs = Date.now() }) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    const cCheck = validateNoteContent(content);
    if (!pCheck.ok) throw new Error(pCheck.error);
    if (!idCheck.ok) throw new Error(idCheck.error);
    if (!cCheck.ok) throw new Error(cCheck.error);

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
    const member = `${b64Url(pCheck.value)}:${b64Url(idCheck.value)}`;
    await this._pipeline([
      ['HSET', 'pn:v1:projects', pCheck.value, JSON.stringify({ createdMs: rec.createdMs, updatedMs: ts })],
      ['SET', this._noteKey(pCheck.value, idCheck.value), JSON.stringify(rec)],
      ['SADD', 'pn:v1:notes_idx', member],
    ]);
    return {
      ...buildNoteSummaryRecord(rec),
      content: rec.content,
    };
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
    const key = this._noteKey(pCheck.value, idCheck.value);
    // Atomic SET NX guarantees existing notes are never overwritten
    const setRes = await this._cmd(['SET', key, JSON.stringify(rec), 'NX']);
    if (setRes !== 'OK') {
      return { status: 'exists' };
    }
    const member = `${b64Url(pCheck.value)}:${b64Url(idCheck.value)}`;
    await this._pipeline([
      ['HSETNX', 'pn:v1:projects', pCheck.value, JSON.stringify({ createdMs: ts, updatedMs: ts })],
      ['SADD', 'pn:v1:notes_idx', member],
    ]);
    return {
      status: 'inserted',
      note: {
        ...buildNoteSummaryRecord(rec),
        content: rec.content,
      },
    };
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
    const member = `${b64Url(pCheck.value)}:${b64Url(idCheck.value)}`;
    const res = await this._pipeline([
      ['DEL', this._noteKey(pCheck.value, idCheck.value)],
      ['SREM', 'pn:v1:notes_idx', member],
    ]);
    return Number(res[0]) > 0;
  }

  async listAssets() {
    await this.init();
    const members = (await this._cmd(['SMEMBERS', 'pn:v1:assets_idx'])) || [];
    return members.filter((m) => validateAssetName(m).ok).sort();
  }

  async getAsset(assetName) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) return null;
    const raw = await this._cmd(['GET', `pn:v1:asset:${c.value}`]);
    if (!raw) return null;
    const buf = Buffer.from(raw, 'base64');
    const fmt = detectSafeImageFormat(buf);
    if (!fmt) return null;
    return { name: c.value, mime: fmt.mime, buffer: buf };
  }

  async saveAssetIfMissing(assetName, buffer) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) throw new Error(c.error);
    const fmt = detectSafeImageFormat(buffer);
    if (!fmt) throw new Error('invalid_image_binary');
    const res = await this._cmd(['SET', `pn:v1:asset:${c.value}`, buffer.toString('base64'), 'NX']);
    if (res !== 'OK') {
      return { status: 'exists', name: c.value, mime: fmt.mime };
    }
    await this._cmd(['SADD', 'pn:v1:assets_idx', c.value]);
    return { status: 'inserted', name: c.value, mime: fmt.mime };
  }

  async checkRateLimit(bucketKey, nowMs = Date.now()) {
    const raw = await this._cmd(['GET', `pn:v1:rl:${bucketKey}`]);
    if (!raw) return { allowed: true, retryAfterSec: 0, failCount: 0 };
    let rec;
    try {
      rec = JSON.parse(raw);
    } catch {
      return { allowed: true, retryAfterSec: 0, failCount: 0 };
    }
    if (rec.lockUntilMs > nowMs) {
      return {
        allowed: false,
        retryAfterSec: Math.max(1, Math.ceil((rec.lockUntilMs - nowMs) / 1000)),
        failCount: rec.failCount,
      };
    }
    return { allowed: true, retryAfterSec: 0, failCount: rec.failCount || 0 };
  }

  async recordAuthFailure(bucketKey, nowMs = Date.now()) {
    const key = `pn:v1:rl:${bucketKey}`;
    const raw = await this._cmd(['GET', key]);
    let failCount = 1;
    let firstFailMs = nowMs;
    if (raw) {
      try {
        const prev = JSON.parse(raw);
        if (nowMs - prev.firstFailMs <= 15 * 60_000) {
          failCount = (prev.failCount || 0) + 1;
          firstFailMs = prev.firstFailMs;
        }
      } catch {
        // reset
      }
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
    await this._cmd(['SET', key, JSON.stringify(rec), 'PX', String(15 * 60_000)]);
    return rec;
  }

  async clearAuthFailures(bucketKey) {
    await this._cmd(['DEL', `pn:v1:rl:${bucketKey}`]);
  }

  async recordReplayNonceIfFresh(nonce, expiresMs, nowMs = Date.now()) {
    const ttlSec = Math.max(10, Math.ceil((expiresMs - nowMs) / 1000));
    const res = await this._cmd(['SET', `pn:v1:nonce:${nonce}`, '1', 'EX', String(ttlSec), 'NX']);
    return res === 'OK';
  }
}
