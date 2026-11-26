import { renderSafeMarkdownHtml, sanitizeLocalAssetTarget } from '/markdown.js';

const ACCENT_PRESETS = [
  '极光绿',
  '克莱因蓝',
  '晚霞紫',
  '落日橙',
  '胭脂粉',
  '琥珀金',
  '薄荷青',
  '极简灰',
];

const SVG_NS = 'http://www.w3.org/2000/svg';

const ICON_SHAPES = {
  pin: [
    ['path', { d: 'M12 17v5' }],
    ['path', { d: 'M9 10.76a2 2 0 0 1-1.11 1.79l-1.78.9A2 2 0 0 0 5 15.24V16a1 1 0 0 0 1 1h12a1 1 0 0 0 1-1v-.76a2 2 0 0 0-1.11-1.79l-1.78-.9A2 2 0 0 1 15 10.76V7a1 1 0 0 1 1-1 2 2 0 0 0 0-4H8a2 2 0 0 0 0 4 1 1 0 0 1 1 1z' }],
  ],
  edit: [
    ['path', { d: 'M17 3a2.85 2.83 0 1 1 4 4L7.5 20.5 2 22l1.5-5.5Z' }],
    ['path', { d: 'm15 5 4 4' }],
  ],
  trash: [
    ['path', { d: 'M3 6h18' }],
    ['path', { d: 'M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6' }],
    ['path', { d: 'M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2' }],
  ],
  close: [
    ['path', { d: 'M18 6 6 18' }],
    ['path', { d: 'm6 6 12 12' }],
  ],
  sun: [
    ['circle', { cx: '12', cy: '12', r: '4' }],
    ['path', { d: 'M12 2v2' }],
    ['path', { d: 'M12 20v2' }],
    ['path', { d: 'm4.93 4.93 1.41 1.41' }],
    ['path', { d: 'm17.66 17.66 1.41 1.41' }],
    ['path', { d: 'M2 12h2' }],
    ['path', { d: 'M20 12h2' }],
    ['path', { d: 'm6.34 17.66-1.41 1.41' }],
    ['path', { d: 'm19.07 4.93-1.41 1.41' }],
  ],
  moon: [['path', { d: 'M12 3a6 6 0 0 0 9 9 9 9 0 1 1-9-9Z' }]],
  laptop: [
    ['path', { d: 'M20 16V7a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v9m16 0H4m16 0 1.28 2.55a1 1 0 0 1-.9 1.45H3.62a1 1 0 0 1-.9-1.45L4 16' }],
  ],
  eye: [
    ['path', { d: 'M2 12s3-7 10-7 10 7 10 7-3 7-10 7-10-7-10-7Z' }],
    ['circle', { cx: '12', cy: '12', r: '3' }],
  ],
  eyeOff: [
    ['path', { d: 'M9.88 9.88a3 3 0 1 0 4.24 4.24' }],
    ['path', { d: 'M10.73 5.08A10.43 10.43 0 0 1 12 5c7 0 10 7 10 7a13.16 13.16 0 0 1-1.67 2.68' }],
    ['path', { d: 'M6.61 6.61A13.526 13.526 0 0 0 2 12s3 7 10 7a9.74 9.74 0 0 0 5.39-1.61' }],
    ['line', { x1: '2', x2: '22', y1: '2', y2: '22' }],
  ],
  check: [['path', { d: 'M20 6 9 17l-5-5' }]],
  image: [
    ['rect', { width: '18', height: '18', x: '3', y: '3', rx: '2', ry: '2' }],
    ['circle', { cx: '9', cy: '9', r: '2' }],
    ['path', { d: 'm21 15-3.086-3.086a2 2 0 0 0-2.828 0L6 21' }],
  ],
  download: [
    ['path', { d: 'M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4' }],
    ['polyline', { points: '7 10 12 15 17 10' }],
    ['line', { x1: '12', x2: '12', y1: '15', y2: '3' }],
  ],
  layers: [
    ['path', { d: 'm12.83 2.18a2 2 0 0 0-1.66 0L2.6 6.08a1 1 0 0 0 0 1.83l8.58 3.91a2 2 0 0 0 1.66 0l8.58-3.9a1 1 0 0 0 0-1.83Z' }],
    ['path', { d: 'm22 17.65-9.17 4.16a2 2 0 0 1-1.66 0L2 17.65' }],
    ['path', { d: 'm22 12.65-9.17 4.16a2 2 0 0 1-1.66 0L2 12.65' }],
  ],
  palette: [
    ['circle', { cx: '13.5', cy: '6.5', r: '.5', fill: 'currentColor' }],
    ['circle', { cx: '17.5', cy: '10.5', r: '.5', fill: 'currentColor' }],
    ['circle', { cx: '8.5', cy: '7.5', r: '.5', fill: 'currentColor' }],
    ['circle', { cx: '6.5', cy: '12.5', r: '.5', fill: 'currentColor' }],
    ['path', { d: 'M12 2C6.5 2 2 6.5 2 12s4.5 10 10 10c.926 0 1.648-.746 1.648-1.688 0-.437-.18-.835-.437-1.125-.29-.289-.438-.652-.438-1.125a1.64 1.64 0 0 1 1.668-1.668h1.996c3.051 0 5.555-2.503 5.555-5.554C21.965 6.012 17.461 2 12 2Z' }],
  ],
  plus: [
    ['path', { d: 'M5 12h14' }],
    ['path', { d: 'M12 5v14' }],
  ],
  checkSquare: [
    ['rect', { width: '18', height: '18', x: '3', y: '3', rx: '2' }],
    ['path', { d: 'm9 12 2 2 4-4' }],
  ],
  list: [
    ['line', { x1: '8', x2: '21', y1: '6', y2: '6' }],
    ['line', { x1: '8', x2: '21', y1: '12', y2: '12' }],
    ['line', { x1: '8', x2: '21', y1: '18', y2: '18' }],
    ['line', { x1: '3', x2: '3.01', y1: '6', y2: '6' }],
    ['line', { x1: '3', x2: '3.01', y1: '12', y2: '12' }],
    ['line', { x1: '3', x2: '3.01', y1: '18', y2: '18' }],
  ],
  quote: [
    ['path', { d: 'M3 21c3 0 7-1 7-8V5c0-1.25-.756-2.017-2-2H4c-1.25 0-2 .75-2 1.972V11c0 1.25.75 2 2 2 1 0 1 0 1 1v1c0 1-1 2-2 2s-1 .008-1 1.031V20c0 1 0 1 1 1z' }],
    ['path', { d: 'M15 21c3 0 7-1 7-8V5c0-1.25-.757-2.017-2-2h-4c-1.25 0-2 .75-2 1.972V11c0 1.25.75 2 2 2h.75c0 2.25.25 4-2.75 4v3c0 1 0 1 1 1z' }],
  ],
  calendar: [
    ['rect', { width: '18', height: '18', x: '3', y: '4', rx: '2', ry: '2' }],
    ['line', { x1: '16', x2: '16', y1: '2', y2: '6' }],
    ['line', { x1: '8', x2: '8', y1: '2', y2: '6' }],
    ['line', { x1: '3', x2: '21', y1: '10', y2: '10' }],
  ],
};

