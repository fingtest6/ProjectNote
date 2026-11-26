import fs from 'node:fs/promises';
import path from 'node:path';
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

export class LocalFileStorage {
  constructor(rootDir) {
    this.driverName = 'local';
    this.rootDir = path.resolve(rootDir);
    this.projectsDir = path.join(this.rootDir, 'projects');
    this.assetsDir = path.join(this.rootDir, 'assets');
    this.guards = createMemoryGuards();
  }

  async init() {
    await fs.mkdir(this.projectsDir, { recursive: true });
    await fs.mkdir(this.assetsDir, { recursive: true });
    const entries = await fs.readdir(this.projectsDir, { withFileTypes: true });
    const hasDir = entries.some((e) => e.isDirectory());
    if (!hasDir) {
      await fs.mkdir(path.join(this.projectsDir, DEFAULT_PROJECT), { recursive: true });
    }
  }

  async _safeResolveInside(baseDir, ...segments) {
    const resolvedBase = path.resolve(baseDir);
    const target = path.resolve(resolvedBase, ...segments);
    if (!target.startsWith(resolvedBase + path.sep)) {
      throw new Error('path_traversal_blocked');
    }
    // Reject symlinks anywhere along relative path to prevent symlink escape
    let cur = resolvedBase;
    for (const seg of segments) {
      cur = path.join(cur, seg);
      try {
        const st = await fs.lstat(cur);
        if (st.isSymbolicLink()) {
          throw new Error('symlink_blocked');
        }
      } catch (err) {
        if (err && err.code === 'ENOENT') break;
        if (err?.message === 'symlink_blocked') throw err;
      }
    }
    return target;
  }

  async _readLayout(project) {
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const layoutPath = await this._safeResolveInside(this.projectsDir, pCheck.value, '_layout.json');
    try {
      const raw = await fs.readFile(layoutPath, 'utf8');
      const obj = JSON.parse(raw);
      return obj && typeof obj === 'object' && !Array.isArray(obj) ? obj : {};
    } catch {
      return {};
    }
  }

  async _writeLayout(project, layoutObj) {
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const layoutPath = await this._safeResolveInside(this.projectsDir, pCheck.value, '_layout.json');
    const tmp = `${layoutPath}.${process.pid}.${Date.now()}.tmp`;
    await fs.writeFile(tmp, JSON.stringify(layoutObj, null, 2), 'utf8');
    await fs.rename(tmp, layoutPath);
  }

  async listProjects() {
    await this.init();
    const entries = await fs.readdir(this.projectsDir, { withFileTypes: true });
    const out = [];
    for (const ent of entries) {
      if (!ent.isDirectory() || ent.isSymbolicLink()) continue;
      const pCheck = validateProjectName(ent.name);
      if (!pCheck.ok) continue;
      const projDir = await this._safeResolveInside(this.projectsDir, pCheck.value);
      const files = await fs.readdir(projDir, { withFileTypes: true });
      const mdFiles = files.filter((f) => f.isFile() && f.name.endsWith('.md'));
      let maxUpdated = 0;
      const layout = await this._readLayout(pCheck.value);
      for (const mf of mdFiles) {
        const id = mf.name.slice(0, -3);
        const rec = layout[id];
        if (rec && Number(rec.updatedMs) > maxUpdated) {
          maxUpdated = Number(rec.updatedMs);
        }
      }
      out.push({
        name: pCheck.value,
        noteCount: mdFiles.length,
        updatedMs: maxUpdated,
      });
    }
    return sortProjects(out);
  }

