import pg from 'pg';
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

const { Pool } = pg;

export class PostgresStorage {
  constructor(connectionString) {
    this.driverName = 'postgres';
    this.pool = new Pool({
      connectionString,
      max: 3,
      idleTimeoutMillis: 20_000,
      connectionTimeoutMillis: 10_000,
      ssl: connectionString.includes('localhost') || connectionString.includes('127.0.0.1')
        ? false
        : { rejectUnauthorized: false },
    });
    this.initPromise = null;
  }

  async init() {
    if (!this.initPromise) {
      this.initPromise = (async () => {
        await this.pool.query(`
          CREATE TABLE IF NOT EXISTS pn_projects (
            name TEXT PRIMARY KEY,
            created_ms BIGINT NOT NULL,
            updated_ms BIGINT NOT NULL
          );
        `);
        await this.pool.query(`
          CREATE TABLE IF NOT EXISTS pn_notes (
            project TEXT NOT NULL,
            note_id TEXT NOT NULL,
            content TEXT NOT NULL,
            title TEXT NOT NULL,
            pinned BOOLEAN NOT NULL DEFAULT FALSE,
            updated_ms BIGINT NOT NULL,
            created_ms BIGINT NOT NULL,
            sha1 TEXT NOT NULL,
            PRIMARY KEY (project, note_id)
          );
        `);
        await this.pool.query(`
          CREATE TABLE IF NOT EXISTS pn_assets (
            name TEXT PRIMARY KEY,
            mime TEXT NOT NULL,
            data BYTEA NOT NULL,
            size_bytes INT NOT NULL,
            created_ms BIGINT NOT NULL
          );
        `);
        await this.pool.query(`
          CREATE TABLE IF NOT EXISTS pn_rate_limits (
            bucket_key TEXT PRIMARY KEY,
            fail_count INT NOT NULL,
            first_fail_ms BIGINT NOT NULL,
            lock_until_ms BIGINT NOT NULL
          );
        `);
        await this.pool.query(`
          CREATE TABLE IF NOT EXISTS pn_nonces (
            nonce TEXT PRIMARY KEY,
            expires_ms BIGINT NOT NULL
          );
        `);
        const countRes = await this.pool.query('SELECT COUNT(*)::int AS cnt FROM pn_projects');
        if ((countRes.rows[0]?.cnt || 0) === 0) {
          const now = Date.now();
          await this.pool.query(
            'INSERT INTO pn_projects (name, created_ms, updated_ms) VALUES ($1, $2, $3) ON CONFLICT DO NOTHING',
            [DEFAULT_PROJECT, now, now]
          );
        }
      })().catch((err) => {
        this.initPromise = null;
        throw err;
      });
    }
    return this.initPromise;
  }

  async listProjects() {
    await this.init();
    const res = await this.pool.query(`
      SELECT p.name,
             COUNT(n.note_id)::int AS note_count,
             GREATEST(p.updated_ms, COALESCE(MAX(n.updated_ms), 0))::bigint AS updated_ms
      FROM pn_projects p
      LEFT JOIN pn_notes n ON n.project = p.name
      GROUP BY p.name, p.updated_ms
    `);
    const list = res.rows.map((r) => ({
      name: r.name,
      noteCount: Number(r.note_count) || 0,
      updatedMs: Number(r.updated_ms) || 0,
    }));
    if (list.length === 0) {
      const created = await this.createProject(DEFAULT_PROJECT);
      list.push(created);
    }
    return sortProjects(list);
  }