function svgIcon(name, { size = 16, strokeWidth = 2, fill = 'none' } = {}) {
  const svg = document.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('viewBox', '0 0 24 24');
  svg.setAttribute('width', String(size));
  svg.setAttribute('height', String(size));
  svg.setAttribute('fill', fill);
  svg.setAttribute('stroke', 'currentColor');
  svg.setAttribute('stroke-width', String(strokeWidth));
  svg.setAttribute('stroke-linecap', 'round');
  svg.setAttribute('stroke-linejoin', 'round');
  svg.setAttribute('aria-hidden', 'true');
  for (const [tag, attrs] of ICON_SHAPES[name] || []) {
    const node = document.createElementNS(SVG_NS, tag);
    for (const [k, v] of Object.entries(attrs)) {
      node.setAttribute(k, v);
    }
    svg.appendChild(node);
  }
  return svg;
}

function setBtnIcon(btn, iconName, opts = {}) {
  btn.textContent = '';
  btn.appendChild(svgIcon(iconName, opts));
}

function getInitialThemeMode() {
  const saved = localStorage.getItem('pn_web_theme_mode');
  if (saved === 'light' || saved === 'dark' || saved === 'system') return saved;
  const legacy = localStorage.getItem('pn_web_dark');
  if (legacy === '1') return 'dark';
  if (legacy === '0') return 'light';
  return 'system';
}

function getInitialAccent() {
  const raw = localStorage.getItem('pn_web_accent');
  if (raw === null || raw === '') return 0;
  const parsed = Number(raw);
  return Number.isFinite(parsed) ? Math.max(0, Math.min(7, parsed)) : 0;
}

const colorSchemeMedia = window.matchMedia?.('(prefers-color-scheme: dark)');

const state = {
  authenticated: false,
  csrfToken: '',
  driver: '',
  projects: [],
  currentProject: localStorage.getItem('pn_web_project') || '项目便签',
  notes: [],
  filterMode: 0,
  searchOpen: false,
  searchQuery: '',
  themeMode: getInitialThemeMode(),
  accentIdx: getInitialAccent(),
};

const el = {
  loginView: document.getElementById('loginView'),
  appView: document.getElementById('appView'),
  loginForm: document.getElementById('loginForm'),
  passwordInput: document.getElementById('passwordInput'),
  togglePwdBtn: document.getElementById('togglePwdBtn'),
  loginError: document.getElementById('loginError'),
  loginSubmitBtn: document.getElementById('loginSubmitBtn'),
  projectPillBtn: document.getElementById('projectPillBtn'),
  currentProjectName: document.getElementById('currentProjectName'),
  btnSearchToggle: document.getElementById('btnSearchToggle'),
  searchBarWrap: document.getElementById('searchBarWrap'),
  searchInput: document.getElementById('searchInput'),
  btnClearSearch: document.getElementById('btnClearSearch'),
  btnImportMd: document.getElementById('btnImportMd'),
  btnDarkToggle: document.getElementById('btnDarkToggle'),
  btnThemePicker: document.getElementById('btnThemePicker'),
  btnRefresh: document.getElementById('btnRefresh'),
  btnLogout: document.getElementById('btnLogout'),
  boardHeading: document.getElementById('boardHeading'),
  noteCountBadge: document.getElementById('noteCountBadge'),
  driverBadge: document.getElementById('driverBadge'),
  filterGroup: document.getElementById('filterGroup'),
  cardsGrid: document.getElementById('cardsGrid'),
  emptyState: document.getElementById('emptyState'),
  emptyHeading: document.getElementById('emptyHeading'),
  emptyDesc: document.getElementById('emptyDesc'),
  emptyCreateBtn: document.getElementById('emptyCreateBtn'),
  emptyImportBtn: document.getElementById('emptyImportBtn'),
  fabNewNote: document.getElementById('fabNewNote'),
  importFileInput: document.getElementById('importFileInput'),
  editorImgInput: document.getElementById('editorImgInput'),
  modalHost: document.getElementById('modalHost'),
  toast: document.getElementById('toast'),
};

let toastTimer = null;
function showToast(message, isError = false) {
  el.toast.textContent = String(message || '');
  el.toast.classList.toggle('is-error', Boolean(isError));
  el.toast.classList.remove('hidden');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.toast.classList.add('hidden'), 2800);
}

function isEffectiveDark() {
  if (state.themeMode === 'dark') return true;
  if (state.themeMode === 'light') return false;
  return Boolean(colorSchemeMedia?.matches);
}

function applyThemeAttrs() {
  const dark = isEffectiveDark();
  document.documentElement.dataset.theme = dark ? 'dark' : 'light';
  document.documentElement.dataset.accent = String(state.accentIdx);
  setBtnIcon(el.btnDarkToggle, dark ? 'sun' : 'moon', { size: 17 });
  el.btnDarkToggle.title = dark ? '切换到浅色模式' : '切换到深色模式';
}

colorSchemeMedia?.addEventListener?.('change', () => {
  if (state.themeMode === 'system') applyThemeAttrs();
});

function setSearchOpen(open) {
  state.searchOpen = Boolean(open);
  el.searchBarWrap.classList.toggle('hidden', !state.searchOpen);
  el.btnSearchToggle.classList.toggle('is-active', state.searchOpen);
  if (state.searchOpen) {
    el.searchInput.focus();
  } else if (state.searchQuery) {
    state.searchQuery = '';
    el.searchInput.value = '';
    el.btnClearSearch.classList.add('hidden');
    renderCards();
  }
}

function lockToLogin(reason = '') {
  state.authenticated = false;
  state.csrfToken = '';
  state.notes = [];
  state.projects = [];
  el.cardsGrid.textContent = '';
  el.modalHost.textContent = '';
  el.appView.classList.add('hidden');
  el.loginView.classList.remove('hidden');
  el.passwordInput.value = '';
  if (reason) {
    el.loginError.textContent = reason;
    el.loginError.classList.remove('hidden');
  }
}

