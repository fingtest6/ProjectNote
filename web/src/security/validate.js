import crypto from 'node:crypto';

export const MAX_NOTE_BYTES = 2 * 1024 * 1024;      // 2 MiB per note payload
export const MAX_SYNC_PUSH_BYTES = 4 * 1024 * 1024; // 4 MiB batch push (< Vercel 4.5 MB limit)
export const MAX_ASSET_BYTES = 4 * 1024 * 1024;     // 4 MiB per image (< Vercel 4.5 MB limit)
export const MAX_AUTH_BYTES = 16 * 1024;            // 16 KiB login payload
export const MAX_JSON_DEPTH = 6;

const NOTE_ID_RX = /^[A-Za-z0-9][A-Za-z0-9_-]{0,79}$/;
const ASSET_NAME_RX = /^[a-f0-9]{16,40}\.(png|jpg|jpeg|webp|gif)$/i;
const FORBIDDEN_PROJECT_CHARS_RX = /[\\/:*?"<>|\x00-\x1F\x7F]/;
const FORBIDDEN_JSON_KEYS = new Set(['__proto__', 'constructor', 'prototype']);

export function hasForbiddenControlChars(str, { allowNewlines = false } = {}) {
  if (typeof str !== 'string') return true;
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code === 0 || code === 0x7f) return true;
    if (code < 0x20) {
      if (allowNewlines && (code === 0x09 || code === 0x0a || code === 0x0d)) {
        continue;
      }
      return true;
    }
  }
  return false;
}

export function validateProjectName(raw) {
  if (typeof raw !== 'string') return { ok: false, error: 'invalid_project_type' };
  if (hasForbiddenControlChars(raw)) return { ok: false, error: 'invalid_project_chars' };
  const trimmed = raw.trim();
  if (!trimmed || trimmed.length > 64) {
    return { ok: false, error: 'invalid_project_length' };
  }
  if (
    trimmed === '.' ||
    trimmed === '..' ||
    trimmed.includes('..') ||
    trimmed.startsWith('.') ||
    trimmed.endsWith('.') ||
    FORBIDDEN_PROJECT_CHARS_RX.test(trimmed)
  ) {
    return { ok: false, error: 'invalid_project_name' };
  }
  return { ok: true, value: trimmed };
}

export function validateNoteId(raw) {
  if (typeof raw !== 'string') return { ok: false, error: 'invalid_note_id_type' };
  if (hasForbiddenControlChars(raw)) return { ok: false, error: 'invalid_note_id_chars' };
  const trimmed = raw.trim();
  if (!NOTE_ID_RX.test(trimmed)) {
    return { ok: false, error: 'invalid_note_id_format' };
  }
  return { ok: true, value: trimmed };
}

export function validateAssetName(raw) {
  if (typeof raw !== 'string') return { ok: false, error: 'invalid_asset_type' };
  if (hasForbiddenControlChars(raw)) return { ok: false, error: 'invalid_asset_chars' };
  const trimmed = raw.trim();
  if (!ASSET_NAME_RX.test(trimmed)) {
    return { ok: false, error: 'invalid_asset_format' };
  }
  return { ok: true, value: trimmed.toLowerCase() };
}

export function validateNoteContent(raw) {
  if (typeof raw !== 'string') return { ok: false, error: 'invalid_content_type' };
  if (raw.includes('\0')) return { ok: false, error: 'null_byte_in_content' };
  const byteLen = Buffer.byteLength(raw, 'utf8');
  if (byteLen > MAX_NOTE_BYTES) return { ok: false, error: 'note_too_large' };
  const normalized = raw.replace(/\r\n/g, '\n').replace(/\r/g, '\n');
  return { ok: true, value: normalized };
}

/**
 * Parses JSON strictly, rejecting prototype-pollution keys and excessive depth.
 */
export function safeJsonParse(rawText, { maxBytes = MAX_NOTE_BYTES, maxDepth = MAX_JSON_DEPTH } = {}) {
  if (typeof rawText !== 'string') return { ok: false, error: 'invalid_body_encoding' };
  if (Buffer.byteLength(rawText, 'utf8') > maxBytes) {
    return { ok: false, error: 'payload_too_large' };
  }
  let parsed;
  try {
    parsed = JSON.parse(rawText, (key, value) => {
      if (FORBIDDEN_JSON_KEYS.has(key)) {
        throw new Error('forbidden_json_key');
      }
      return value;
    });
  } catch (err) {
    return { ok: false, error: err?.message === 'forbidden_json_key' ? 'forbidden_json_key' : 'invalid_json' };
  }

  function checkDepthAndSanitize(val, depth) {
    if (depth > maxDepth) {
      throw new Error('json_depth_exceeded');
    }
    if (val === null || typeof val !== 'object') {
      return val;
    }
    if (Array.isArray(val)) {
      return val.map((item) => checkDepthAndSanitize(item, depth + 1));
    }
    const clean = Object.create(null);
    for (const key of Object.keys(val)) {
      if (FORBIDDEN_JSON_KEYS.has(key)) {
        throw new Error('forbidden_json_key');
      }
      clean[key] = checkDepthAndSanitize(val[key], depth + 1);
    }
    return clean;
  }

  try {
    const clean = checkDepthAndSanitize(parsed, 0);
    if (!clean || typeof clean !== 'object' || Array.isArray(clean)) {
      return { ok: false, error: 'json_object_required' };
    }
    return { ok: true, value: clean };
  } catch (err) {
    return { ok: false, error: err?.message || 'invalid_json_structure' };
  }
}