  async createProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const now = Date.now();
    await this.pool.query(
      'INSERT INTO pn_projects (name, created_ms, updated_ms) VALUES ($1, $2, $3) ON CONFLICT (name) DO NOTHING',
      [pCheck.value, now, now]
    );
    return { name: pCheck.value, noteCount: 0, updatedMs: now };
  }

  async renameProject(oldProject, newProject) {
    await this.init();
    const oldCheck = validateProjectName(oldProject);
    const newCheck = validateProjectName(newProject);
    if (!oldCheck.ok || !newCheck.ok) throw new Error('invalid_project_name');
    if (oldCheck.value === newCheck.value) return false;

    const client = await this.pool.connect();
    try {
      await client.query('BEGIN');
      const src = await client.query('SELECT name FROM pn_projects WHERE name = $1', [oldCheck.value]);
      if (src.rowCount === 0) {
        await client.query('ROLLBACK');
        return false;
      }
      const dst = await client.query('SELECT name FROM pn_projects WHERE name = $1', [newCheck.value]);
      if (dst.rowCount > 0) {
        await client.query('ROLLBACK');
        throw new Error('target_project_exists');
      }
      const now = Date.now();
      await client.query('INSERT INTO pn_projects (name, created_ms, updated_ms) VALUES ($1, $2, $3)', [
        newCheck.value,
        now,
        now,
      ]);
      await client.query('UPDATE pn_notes SET project = $1 WHERE project = $2', [newCheck.value, oldCheck.value]);
      await client.query('DELETE FROM pn_projects WHERE name = $1', [oldCheck.value]);
      await client.query('COMMIT');
      return true;
    } catch (err) {
      await client.query('ROLLBACK');
      throw err;
    } finally {
      client.release();
    }
  }

  async deleteProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const client = await this.pool.connect();
    try {
      await client.query('BEGIN');
      await client.query('DELETE FROM pn_notes WHERE project = $1', [pCheck.value]);
      const delRes = await client.query('DELETE FROM pn_projects WHERE name = $1', [pCheck.value]);
      await client.query('COMMIT');
      const countRes = await this.pool.query('SELECT COUNT(*)::int AS cnt FROM pn_projects');
      if ((countRes.rows[0]?.cnt || 0) === 0) {
        await this.createProject(DEFAULT_PROJECT);
      }
      return delRes.rowCount > 0;
    } catch (err) {
      await client.query('ROLLBACK');
      throw err;
    } finally {
      client.release();
    }
  }

  async listNoteSummaries(projectOpt = '') {
    await this.init();
    let res;
    if (projectOpt) {
      const pCheck = validateProjectName(projectOpt);
      if (!pCheck.ok) throw new Error(pCheck.error);
      res = await this.pool.query(
        'SELECT project, note_id, content, title, pinned, updated_ms, created_ms, sha1 FROM pn_notes WHERE project = $1',
        [pCheck.value]
      );
    } else {
      res = await this.pool.query(
        'SELECT project, note_id, content, title, pinned, updated_ms, created_ms, sha1 FROM pn_notes'
      );
    }
    const list = res.rows.map((r) =>
      buildNoteSummaryRecord({
        project: r.project,
        noteId: r.note_id,
        content: r.content,
        title: r.title,
        pinned: Boolean(r.pinned),
        updatedMs: Number(r.updated_ms) || 0,
        createdMs: Number(r.created_ms) || 0,
        sha1: r.sha1,
      })
    );
    return sortNoteSummaries(list);
  }

  async getNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return null;
    const res = await this.pool.query(
      'SELECT project, note_id, content, title, pinned, updated_ms, created_ms, sha1 FROM pn_notes WHERE project = $1 AND note_id = $2',
      [pCheck.value, idCheck.value]
    );
    if (res.rowCount === 0) return null;
    const r = res.rows[0];
    return {
      ...buildNoteSummaryRecord({
        project: r.project,
        noteId: r.note_id,
        content: r.content,
        title: r.title,
        pinned: Boolean(r.pinned),
        updatedMs: Number(r.updated_ms) || 0,
        createdMs: Number(r.created_ms) || 0,
        sha1: r.sha1,
      }),
      content: r.content,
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

    const ts = Number(updatedMs) > 0 ? Number(updatedMs) : Date.now();
    const title = extractTitle(cCheck.value, idCheck.value);
    const sha1 = sha1Hex(Buffer.from(cCheck.value, 'utf8'));
    await this.pool.query(
      'INSERT INTO pn_projects (name, created_ms, updated_ms) VALUES ($1, $2, $3) ON CONFLICT (name) DO UPDATE SET updated_ms = GREATEST(pn_projects.updated_ms, EXCLUDED.updated_ms)',
      [pCheck.value, ts, ts]
    );
    await this.pool.query(
      `INSERT INTO pn_notes (project, note_id, content, title, pinned, updated_ms, created_ms, sha1)
       VALUES ($1, $2, $3, $4, $5, $6, $7, $8)
       ON CONFLICT (project, note_id) DO UPDATE
       SET content = EXCLUDED.content,
           title = EXCLUDED.title,
           pinned = EXCLUDED.pinned,
           updated_ms = EXCLUDED.updated_ms,
           sha1 = EXCLUDED.sha1`,
      [pCheck.value, idCheck.value, cCheck.value, title, Boolean(pinned), ts, ts, sha1]
    );
    return this.getNote(pCheck.value, idCheck.value);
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
    const title = extractTitle(cCheck.value, idCheck.value);
    const sha1 = sha1Hex(Buffer.from(cCheck.value, 'utf8'));
    await this.pool.query(
      'INSERT INTO pn_projects (name, created_ms, updated_ms) VALUES ($1, $2, $3) ON CONFLICT (name) DO NOTHING',
      [pCheck.value, ts, ts]
    );
    const ins = await this.pool.query(
      `INSERT INTO pn_notes (project, note_id, content, title, pinned, updated_ms, created_ms, sha1)
       VALUES ($1, $2, $3, $4, $5, $6, $7, $8)
       ON CONFLICT (project, note_id) DO NOTHING
       RETURNING note_id`,
      [pCheck.value, idCheck.value, cCheck.value, title, Boolean(pinned), ts, ts, sha1]
    );
    if (ins.rowCount === 0) {
      return { status: 'exists' };
    }
    const note = await this.getNote(pCheck.value, idCheck.value);
    return { status: 'inserted', note };
  }

  async setNotePinned(project, noteId, pinned) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return null;
    const res = await this.pool.query(
      'UPDATE pn_notes SET pinned = $1, updated_ms = $2 WHERE project = $3 AND note_id = $4 RETURNING note_id',
      [Boolean(pinned), Date.now(), pCheck.value, idCheck.value]
    );
    if (res.rowCount === 0) return null;
    return this.getNote(pCheck.value, idCheck.value);
  }

  async deleteNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return false;
    const res = await this.pool.query('DELETE FROM pn_notes WHERE project = $1 AND note_id = $2', [
      pCheck.value,
      idCheck.value,
    ]);
    return res.rowCount > 0;
  }

  async listAssets() {
    await this.init();
    const res = await this.pool.query('SELECT name FROM pn_assets ORDER BY name ASC');
    return res.rows.map((r) => r.name);
  }

  async getAsset(assetName) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) return null;
    const res = await this.pool.query('SELECT name, mime, data FROM pn_assets WHERE name = $1', [c.value]);
    if (res.rowCount === 0) return null;
    const buf = Buffer.from(res.rows[0].data);
    const fmt = detectSafeImageFormat(buf);
    if (!fmt) return null;
    return { name: res.rows[0].name, mime: fmt.mime, buffer: buf };
  }

  async saveAssetIfMissing(assetName, buffer) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) throw new Error(c.error);
    const fmt = detectSafeImageFormat(buffer);
    if (!fmt) throw new Error('invalid_image_binary');
    const ins = await this.pool.query(
      `INSERT INTO pn_assets (name, mime, data, size_bytes, created_ms)
       VALUES ($1, $2, $3, $4, $5)
       ON CONFLICT (name) DO NOTHING
       RETURNING name`,
      [c.value, fmt.mime, buffer, buffer.length, Date.now()]
    );
    return { status: ins.rowCount > 0 ? 'inserted' : 'exists', name: c.value, mime: fmt.mime };
  }

  async checkRateLimit(bucketKey, nowMs = Date.now()) {
    await this.init();
    const res = await this.pool.query(
      'SELECT fail_count, first_fail_ms, lock_until_ms FROM pn_rate_limits WHERE bucket_key = $1',
      [bucketKey]
    );
    if (res.rowCount === 0) return { allowed: true, retryAfterSec: 0, failCount: 0 };
    const row = res.rows[0];
    const lockUntilMs = Number(row.lock_until_ms) || 0;
    const firstFailMs = Number(row.first_fail_ms) || 0;
    const failCount = Number(row.fail_count) || 0;
    if (lockUntilMs > nowMs) {
      return {
        allowed: false,
        retryAfterSec: Math.max(1, Math.ceil((lockUntilMs - nowMs) / 1000)),
        failCount,
      };
    }
    if (nowMs - firstFailMs > 15 * 60_000) {
      await this.pool.query('DELETE FROM pn_rate_limits WHERE bucket_key = $1', [bucketKey]);
      return { allowed: true, retryAfterSec: 0, failCount: 0 };
    }
    return { allowed: true, retryAfterSec: 0, failCount };
  }

  async recordAuthFailure(bucketKey, nowMs = Date.now()) {
    await this.init();
    const prev = await this.checkRateLimit(bucketKey, nowMs);
    const res = await this.pool.query(
      'SELECT fail_count, first_fail_ms FROM pn_rate_limits WHERE bucket_key = $1',
      [bucketKey]
    );
    let failCount = 1;
    let firstFailMs = nowMs;
    if (res.rowCount > 0 && nowMs - Number(res.rows[0].first_fail_ms) <= 15 * 60_000) {
      failCount = Number(res.rows[0].fail_count) + 1;
      firstFailMs = Number(res.rows[0].first_fail_ms);
    }
    let lockMs = 0;
    if (failCount >= 12) lockMs = 15 * 60_000;
    else if (failCount >= 8) lockMs = 5 * 60_000;
    else if (failCount >= 5) lockMs = 60_000;
    const lockUntilMs = lockMs > 0 ? nowMs + lockMs : 0;
    await this.pool.query(
      `INSERT INTO pn_rate_limits (bucket_key, fail_count, first_fail_ms, lock_until_ms)
       VALUES ($1, $2, $3, $4)
       ON CONFLICT (bucket_key) DO UPDATE
       SET fail_count = EXCLUDED.fail_count,
           first_fail_ms = EXCLUDED.first_fail_ms,
           lock_until_ms = EXCLUDED.lock_until_ms`,
      [bucketKey, failCount, firstFailMs, lockUntilMs]
    );
    return { failCount, firstFailMs, lockUntilMs, prevFailCount: prev.failCount };
  }

  async clearAuthFailures(bucketKey) {
    await this.init();
    await this.pool.query('DELETE FROM pn_rate_limits WHERE bucket_key = $1', [bucketKey]);
  }

  async recordReplayNonceIfFresh(nonce, expiresMs, nowMs = Date.now()) {
    await this.init();
    await this.pool.query('DELETE FROM pn_nonces WHERE expires_ms <= $1', [nowMs]);
    const ins = await this.pool.query(
      'INSERT INTO pn_nonces (nonce, expires_ms) VALUES ($1, $2) ON CONFLICT (nonce) DO NOTHING RETURNING nonce',
      [nonce, expiresMs]
    );
    return ins.rowCount > 0;
  }
}