async function apiJson(path, { method = 'GET', body = null } = {}) {
  const headers = {};
  if (body !== null) {
    headers['Content-Type'] = 'application/json';
  }
  if (method !== 'GET' && method !== 'HEAD' && state.csrfToken) {
    headers['X-CSRF-Token'] = state.csrfToken;
  }
  const resp = await fetch(path, {
    method,
    credentials: 'same-origin',
    headers,
    body: body !== null ? JSON.stringify(body) : undefined,
  });
  let data = {};
  try {
    data = await resp.json();
  } catch {
    data = {};
  }
  if (resp.status === 401 && path !== '/api/auth/login') {
    lockToLogin('登录状态已失效，请重新验证密码。');
    throw new Error('unauthorized');
  }
  if (!resp.ok) {
    const err = new Error(data.message || data.error || `HTTP ${resp.status}`);
    err.status = resp.status;
    err.data = data;
    throw err;
  }
  return data;
}

function formatTime(ms) {
  if (!ms) return '';
  const d = new Date(Number(ms));
  const pad = (n) => String(n).padStart(2, '0');
  return `${pad(d.getMonth() + 1)}/${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

function driverLabel(driver) {
  switch (driver) {
    case 'blob': return 'Vercel Blob 加密 · 只增不删';
    case 'postgres': return 'Postgres 持久化 · 只增不删';
    case 'upstash': return 'Upstash KV · 只增不删';
    case 'local': return '本地开发库 · 只增不删';
    default: return '私密存储 · 只增不删';
  }
}

async function loadWorkspace() {
  const projData = await apiJson('/api/projects');
  state.projects = projData.projects || [];
  if (state.projects.length > 0 && !state.projects.some((p) => p.name === state.currentProject)) {
    state.currentProject = state.projects[0].name;
  }
  localStorage.setItem('pn_web_project', state.currentProject);
  el.currentProjectName.textContent = state.currentProject;
  el.boardHeading.textContent = state.currentProject;
  el.driverBadge.textContent = driverLabel(state.driver);

  const q = encodeURIComponent(state.currentProject);
  const notesData = await apiJson(`/api/notes?project=${q}`);
  state.notes = notesData.notes || [];
  renderCards();
}

function filteredNotes() {
  const kw = state.searchQuery.trim().toLowerCase();
  return state.notes.filter((n) => {
    if (state.filterMode === 1 && !n.pinned) return false;
    if (state.filterMode === 2 && !(n.imageCount > 0)) return false;
    if (kw) {
      const hay = `${n.title || ''}\n${n.preview || ''}\n${(n.todos || []).map((t) => t.text).join('\n')}`.toLowerCase();
      if (!hay.includes(kw)) return false;
    }
    return true;
  });
}

function renderCards() {
  const list = filteredNotes();
  el.noteCountBadge.textContent = String(list.length);
  el.cardsGrid.textContent = '';

  if (list.length === 0) {
    const hasCondition = Boolean(state.searchQuery.trim()) || state.filterMode !== 0;
    el.emptyHeading.textContent = hasCondition ? '未找到匹配便签' : '当前项目暂无便签';
    el.emptyDesc.textContent = hasCondition
      ? '请调整搜索关键词或切换筛选标签查看其他便签。'
      : '开始记录当前项目灵感，或直接从本地导入已有 Markdown 笔记。';
    el.emptyState.classList.remove('hidden');
    return;
  }
  el.emptyState.classList.add('hidden');

  const frag = document.createDocumentFragment();
  for (const note of list) {
    const card = document.createElement('article');
    card.className = `note-card touch-press animate-card-in${note.pinned ? ' is-pinned' : ''}`;
    card.dataset.noteId = note.noteId;

    const upper = document.createElement('div');

    // Top Row: Project Chip + Pinned Badge (matching NoteCard.tsx)
    const topRow = document.createElement('div');
    topRow.className = 'card-top-row';
    const projChip = document.createElement('div');
    projChip.className = 'card-project-chip';
    const projDot = document.createElement('span');
    projDot.className = 'card-project-chip-dot';
    const projTxt = document.createElement('span');
    projTxt.textContent = note.project || state.currentProject;
    projChip.append(projDot, projTxt);
    topRow.appendChild(projChip);

    if (note.pinned) {
      const tag = document.createElement('span');
      tag.className = 'pin-tag';
      tag.title = '已置顶便签';
      tag.append(svgIcon('pin', { size: 11, fill: 'currentColor' }));
      const tagLbl = document.createElement('span');
      tagLbl.textContent = '置顶';
      tag.appendChild(tagLbl);
      topRow.appendChild(tag);
    }
    upper.appendChild(topRow);

    // Note Title
    const title = document.createElement('h3');
    title.className = 'card-title';
    title.textContent = note.title || note.noteId || '无标题便签';
    upper.appendChild(title);

    // Preview Snippet
    if (note.preview) {
      const pre = document.createElement('p');
      pre.className = 'card-preview';
      pre.textContent = note.preview;
      upper.appendChild(pre);
    }

    // Interactive Todos
    if (note.todos && note.todos.length > 0) {
      const todoBox = document.createElement('div');
      todoBox.className = 'card-todos';
      for (const td of note.todos.slice(0, 4)) {
        const row = document.createElement('div');
        row.className = `card-todo-row${td.checked ? ' is-done' : ''}`;
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'md-todo-toggle touch-press-subtle';
        btn.setAttribute('aria-pressed', td.checked ? 'true' : 'false');
        btn.textContent = td.checked ? '✓' : '';
        btn.addEventListener('click', async (ev) => {
          ev.stopPropagation();
          try {
            await apiJson('/api/note/toggle-todo', {
              method: 'POST',
              body: { project: note.project, noteId: note.noteId, lineIndex: td.lineIndex },
            });
            await loadWorkspace();
          } catch (err) {
            showToast(err.message, true);
          }
        });
        const lbl = document.createElement('span');
        lbl.textContent = td.text;
        row.append(btn, lbl);
        todoBox.appendChild(row);
      }
      upper.appendChild(todoBox);
    }

    // Cover Thumbnail (matching NoteCard.tsx clean h-32 cover)
    const firstValidAsset = (note.assets || [])
      .map((aName) => sanitizeLocalAssetTarget(`assets/${aName}`))
      .find(Boolean);
    if (firstValidAsset) {
      const coverWrap = document.createElement('div');
      coverWrap.className = 'card-cover-wrap';
      const img = document.createElement('img');
      img.className = 'card-cover';
      img.src = firstValidAsset.url;
      img.alt = '便签缩略图';
      img.loading = 'lazy';
      coverWrap.appendChild(img);
      upper.appendChild(coverWrap);
    }

    // Subtle Image Count Badge
    if (note.imageCount > 0) {
      const metaRow = document.createElement('div');
      metaRow.className = 'card-meta-chips';
      const chip = document.createElement('span');
      chip.className = 'meta-chip';
      chip.appendChild(svgIcon('image', { size: 12 }));
      const chipLbl = document.createElement('span');
      chipLbl.textContent = `${note.imageCount} 张图片`;
      chip.appendChild(chipLbl);
      metaRow.appendChild(chip);
      upper.appendChild(metaRow);
    }

    card.appendChild(upper);

    // Card Footer: Monospace timestamp + SVG icon actions
    const foot = document.createElement('div');
    foot.className = 'card-foot';
    const timeEl = document.createElement('span');
    timeEl.className = 'card-time';
    timeEl.textContent = formatTime(note.updatedMs);

    const acts = document.createElement('div');
    acts.className = 'card-foot-actions';

    const btnPin = document.createElement('button');
    btnPin.type = 'button';
    btnPin.className = `card-icon-btn touch-press-subtle${note.pinned ? ' is-pinned' : ''}`;
    btnPin.title = note.pinned ? '取消置顶' : '置顶';
    btnPin.appendChild(svgIcon('pin', { size: 14, fill: note.pinned ? 'currentColor' : 'none' }));
    btnPin.addEventListener('click', async (ev) => {
      ev.stopPropagation();
      try {
        await apiJson('/api/note/pin', {
          method: 'POST',
          body: { project: note.project, noteId: note.noteId, pinned: !note.pinned },
        });
        await loadWorkspace();
      } catch (err) {
        showToast(err.message, true);
      }
    });

    const btnEdit = document.createElement('button');
    btnEdit.type = 'button';
    btnEdit.className = 'card-icon-btn touch-press-subtle';
    btnEdit.title = '编辑便签';
    btnEdit.appendChild(svgIcon('edit', { size: 14 }));
    btnEdit.addEventListener('click', async (ev) => {
      ev.stopPropagation();
      await openNoteEditor(note.project, note.noteId);
    });

    const btnDel = document.createElement('button');
    btnDel.type = 'button';
    btnDel.className = 'card-icon-btn danger touch-press-subtle';
    btnDel.title = '删除云端便签';
    btnDel.appendChild(svgIcon('trash', { size: 14 }));
    btnDel.addEventListener('click', (ev) => {
      ev.stopPropagation();
      openConfirmModal(
        '删除网页端便签',
        `确定从网页端删除「${note.title || note.noteId}」吗？\n\n安全提示：网页端删除仅清除云端副本，桌面/安卓客户端不会同步删除该便签。`,
        async () => {
          await apiJson(`/api/note?project=${encodeURIComponent(note.project)}&noteId=${encodeURIComponent(note.noteId)}`, {
            method: 'DELETE',
          });
          showToast('已仅从网页端删除该便签');
          await loadWorkspace();
        }
      );
    });

    acts.append(btnPin, btnEdit, btnDel);
    foot.append(timeEl, acts);
    card.appendChild(foot);

    card.addEventListener('click', () => openNotePreview(note.project, note.noteId));
    frag.appendChild(card);
  }
  el.cardsGrid.appendChild(frag);
}

function closeAllModals() {
  el.modalHost.textContent = '';
}

function createModalFrame(titleText, { compact = false, iconName = null } = {}) {
  closeAllModals();
  const backdrop = document.createElement('div');
  backdrop.className = 'modal-backdrop animate-fade-scale';
  backdrop.addEventListener('click', (ev) => {
    if (ev.target === backdrop) closeAllModals();
  });

  const card = document.createElement('div');
  card.className = `modal-card animate-slide-up-spring${compact ? ' compact' : ''}`;

  const dragBar = document.createElement('div');
  dragBar.className = 'modal-drag-bar';
  const dragPill = document.createElement('div');
  dragPill.className = 'modal-drag-pill';
  dragBar.appendChild(dragPill);

  const head = document.createElement('div');
  head.className = 'modal-head';

  const titleWrap = document.createElement('div');
  titleWrap.className = 'modal-title-wrap';
  if (iconName) {
    const ic = svgIcon(iconName, { size: 17 });
    ic.classList.add('modal-head-icon');
    titleWrap.appendChild(ic);
  }
  const title = document.createElement('h3');
  title.className = 'modal-title';
  title.textContent = titleText;
  titleWrap.appendChild(title);

  const headActions = document.createElement('div');
  headActions.className = 'modal-head-actions';

  const btnClose = document.createElement('button');
  btnClose.type = 'button';
  btnClose.className = 'icon-btn touch-press';
  btnClose.title = '关闭';
  btnClose.appendChild(svgIcon('close', { size: 16 }));
  btnClose.addEventListener('click', closeAllModals);
  headActions.appendChild(btnClose);

  head.append(titleWrap, headActions);

  const body = document.createElement('div');
  body.className = 'modal-body';

  const foot = document.createElement('div');
  foot.className = 'modal-foot';

  card.append(dragBar, head, body, foot);
  backdrop.appendChild(card);
  el.modalHost.appendChild(backdrop);

  return { backdrop, card, headActions, btnClose, body, foot, titleEl: title };
}

function openConfirmModal(titleText, message, onConfirm) {
  const { body, foot } = createModalFrame(titleText, { compact: true });
  const p = document.createElement('p');
  p.className = 'md-p';
  p.textContent = message;
  body.appendChild(p);

  const btnCancel = document.createElement('button');
  btnCancel.type = 'button';
  btnCancel.className = 'btn touch-press';
  btnCancel.textContent = '取消';
  btnCancel.addEventListener('click', closeAllModals);

  const btnOk = document.createElement('button');
  btnOk.type = 'button';
  btnOk.className = 'btn btn-danger touch-press';
  btnOk.textContent = '确认';
  btnOk.addEventListener('click', async () => {
    btnOk.disabled = true;
    try {
      await onConfirm();
      closeAllModals();
    } catch (err) {
      showToast(err.message, true);
      btnOk.disabled = false;
    }
  });
  foot.append(btnCancel, btnOk);
}

function openLightbox(srcUrl) {
  closeAllModals();
  const backdrop = document.createElement('div');
  backdrop.className = 'modal-backdrop animate-fade-scale';
  backdrop.addEventListener('click', closeAllModals);
  const img = document.createElement('img');
  img.className = 'lightbox-img';
  img.src = srcUrl;
  img.alt = '图片预览';
  img.addEventListener('click', (e) => e.stopPropagation());
  backdrop.appendChild(img);
  el.modalHost.appendChild(backdrop);
}

async function openNotePreview(project, noteId) {
  let note;
  try {
    const res = await apiJson(`/api/note?project=${encodeURIComponent(project)}&noteId=${encodeURIComponent(noteId)}`);
    note = res.note;
  } catch (err) {
    showToast(err.message, true);
    return;
  }

  const { headActions, btnClose, body, foot } = createModalFrame(note.title || note.noteId);

  // Header action buttons matching NoteDetailModal.tsx
  const btnHeadPin = document.createElement('button');
  btnHeadPin.type = 'button';
  btnHeadPin.className = `card-icon-btn touch-press${note.pinned ? ' is-pinned' : ''}`;
  btnHeadPin.title = note.pinned ? '取消置顶' : '置顶';
  btnHeadPin.appendChild(svgIcon('pin', { size: 15, fill: note.pinned ? 'currentColor' : 'none' }));
  btnHeadPin.addEventListener('click', async () => {
    try {
      await apiJson('/api/note/pin', {
        method: 'POST',
        body: { project: note.project, noteId: note.noteId, pinned: !note.pinned },
      });
      await loadWorkspace();
      await openNotePreview(note.project, note.noteId);
    } catch (err) {
      showToast(err.message, true);
    }
  });

  const btnHeadEdit = document.createElement('button');
  btnHeadEdit.type = 'button';
  btnHeadEdit.className = 'btn btn-soft-accent touch-press';
  btnHeadEdit.append(svgIcon('edit', { size: 14 }));
  const editSpan = document.createElement('span');
  editSpan.textContent = '编辑';
  btnHeadEdit.appendChild(editSpan);
  btnHeadEdit.addEventListener('click', () => openNoteEditor(note.project, note.noteId, note));

  headActions.insertBefore(btnHeadPin, btnClose);
  headActions.insertBefore(btnHeadEdit, btnClose);

  // Meta bar + Markdown Body
  const metaBar = document.createElement('div');
  metaBar.className = 'detail-meta-bar';
  const projChip = document.createElement('span');
  projChip.className = 'card-project-chip';
  const dot = document.createElement('span');
  dot.className = 'card-project-chip-dot';
  const pName = document.createElement('span');
  pName.textContent = note.project || state.currentProject;
  projChip.append(dot, pName);

  const dateTag = document.createElement('span');
  dateTag.className = 'detail-date-tag';
  dateTag.appendChild(svgIcon('calendar', { size: 12 }));
  const dateText = document.createElement('span');
  dateText.textContent = formatTime(note.updatedMs);
  dateTag.appendChild(dateText);
  metaBar.append(projChip, dateTag);

  const contentWrap = document.createElement('div');
  contentWrap.innerHTML = renderSafeMarkdownHtml(note.content);
  body.append(metaBar, contentWrap);

  contentWrap.addEventListener('click', async (ev) => {
    const todoBtn = ev.target.closest('.md-todo-toggle');
    if (todoBtn) {
      const idx = Number(todoBtn.dataset.todoLine);
      try {
        const res = await apiJson('/api/note/toggle-todo', {
          method: 'POST',
          body: { project: note.project, noteId: note.noteId, lineIndex: idx },
        });
        note = res.note;
        contentWrap.innerHTML = renderSafeMarkdownHtml(note.content);
        loadWorkspace();
      } catch (err) {
        showToast(err.message, true);
      }
      return;
    }

    const copyBtn = ev.target.closest('.md-copy-code');
    if (copyBtn) {
      const codeEl = copyBtn.closest('.md-code-block')?.querySelector('code');
      if (codeEl) {
        await navigator.clipboard.writeText(codeEl.textContent || '');
        showToast('已复制代码块');
      }
      return;
    }

    const wikiBtn = ev.target.closest('.md-wiki-pill');
    if (wikiBtn) {
      const rawTitle = String(wikiBtn.textContent || '').trim();
      const targetTitle = rawTitle.toLowerCase();
      const matched = state.notes.find((n) => String(n.title || '').trim().toLowerCase() === targetTitle);
      if (matched) {
        openNotePreview(matched.project, matched.noteId);
      } else {
        showToast(`未在当前项目找到双链便签「${rawTitle}」`, true);
      }
      return;
    }

    const imgEl = ev.target.closest('.md-image');
    if (imgEl && imgEl.dataset.lightboxSrc) {
      openLightbox(imgEl.dataset.lightboxSrc);
    }
  });

  const btnExport = document.createElement('button');
  btnExport.type = 'button';
  btnExport.className = 'btn touch-press';
  btnExport.append(svgIcon('download', { size: 14 }));
  const exLbl = document.createElement('span');
  exLbl.textContent = '导出 .md';
  btnExport.appendChild(exLbl);
  btnExport.addEventListener('click', () => {
    const blob = new Blob([note.content], { type: 'text/markdown;charset=utf-8' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = `${(note.title || note.noteId).replace(/[\\/:*?"<>|]/g, '_')}.md`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  });

  const btnEdit = document.createElement('button');
  btnEdit.type = 'button';
  btnEdit.className = 'btn btn-primary touch-press';
  btnEdit.append(svgIcon('edit', { size: 14 }));
  const edLbl = document.createElement('span');
  edLbl.textContent = '编辑便签';
  btnEdit.appendChild(edLbl);
  btnEdit.addEventListener('click', () => openNoteEditor(note.project, note.noteId, note));

  foot.append(btnExport, btnEdit);
}

async function uploadImageAndInsert(file, textarea) {
  const buf = await file.arrayBuffer();
  const resp = await fetch('/api/assets', {
    method: 'POST',
    credentials: 'same-origin',
    headers: {
      'Content-Type': file.type || 'application/octet-stream',
      'X-CSRF-Token': state.csrfToken,
    },
    body: buf,
  });
  const data = await resp.json();
  if (!resp.ok) {
    throw new Error(data.error || '图片上传失败');
  }
  const snippet = `\n![图片](${data.relPath})\n`;
  const start = textarea.selectionStart ?? textarea.value.length;
  const end = textarea.selectionEnd ?? start;
  textarea.value = `${textarea.value.slice(0, start)}${snippet}${textarea.value.slice(end)}`;
  textarea.dispatchEvent(new Event('input'));
  showToast('已上传并加密存储图片');
}

function insertAtCursor(textarea, insertText) {
  const pos = textarea.selectionStart ?? textarea.value.length;
  const prefix = pos > 0 && textarea.value[pos - 1] !== '\n' ? '\n' : '';
  const payload = `${prefix}${insertText}`;
  textarea.value = `${textarea.value.slice(0, pos)}${payload}${textarea.value.slice(pos)}`;
  textarea.focus();
  textarea.selectionStart = textarea.selectionEnd = pos + payload.length;
  textarea.dispatchEvent(new Event('input'));
}

async function openNoteEditor(project, noteId = '', preloadedNote = null) {
  let note = preloadedNote;
  if (noteId && !note) {
    try {
      const res = await apiJson(`/api/note?project=${encodeURIComponent(project)}&noteId=${encodeURIComponent(noteId)}`);
      note = res.note;
    } catch (err) {
      showToast(err.message, true);
      return;
    }
  }

  let isPinned = Boolean(note?.pinned);
  let showLivePreview = window.innerWidth > 760;
  const { body, foot } = createModalFrame(noteId ? '编辑便签' : `新建便签 · ${project}`, { iconName: 'edit' });

  const toolbar = document.createElement('div');
  toolbar.className = 'editor-toolbar';

  const leftTools = document.createElement('div');
  leftTools.className = 'editor-tool-group';

  const btnH1 = document.createElement('button');
  btnH1.type = 'button';
  btnH1.className = 'tool-btn touch-press';
  btnH1.textContent = 'H1';
  btnH1.title = '插入一级标题';

  const btnH2 = document.createElement('button');
  btnH2.type = 'button';
  btnH2.className = 'tool-btn touch-press';
  btnH2.textContent = 'H2';
  btnH2.title = '插入二级标题';

  const sep = document.createElement('span');
  sep.className = 'tool-sep';

  const btnInsertTodo = document.createElement('button');
  btnInsertTodo.type = 'button';
  btnInsertTodo.className = 'tool-btn touch-press';
  btnInsertTodo.append(svgIcon('checkSquare', { size: 14 }));
  const todoLbl = document.createElement('span');
  todoLbl.textContent = '待办';
  btnInsertTodo.appendChild(todoLbl);

  const btnList = document.createElement('button');
  btnList.type = 'button';
  btnList.className = 'tool-btn touch-press';
  btnList.title = '无序列表';
  btnList.appendChild(svgIcon('list', { size: 14 }));

  const btnQuote = document.createElement('button');
  btnQuote.type = 'button';
  btnQuote.className = 'tool-btn touch-press';
  btnQuote.title = '引用块';
  btnQuote.appendChild(svgIcon('quote', { size: 14 }));

  const btnUploadImg = document.createElement('button');
  btnUploadImg.type = 'button';
  btnUploadImg.className = 'tool-btn touch-press';
  btnUploadImg.append(svgIcon('image', { size: 14 }));
  const imgLbl = document.createElement('span');
  imgLbl.textContent = '图片';
  btnUploadImg.appendChild(imgLbl);

  const rightTools = document.createElement('div');
  rightTools.className = 'editor-tool-group';

  const btnTogglePin = document.createElement('button');
  btnTogglePin.type = 'button';
  btnTogglePin.className = 'tool-btn touch-press';
  const updatePinBtn = () => {
    btnTogglePin.textContent = '';
    btnTogglePin.appendChild(svgIcon('pin', { size: 14, fill: isPinned ? 'currentColor' : 'none' }));
    const lbl = document.createElement('span');
    lbl.textContent = isPinned ? '已置顶' : '置顶';
    btnTogglePin.appendChild(lbl);
    btnTogglePin.classList.toggle('is-active', isPinned);
  };
  updatePinBtn();

  const btnTogglePrev = document.createElement('button');
  btnTogglePrev.type = 'button';
  btnTogglePrev.className = 'tool-btn touch-press';
  const updatePrevBtn = () => {
    btnTogglePrev.textContent = '';
    btnTogglePrev.appendChild(svgIcon('eye', { size: 14 }));
    const lbl = document.createElement('span');
    lbl.textContent = showLivePreview ? '分屏预览' : '预览';
    btnTogglePrev.appendChild(lbl);
    btnTogglePrev.classList.toggle('is-active', showLivePreview);
  };
  updatePrevBtn();

  leftTools.append(btnH1, btnH2, sep, btnInsertTodo, btnList, btnQuote, btnUploadImg);
  rightTools.append(btnTogglePin, btnTogglePrev);
  toolbar.append(leftTools, rightTools);

  const split = document.createElement('div');
  split.className = `editor-split${showLivePreview ? ' has-preview' : ''}`;

  const textarea = document.createElement('textarea');
  textarea.className = 'editor-textarea';
  textarea.placeholder = '# 标题\n\n- [ ] 待办事项\n\n支持粘贴图片、[[双链]] 与完整 Markdown';
  textarea.value = note ? note.content : '# 新建便签\n\n';

  const previewPane = document.createElement('div');
  previewPane.className = `preview-pane${showLivePreview ? '' : ' hidden'}`;
  previewPane.innerHTML = renderSafeMarkdownHtml(textarea.value);

  split.append(textarea, previewPane);
  body.append(toolbar, split);

  textarea.addEventListener('input', () => {
    if (showLivePreview) {
      previewPane.innerHTML = renderSafeMarkdownHtml(textarea.value);
    }
  });

  textarea.addEventListener('paste', async (ev) => {
    const items = ev.clipboardData?.items || [];
    for (const item of items) {
      if (item.type.startsWith('image/')) {
        const file = item.getAsFile();
        if (file) {
          ev.preventDefault();
          try {
            await uploadImageAndInsert(file, textarea);
          } catch (err) {
            showToast(err.message, true);
          }
          break;
        }
      }
    }
  });

  btnH1.addEventListener('click', () => insertAtCursor(textarea, '# '));
  btnH2.addEventListener('click', () => insertAtCursor(textarea, '## '));
  btnInsertTodo.addEventListener('click', () => insertAtCursor(textarea, '- [ ] '));
  btnList.addEventListener('click', () => insertAtCursor(textarea, '- '));
  btnQuote.addEventListener('click', () => insertAtCursor(textarea, '> '));

  btnTogglePin.addEventListener('click', () => {
    isPinned = !isPinned;
    updatePinBtn();
  });

  btnTogglePrev.addEventListener('click', () => {
    showLivePreview = !showLivePreview;
    split.classList.toggle('has-preview', showLivePreview);
    previewPane.classList.toggle('hidden', !showLivePreview);
    updatePrevBtn();
    if (showLivePreview) {
      previewPane.innerHTML = renderSafeMarkdownHtml(textarea.value);
    }
  });

  btnUploadImg.addEventListener('click', () => {
    el.editorImgInput.onchange = async () => {
      const f = el.editorImgInput.files?.[0];
      el.editorImgInput.value = '';
      if (!f) return;
      try {
        await uploadImageAndInsert(f, textarea);
      } catch (err) {
        showToast(err.message, true);
      }
    };
    el.editorImgInput.click();
  });

  const btnCancel = document.createElement('button');
  btnCancel.type = 'button';
  btnCancel.className = 'btn touch-press';
  btnCancel.textContent = '取消';
  btnCancel.addEventListener('click', closeAllModals);

  const btnSave = document.createElement('button');
  btnSave.type = 'button';
  btnSave.className = 'btn btn-primary touch-press';
  btnSave.append(svgIcon('check', { size: 15, strokeWidth: 2.4 }));
  const saveLbl = document.createElement('span');
  saveLbl.textContent = '保存便签';
  btnSave.appendChild(saveLbl);

  const doSave = async () => {
    btnSave.disabled = true;
    try {
      await apiJson('/api/note', {
        method: 'POST',
        body: {
          project,
          noteId: noteId || undefined,
          content: textarea.value,
          pinned: isPinned,
        },
      });
      closeAllModals();
      showToast('便签已保存');
      await loadWorkspace();
    } catch (err) {
      showToast(err.message, true);
      btnSave.disabled = false;
    }
  };

  btnSave.addEventListener('click', doSave);
  textarea.addEventListener('keydown', (ev) => {
    if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 's') {
      ev.preventDefault();
      doSave();
    }
  });

  const hint = document.createElement('span');
  hint.className = 'editor-title-hint';
  hint.textContent = 'Ctrl + S 快速保存 · 支持粘贴截图';

  const footerActions = document.createElement('div');
  footerActions.className = 'header-actions';
  footerActions.append(btnCancel, btnSave);

  foot.append(hint, footerActions);
}

function openProjectModal() {
  const { body, foot } = createModalFrame('切换项目空间', { compact: true, iconName: 'layers' });

  const createRow = document.createElement('div');
  createRow.className = 'create-inline-row';
  const inputNew = document.createElement('input');
  inputNew.className = 'input-box';
  inputNew.placeholder = '输入新项目名称...';
  inputNew.maxLength = 64;
  const btnCreate = document.createElement('button');
  btnCreate.type = 'button';
  btnCreate.className = 'btn btn-primary touch-press';
  btnCreate.append(svgIcon('plus', { size: 15, strokeWidth: 2.4 }));
  const cLbl = document.createElement('span');
  cLbl.textContent = '新建';
  btnCreate.appendChild(cLbl);

  const createProj = async () => {
    const name = inputNew.value.trim();
    if (!name) return;
    try {
      await apiJson('/api/projects', { method: 'POST', body: { name } });
      state.currentProject = name;
      await loadWorkspace();
      openProjectModal();
    } catch (err) {
      showToast(err.message, true);
    }
  };

  btnCreate.addEventListener('click', createProj);
  inputNew.addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter') {
      ev.preventDefault();
      createProj();
    }
  });
  createRow.append(inputNew, btnCreate);
  body.appendChild(createRow);

  const listWrap = document.createElement('div');
  listWrap.className = 'modal-list';
  for (const p of state.projects) {
    const isCurrent = p.name === state.currentProject;
    const row = document.createElement('div');
    row.className = `modal-list-row touch-press${isCurrent ? ' is-active' : ''}`;
    row.addEventListener('click', async () => {
      state.currentProject = p.name;
      closeAllModals();
      await loadWorkspace();
    });

    const left = document.createElement('div');
    left.className = 'proj-row-left';
    const dot = document.createElement('span');
    dot.className = 'proj-row-dot';
    const nameSpan = document.createElement('span');
    nameSpan.className = 'proj-row-name';
    nameSpan.textContent = p.name;
    left.append(dot, nameSpan);
    if (isCurrent) {
      const curTag = document.createElement('span');
      curTag.className = 'proj-current-tag';
      curTag.textContent = '当前';
      left.appendChild(curTag);
    }

    const right = document.createElement('div');
    right.className = 'proj-row-right';

    const cntSpan = document.createElement('span');
    cntSpan.className = 'count-badge';
    cntSpan.textContent = `${p.noteCount} 篇`;

    const btnRename = document.createElement('button');
    btnRename.type = 'button';
    btnRename.className = 'card-icon-btn touch-press-subtle';
    btnRename.title = '重命名项目';
    btnRename.appendChild(svgIcon('edit', { size: 14 }));
    btnRename.addEventListener('click', (ev) => {
      ev.stopPropagation();
      const { body: rBody, foot: rFoot } = createModalFrame(`重命名项目 · ${p.name}`, { compact: true, iconName: 'edit' });
      const inp = document.createElement('input');
      inp.className = 'input-box';
      inp.maxLength = 64;
      inp.value = p.name;
      rBody.appendChild(inp);

      const bCancel = document.createElement('button');
      bCancel.type = 'button';
      bCancel.className = 'btn touch-press';
      bCancel.textContent = '返回';
      bCancel.addEventListener('click', openProjectModal);

      const bSave = document.createElement('button');
      bSave.type = 'button';
      bSave.className = 'btn btn-primary touch-press';
      bSave.textContent = '保存名称';
      bSave.addEventListener('click', async () => {
        const nextName = inp.value.trim();
        if (!nextName || nextName === p.name) {
          openProjectModal();
          return;
        }
        try {
          await apiJson('/api/projects/rename', {
            method: 'POST',
            body: { oldName: p.name, newName: nextName },
          });
          if (state.currentProject === p.name) state.currentProject = nextName;
          await loadWorkspace();
          showToast('已重命名网页端项目');
          openProjectModal();
        } catch (err) {
          showToast(err.message, true);
        }
      });
      rFoot.append(bCancel, bSave);
      inp.focus();
    });

    const btnDel = document.createElement('button');
    btnDel.type = 'button';
    btnDel.className = 'card-icon-btn danger touch-press-subtle';
    btnDel.title = '仅从网页端删除';
    btnDel.appendChild(svgIcon('trash', { size: 14 }));
    btnDel.addEventListener('click', (ev) => {
      ev.stopPropagation();
      openConfirmModal(
        '仅从网页端删除项目',
        `确定删除网页端项目「${p.name}」及其网页副本吗？桌面/手机客户端便签不受影响。`,
        async () => {
          await apiJson(`/api/projects?name=${encodeURIComponent(p.name)}`, { method: 'DELETE' });
          if (state.currentProject === p.name) state.currentProject = '项目便签';
          await loadWorkspace();
          showToast('已仅从网页端删除项目');
        }
      );
    });

    right.append(cntSpan, btnRename, btnDel);
    row.append(left, right);
    listWrap.appendChild(row);
  }
  body.appendChild(listWrap);

  const hint = document.createElement('p');
  hint.className = 'security-footnote';
  hint.textContent = '说明：网页端的删除操作仅删除云端数据，不会同步删掉客户端本地已有便签。';
  body.appendChild(hint);

  const btnDone = document.createElement('button');
  btnDone.type = 'button';
  btnDone.className = 'btn touch-press';
  btnDone.textContent = '关闭';
  btnDone.addEventListener('click', closeAllModals);
  foot.appendChild(btnDone);
}