  async createProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const projDir = await this._safeResolveInside(this.projectsDir, pCheck.value);
    await fs.mkdir(projDir, { recursive: true });
    return { name: pCheck.value, noteCount: 0, updatedMs: Date.now() };
  }

  async renameProject(oldProject, newProject) {
    await this.init();
    const oldCheck = validateProjectName(oldProject);
    const newCheck = validateProjectName(newProject);
    if (!oldCheck.ok || !newCheck.ok) throw new Error('invalid_project_name');
    if (oldCheck.value === newCheck.value) return false;
    const oldDir = await this._safeResolveInside(this.projectsDir, oldCheck.value);
    const newDir = await this._safeResolveInside(this.projectsDir, newCheck.value);
    try {
      await fs.access(oldDir);
    } catch {
      return false;
    }
    try {
      await fs.access(newDir);
      throw new Error('target_project_exists');
    } catch (err) {
      if (err?.message === 'target_project_exists') throw err;
    }
    await fs.rename(oldDir, newDir);
    return true;
  }

  async deleteProject(project) {
    await this.init();
    const pCheck = validateProjectName(project);
    if (!pCheck.ok) throw new Error(pCheck.error);
    const projDir = await this._safeResolveInside(this.projectsDir, pCheck.value);
    try {
      await fs.rm(projDir, { recursive: true, force: false });
    } catch {
      return false;
    }
    await this.init();
    return true;
  }

  async listNoteSummaries(projectOpt = '') {
    await this.init();
    const projects = projectOpt
      ? (() => {
          const c = validateProjectName(projectOpt);
          if (!c.ok) throw new Error(c.error);
          return [c.value];
        })()
      : (await this.listProjects()).map((p) => p.name);

    const summaries = [];
    for (const proj of projects) {
      const projDir = await this._safeResolveInside(this.projectsDir, proj);
      let entries = [];
      try {
        entries = await fs.readdir(projDir, { withFileTypes: true });
      } catch {
        continue;
      }
      const layout = await this._readLayout(proj);
      for (const ent of entries) {
        if (!ent.isFile() || !ent.name.endsWith('.md')) continue;
        const rawId = ent.name.slice(0, -3);
        const idCheck = validateNoteId(rawId);
        if (!idCheck.ok) continue;
        const notePath = await this._safeResolveInside(this.projectsDir, proj, `${idCheck.value}.md`);
        const [contentRaw, stat] = await Promise.all([
          fs.readFile(notePath, 'utf8'),
          fs.stat(notePath),
        ]);
        const nl = layout[idCheck.value] || {};
        const updatedMs = Number(nl.updatedMs) > 0 ? Number(nl.updatedMs) : Math.floor(stat.mtimeMs);
        summaries.push(
          buildNoteSummaryRecord({
            project: proj,
            noteId: idCheck.value,
            content: contentRaw,
            pinned: Boolean(nl.pinned),
            updatedMs,
            createdMs: Number(nl.createdMs) > 0 ? Number(nl.createdMs) : updatedMs,
          })
        );
      }
    }
    return sortNoteSummaries(summaries);
  }

  async getNote(project, noteId) {
    await this.init();
    const pCheck = validateProjectName(project);
    const idCheck = validateNoteId(noteId);
    if (!pCheck.ok || !idCheck.ok) return null;
    const notePath = await this._safeResolveInside(this.projectsDir, pCheck.value, `${idCheck.value}.md`);
    try {
      const [raw, stat, layout] = await Promise.all([
        fs.readFile(notePath, 'utf8'),
        fs.stat(notePath),
        this._readLayout(pCheck.value),
      ]);
      const cCheck = validateNoteContent(raw);
      const content = cCheck.ok ? cCheck.value : raw;
      const nl = layout[idCheck.value] || {};
      const updatedMs = Number(nl.updatedMs) > 0 ? Number(nl.updatedMs) : Math.floor(stat.mtimeMs);
      const summary = buildNoteSummaryRecord({
        project: pCheck.value,
        noteId: idCheck.value,
        content,
        pinned: Boolean(nl.pinned),
        updatedMs,
        createdMs: Number(nl.createdMs) > 0 ? Number(nl.createdMs) : updatedMs,
      });
      return {
        ...summary,
        content,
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

    const projDir = await this._safeResolveInside(this.projectsDir, pCheck.value);
    await fs.mkdir(projDir, { recursive: true });
    const notePath = await this._safeResolveInside(this.projectsDir, pCheck.value, `${idCheck.value}.md`);
    const tmp = `${notePath}.${process.pid}.${Date.now()}.tmp`;
    await fs.writeFile(tmp, cCheck.value, 'utf8');
    await fs.rename(tmp, notePath);

    const layout = await this._readLayout(pCheck.value);
    const prev = layout[idCheck.value] || {};
    const finalUpdated = Number(updatedMs) > 0 ? Number(updatedMs) : Date.now();
    layout[idCheck.value] = {
      ...prev,
      pinned: Boolean(pinned),
      updatedMs: finalUpdated,
      createdMs: Number(prev.createdMs) > 0 ? Number(prev.createdMs) : finalUpdated,
    };
    await this._writeLayout(pCheck.value, layout);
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

    const projDir = await this._safeResolveInside(this.projectsDir, pCheck.value);
    await fs.mkdir(projDir, { recursive: true });
    const notePath = await this._safeResolveInside(this.projectsDir, pCheck.value, `${idCheck.value}.md`);
    try {
      // Atomic exclusive create (O_CREAT | O_EXCL): never overwrites an existing note
      const fh = await fs.open(notePath, 'wx');
      try {
        await fh.writeFile(cCheck.value, 'utf8');
      } finally {
        await fh.close();
      }
    } catch (err) {
      if (err && err.code === 'EEXIST') {
        return { status: 'exists' };
      }
      throw err;
    }

    const layout = await this._readLayout(pCheck.value);
    const finalUpdated = Number(updatedMs) > 0 ? Number(updatedMs) : Date.now();
    layout[idCheck.value] = {
      pinned: Boolean(pinned),
      updatedMs: finalUpdated,
      createdMs: finalUpdated,
    };
    await this._writeLayout(pCheck.value, layout);
    const note = await this.getNote(pCheck.value, idCheck.value);
    return { status: 'inserted', note };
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
    const notePath = await this._safeResolveInside(this.projectsDir, pCheck.value, `${idCheck.value}.md`);
    try {
      await fs.unlink(notePath);
    } catch {
      return false;
    }
    const layout = await this._readLayout(pCheck.value);
    if (Object.prototype.hasOwnProperty.call(layout, idCheck.value)) {
      delete layout[idCheck.value];
      await this._writeLayout(pCheck.value, layout);
    }
    return true;
  }

  async listAssets() {
    await this.init();
    const files = await fs.readdir(this.assetsDir, { withFileTypes: true });
    const out = [];
    for (const f of files) {
      if (!f.isFile() || f.isSymbolicLink()) continue;
      const c = validateAssetName(f.name);
      if (c.ok) out.push(c.value);
    }
    return out.sort();
  }

  async getAsset(assetName) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) return null;
    const p = await this._safeResolveInside(this.assetsDir, c.value);
    try {
      const buf = await fs.readFile(p);
      const fmt = detectSafeImageFormat(buf);
      if (!fmt) return null;
      return { name: c.value, mime: fmt.mime, buffer: buf };
    } catch {
      return null;
    }
  }

  async saveAssetIfMissing(assetName, buffer) {
    await this.init();
    const c = validateAssetName(assetName);
    if (!c.ok) throw new Error(c.error);
    const fmt = detectSafeImageFormat(buffer);
    if (!fmt) throw new Error('invalid_image_binary');
    const p = await this._safeResolveInside(this.assetsDir, c.value);
    try {
      const fh = await fs.open(p, 'wx');
      try {
        await fh.writeFile(buffer);
      } finally {
        await fh.close();
      }
      return { status: 'inserted', name: c.value, mime: fmt.mime };
    } catch (err) {
      if (err && err.code === 'EEXIST') {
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