/**
 * Inspects image magic bytes strictly so SVG/HTML/JS polyglots are never accepted.
 */
export function detectSafeImageFormat(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 12 || buf.length > MAX_ASSET_BYTES) {
    return null;
  }
  // Reject leading XML/HTML/SVG signatures immediately
  const headText = buf.subarray(0, Math.min(256, buf.length)).toString('utf8').trimStart().toLowerCase();
  if (headText.startsWith('<svg') || headText.startsWith('<?xml') || headText.startsWith('<html') || headText.startsWith('<!doctype')) {
    return null;
  }

  // PNG: 89 50 4E 47 0D 0A 1A 0A
  if (
    buf[0] === 0x89 && buf[1] === 0x50 && buf[2] === 0x4e && buf[3] === 0x47 &&
    buf[4] === 0x0d && buf[5] === 0x0a && buf[6] === 0x1a && buf[7] === 0x0a
  ) {
    return { ext: 'png', mime: 'image/png' };
  }
  // JPEG: FF D8 FF
  if (buf[0] === 0xff && buf[1] === 0xd8 && buf[2] === 0xff) {
    return { ext: 'jpg', mime: 'image/jpeg' };
  }
  // GIF87a / GIF89a
  if (
    buf[0] === 0x47 && buf[1] === 0x49 && buf[2] === 0x46 && buf[3] === 0x38 &&
    (buf[4] === 0x37 || buf[4] === 0x39) && buf[5] === 0x61
  ) {
    return { ext: 'gif', mime: 'image/gif' };
  }
  // RIFF....WEBP
  if (
    buf[0] === 0x52 && buf[1] === 0x49 && buf[2] === 0x46 && buf[3] === 0x46 &&
    buf[8] === 0x57 && buf[9] === 0x45 && buf[10] === 0x42 && buf[11] === 0x50
  ) {
    return { ext: 'webp', mime: 'image/webp' };
  }
  return null;
}

export function sha1Hex(input) {
  return crypto.createHash('sha1').update(input).digest('hex');
}

export function extractTitle(content, fallbackId) {
  const lines = String(content || '').split('\n');
  for (const rawLine of lines) {
    let t = rawLine.trim();
    if (!t) continue;
    t = t.replace(/^#+\s*/, '').replace(/\*\*/g, '').replace(/__/g, '').replace(/`/g, '').trim();
    if (t) return t.slice(0, 80);
  }
  return fallbackId;
}

export function extractAssetNames(content) {
  if (typeof content !== 'string' || !content.includes('assets/')) return [];
  const rx = /assets\/([A-Za-z0-9_.-]+)/g;
  const out = [];
  const seen = new Set();
  let match;
  while ((match = rx.exec(content)) !== null) {
    const check = validateAssetName(match[1]);
    if (check.ok && !seen.has(check.value)) {
      seen.add(check.value);
      out.push(check.value);
    }
  }
  return out;
}

export function extractTodoSummary(content, maxRows = 6) {
  const lines = String(content || '').split('\n');
  const rows = [];
  let inFence = false;
  const todoRx = /^\s*[-*+]\s+\[([\sxX])\]\s*(.*)$/;
  for (let i = 0; i < lines.length; i += 1) {
    const trimmed = lines[i].trim();
    if (trimmed.startsWith('```')) {
      inFence = !inFence;
      continue;
    }
    if (inFence || !trimmed) continue;
    const m = todoRx.exec(lines[i]);
    if (m) {
      rows.push({
        isTodo: true,
        checked: m[1].toLowerCase() === 'x',
        lineIndex: i,
        text: m[2].trim().slice(0, 140),
      });
      if (rows.length >= maxRows) break;
    }
  }
  return rows;
}

export function extractPreviewText(content, maxLines = 4) {
  const lines = String(content || '').split('\n');
  const out = [];
  let skippedTitle = false;
  let inFence = false;
  for (const rawLine of lines) {
    const t = rawLine.trim();
    if (t.startsWith('```')) {
      inFence = !inFence;
      continue;
    }
    if (inFence || !t) continue;
    if (!skippedTitle && t.startsWith('#')) {
      skippedTitle = true;
      continue;
    }
    if (!skippedTitle) {
      skippedTitle = true;
      continue;
    }
    if (/^!\[[^\]]*\]\([^)]+\)$/.test(t)) continue;
    const cleaned = t
      .replace(/^\s*[-*+]\s+\[[\sxX]\]\s*/, '')
      .replace(/^\s*[-*+]\s+/, '')
      .replace(/^>\s*/, '')
      .replace(/\*\*/g, '')
      .replace(/`/g, '')
      .trim();
    if (cleaned) {
      out.push(cleaned);
      if (out.length >= maxLines) break;
    }
  }
  return out.join('\n').slice(0, 320);
}

export function buildNoteSummaryRecord(note) {
  const assetNames = extractAssetNames(note.content);
  return {
    project: note.project,
    noteId: note.noteId,
    title: note.title || extractTitle(note.content, note.noteId),
    preview: extractPreviewText(note.content),
    todos: extractTodoSummary(note.content),
    imageCount: assetNames.length,
    assets: assetNames,
    pinned: Boolean(note.pinned),
    updatedMs: Number(note.updatedMs) || 0,
    createdMs: Number(note.createdMs) || Number(note.updatedMs) || 0,
    sha1: note.sha1 || sha1Hex(Buffer.from(note.content || '', 'utf8')),
  };
}

export function generateNoteId() {
  const ts = Date.now();
  const rnd = crypto.randomBytes(4).toString('hex');
  return `note_${ts}_${rnd}`;
}