function openThemeModal() {
  const { body, foot } = createModalFrame('个性化主题与色彩', { compact: true, iconName: 'palette' });

  const modeSection = document.createElement('div');
  modeSection.className = 'theme-section';
  const modeLabel = document.createElement('span');
  modeLabel.className = 'section-kicker';
  modeLabel.textContent = '外观模式';

  const modeGrid = document.createElement('div');
  modeGrid.className = 'mode-grid';
  const modes = [
    { id: 'light', label: '浅色模式', icon: 'sun' },
    { id: 'dark', label: '纯黑深色', icon: 'moon' },
    { id: 'system', label: '跟随系统', icon: 'laptop' },
  ];
  for (const m of modes) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = `mode-btn touch-press${state.themeMode === m.id ? ' is-active' : ''}`;
    btn.appendChild(svgIcon(m.icon, { size: 17 }));
    const lbl = document.createElement('span');
    lbl.textContent = m.label;
    btn.appendChild(lbl);
    btn.addEventListener('click', () => {
      state.themeMode = m.id;
      localStorage.setItem('pn_web_theme_mode', m.id);
      applyThemeAttrs();
      openThemeModal();
    });
    modeGrid.appendChild(btn);
  }
  modeSection.append(modeLabel, modeGrid);

  const colorSection = document.createElement('div');
  colorSection.className = 'theme-section';
  const colorLabel = document.createElement('span');
  colorLabel.className = 'section-kicker';
  colorLabel.textContent = '主题强调色';

  const grid = document.createElement('div');
  grid.className = 'palette-grid';
  ACCENT_PRESETS.forEach((name, idx) => {
    const isActive = state.accentIdx === idx;
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = `swatch-btn touch-press${isActive ? ' is-active' : ''}`;
    const dot = document.createElement('span');
    dot.className = `swatch-dot c${idx}`;
    if (isActive) {
      dot.appendChild(svgIcon('check', { size: 13, strokeWidth: 3 }));
    }
    const lbl = document.createElement('span');
    lbl.textContent = name;
    btn.append(dot, lbl);
    btn.addEventListener('click', () => {
      state.accentIdx = idx;
      localStorage.setItem('pn_web_accent', String(idx));
      applyThemeAttrs();
      openThemeModal();
    });
    grid.appendChild(btn);
  });
  colorSection.append(colorLabel, grid);

  body.append(modeSection, colorSection);

  const btnDone = document.createElement('button');
  btnDone.type = 'button';
  btnDone.className = 'btn btn-primary btn-block touch-press';
  btnDone.textContent = '完成';
  btnDone.addEventListener('click', closeAllModals);
  foot.appendChild(btnDone);
}

async function triggerImportFiles() {
  el.importFileInput.onchange = async () => {
    const files = Array.from(el.importFileInput.files || []);
    el.importFileInput.value = '';
    if (files.length === 0) return;
    let count = 0;
    for (const file of files) {
      try {
        const text = await file.text();
        await apiJson('/api/note', {
          method: 'POST',
          body: { project: state.currentProject, content: text, pinned: false },
        });
        count += 1;
      } catch (err) {
        showToast(`导入 ${file.name} 失败：${err.message}`, true);
      }
    }
    if (count > 0) {
      showToast(`已成功导入 ${count} 篇便签`);
      await loadWorkspace();
    }
  };
  el.importFileInput.click();
}

// ----------------------------------------------------------------------------
// Events & Boot
// ----------------------------------------------------------------------------
el.togglePwdBtn.addEventListener('click', () => {
  const isPwd = el.passwordInput.type === 'password';
  el.passwordInput.type = isPwd ? 'text' : 'password';
  setBtnIcon(el.togglePwdBtn, isPwd ? 'eyeOff' : 'eye', { size: 16 });
  el.togglePwdBtn.setAttribute('aria-label', isPwd ? '隐藏密码' : '显示密码');
});

el.loginForm.addEventListener('submit', async (ev) => {
  ev.preventDefault();
  el.loginError.classList.add('hidden');
  el.loginSubmitBtn.disabled = true;
  try {
    const res = await apiJson('/api/auth/login', {
      method: 'POST',
      body: { password: el.passwordInput.value },
    });
    state.authenticated = true;
    state.csrfToken = res.csrfToken;
    state.driver = res.driver || '';
    el.passwordInput.value = '';
    el.loginView.classList.add('hidden');
    el.appView.classList.remove('hidden');
    await loadWorkspace();
  } catch (err) {
    const waitSec = err.data?.retryAfterSec;
    el.loginError.textContent =
      err.status === 429 || waitSec > 0
        ? `尝试次数过多，请等待 ${waitSec || 60} 秒后再试。`
        : err.status === 503
          ? err.message
          : '密码不正确，请重试。';
    el.loginError.classList.remove('hidden');
  } finally {
    el.loginSubmitBtn.disabled = false;
  }
});

el.btnLogout.addEventListener('click', async () => {
  try {
    await apiJson('/api/auth/logout', { method: 'POST', body: {} });
  } catch {
    // ignore
  }
  lockToLogin('');
});

el.projectPillBtn.addEventListener('click', openProjectModal);
el.btnSearchToggle.addEventListener('click', () => setSearchOpen(!state.searchOpen));
el.btnThemePicker.addEventListener('click', openThemeModal);

el.btnRefresh.addEventListener('click', async () => {
  try {
    await loadWorkspace();
    showToast('已刷新');
  } catch (err) {
    showToast(err.message, true);
  }
});

el.btnDarkToggle.addEventListener('click', () => {
  const next = isEffectiveDark() ? 'light' : 'dark';
  state.themeMode = next;
  localStorage.setItem('pn_web_theme_mode', next);
  applyThemeAttrs();
});

el.searchInput.addEventListener('input', () => {
  state.searchQuery = el.searchInput.value;
  el.btnClearSearch.classList.toggle('hidden', !state.searchQuery);
  renderCards();
});

el.btnClearSearch.addEventListener('click', () => {
  state.searchQuery = '';
  el.searchInput.value = '';
  el.btnClearSearch.classList.add('hidden');
  renderCards();
  el.searchInput.focus();
});

el.filterGroup.addEventListener('click', (ev) => {
  const btn = ev.target.closest('.seg-btn');
  if (!btn) return;
  state.filterMode = Number(btn.dataset.filter || 0);
  for (const child of el.filterGroup.querySelectorAll('.seg-btn')) {
    child.classList.toggle('is-active', child === btn);
  }
  renderCards();
});

el.fabNewNote.addEventListener('click', () => openNoteEditor(state.currentProject));
el.emptyCreateBtn.addEventListener('click', () => openNoteEditor(state.currentProject));
el.btnImportMd.addEventListener('click', triggerImportFiles);
el.emptyImportBtn.addEventListener('click', triggerImportFiles);

document.addEventListener('keydown', (ev) => {
  if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'k' && state.authenticated) {
    ev.preventDefault();
    setSearchOpen(true);
    return;
  }
  if (ev.key === 'Escape') {
    if (el.modalHost.childElementCount > 0) {
      closeAllModals();
    } else if (state.searchOpen) {
      setSearchOpen(false);
    }
  }
});

async function boot() {
  applyThemeAttrs();
  try {
    const status = await apiJson('/api/auth/status');
    state.driver = status.driver || '';
    if (status.authenticated) {
      state.authenticated = true;
      state.csrfToken = status.csrfToken;
      el.loginView.classList.add('hidden');
      el.appView.classList.remove('hidden');
      await loadWorkspace();
    }
  } catch (err) {
    if (err.status === 503) {
      el.loginError.textContent = err.message;
      el.loginError.classList.remove('hidden');
    }
  }
}

boot();
