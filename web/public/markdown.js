const SAFE_ASSET_RX = /^assets\/([a-f0-9]{16,40}\.(?:png|jpg|jpeg|webp|gif))$/i;

export function escapeHtml(str) {
  return String(str || '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&#39;');
}

function sanitizeHttpUrl(rawUrl) {
  const s = String(rawUrl || '').trim();
  if (!s || /[\x00-\x20]/.test(s)) return null;
  try {
    const parsed = new URL(s);
    if (parsed.protocol === 'http:' || parsed.protocol === 'https:') {
      return parsed.toString();
    }
    return null;
  } catch {
    return null;
  }
}

export function sanitizeLocalAssetTarget(rawTarget) {
  let clean = String(rawTarget || '').trim();
  clean = clean.replace(/^file:\/\//i, '').replace(/\\/g, '/').replace(/^\.\//, '');
  const m = SAFE_ASSET_RX.exec(clean);
  if (m) {
    return {
      rel: `assets/${m[1].toLowerCase()}`,
      url: `/api/assets/${m[1].toLowerCase()}`,
      name: m[1].toLowerCase(),
    };
  }
  return null;
}

function renderInline(rawLine) {
  // Store code tokens first so markdown syntax inside backticks is never double-processed
  const codeTokens = [];
  let s = escapeHtml(rawLine).replace(/`([^`\n]+)`/g, (_, codeBody) => {
    const idx = codeTokens.length;
    codeTokens.push(`<code class="md-inline-code">${codeBody}</code>`);
    return `\u001EC${idx}\u001E`;
  });

  // Strikethrough
  s = s.replace(/~~([^~\n]+)~~/g, '<del>$1</del>');
  // Bold
  s = s.replace(/\*\*([^*\n]+)\*\*/g, '<strong>$1</strong>');
  // Italic
  s = s.replace(/\*([^*\n]+)\*/g, '<em>$1</em>');

  // External HTTP(S) Links ONLY (strip/neutralize javascript:, data:, vbscript:, file:)
  s = s.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, (_, label, urlEscaped) => {
    const rawHref = urlEscaped.replace(/&amp;/g, '&').replace(/&quot;/g, '"').replace(/&#39;/g, "'");
    const safeUrl = sanitizeHttpUrl(rawHref);
    if (!safeUrl) {
      return `<span class="md-blocked-link">${label}</span>`;
    }
    return `<a class="md-ext-link" href="${escapeHtml(safeUrl)}" target="_blank" rel="noopener noreferrer nofollow">${label}</a>`;
  });

  // Wiki-links [[Title]]
  s = s.replace(/\[\[([^\]]+)\]\]/g, (_, title) => {
    return `<button type="button" class="md-wiki-pill">${title}</button>`;
  });

  for (let i = 0; i < codeTokens.length; i += 1) {
    s = s.replace(`\u001EC${i}\u001E`, codeTokens[i]);
  }
  return s;
}

/**
 * Pure escaping Markdown renderer: zero raw HTML passthrough, immune to XSS/event-handler injection.
 */
export function renderSafeMarkdownHtml(markdown) {
  const src = String(markdown || '').replace(/\r\n/g, '\n').replace(/\r/g, '\n');
  const lines = src.split('\n');
  const parts = [];
  let inCodeFence = false;
  let codeLang = '';
  let codeLines = [];
  let inList = '';

  const closeList = () => {
    if (inList === 'ul') parts.push('</ul>');
    else if (inList === 'ol') parts.push('</ol>');
    inList = '';
  };

  const flushCode = () => {
    const body = escapeHtml(codeLines.join('\n'));
    const langAttr = codeLang ? `<span class="md-code-lang">${escapeHtml(codeLang)}</span>` : '<span></span>';
    parts.push(
      `<div class="md-code-block"><div class="md-code-head">${langAttr}<button type="button" class="md-copy-code">复制代码</button></div><pre><code>${body}</code></pre></div>`
    );
    codeLines = [];
    codeLang = '';
  };

  const splitTableCells = (row) => {
    let inner = row.trim();
    if (inner.startsWith('|')) inner = inner.slice(1);
    if (inner.endsWith('|')) inner = inner.slice(0, -1);
    return inner.split('|').map((c) => c.trim());
  };

  for (let i = 0; i < lines.length; i += 1) {
    const rawLine = lines[i];
    const trimmed = rawLine.trim();

    if (trimmed.startsWith('```')) {
      closeList();
      if (inCodeFence) {
        flushCode();
        inCodeFence = false;
      } else {
        inCodeFence = true;
        codeLang = trimmed.slice(3).trim().slice(0, 24);
        codeLines = [];
      }
      continue;
    }

    if (inCodeFence) {
      codeLines.push(rawLine);
      continue;
    }

    if (!trimmed) {
      closeList();
      continue;
    }

    // Standalone local image ![alt](assets/xxxx.png)
    const imgMatch = /^!\[([^\]]*)\]\(([^)\s]+)(?:\s+"[^"]*")?\)$/.exec(trimmed);
    if (imgMatch) {
      closeList();
      const altText = imgMatch[1].trim() || '便签图片';
      const localAsset = sanitizeLocalAssetTarget(imgMatch[2]);
      if (localAsset) {
        parts.push(
          `<figure class="md-figure"><img class="md-image" src="${escapeHtml(localAsset.url)}" alt="${escapeHtml(altText)}" loading="lazy" data-lightbox-src="${escapeHtml(localAsset.url)}" /><figcaption>${escapeHtml(altText)}</figcaption></figure>`
        );
      } else {
        const safeExt = sanitizeHttpUrl(imgMatch[2]);
        parts.push(
          safeExt
            ? `<p class="md-p">外链图片已拦截自动加载：<a class="md-ext-link" href="${escapeHtml(safeExt)}" target="_blank" rel="noopener noreferrer nofollow">${escapeHtml(altText)}</a></p>`
            : `<p class="md-p">[已过滤不安全图片地址: ${escapeHtml(altText)}]</p>`
        );
      }
      continue;
    }

    // Markdown table
    if (
      trimmed.startsWith('|') &&
      i + 1 < lines.length &&
      /^\s*\|?\s*:?-{2,}:?\s*(\|\s*:?-{2,}:?\s*)+\|?\s*$/.test(lines[i + 1].trim())
    ) {
      closeList();
      const headers = splitTableCells(trimmed);
      i += 1;
      const bodyRows = [];
      while (i + 1 < lines.length && lines[i + 1].trim().includes('|')) {
        i += 1;
        bodyRows.push(splitTableCells(lines[i]));
      }
      const thHtml = headers.map((h) => `<th>${renderInline(h)}</th>`).join('');
      const trHtml = bodyRows
        .map(
          (row) =>
            `<tr>${headers.map((_, colIdx) => `<td>${renderInline(row[colIdx] || '')}</td>`).join('')}</tr>`
        )
        .join('');
      parts.push(`<div class="md-table-wrap"><table class="md-table"><thead><tr>${thHtml}</tr></thead><tbody>${trHtml}</tbody></table></div>`);
      continue;
    }

    if (/^(?:---|\*\*\*|___)\s*$/.test(trimmed)) {
      closeList();
      parts.push('<hr class="md-hr" />');
      continue;
    }

    const headMatch = /^(#{1,6})\s+(.+)$/.exec(trimmed);
    if (headMatch) {
      closeList();
      const level = headMatch[1].length;
      parts.push(`<h${level} class="md-h md-h${level}">${renderInline(headMatch[2])}</h${level}>`);
      continue;
    }

    if (trimmed.startsWith('>')) {
      closeList();
      const quoteText = trimmed.replace(/^>\s?/, '');
      parts.push(`<blockquote class="md-quote">${renderInline(quoteText)}</blockquote>`);
      continue;
    }

    const todoMatch = /^\s*[-*+]\s+\[([\sxX])\]\s*(.*)$/.exec(rawLine);
    if (todoMatch) {
      if (inList !== 'ul') {
        closeList();
        parts.push('<ul class="md-list md-todo-list">');
        inList = 'ul';
      }
      const checked = todoMatch[1].toLowerCase() === 'x';
      parts.push(
        `<li class="md-todo-item${checked ? ' is-done' : ''}"><button type="button" class="md-todo-toggle" data-todo-line="${i}" aria-pressed="${checked ? 'true' : 'false'}">${checked ? '✓' : ''}</button><span>${renderInline(todoMatch[2])}</span></li>`
      );
      continue;
    }

    const bulletMatch = /^\s*[-*+]\s+(.*)$/.exec(rawLine);
    if (bulletMatch) {
      if (inList !== 'ul') {
        closeList();
        parts.push('<ul class="md-list">');
        inList = 'ul';
      }
      parts.push(`<li>${renderInline(bulletMatch[1])}</li>`);
      continue;
    }

    const ordMatch = /^\s*(\d+)\.\s+(.*)$/.exec(rawLine);
    if (ordMatch) {
      if (inList !== 'ol') {
        closeList();
        parts.push('<ol class="md-list md-ol">');
        inList = 'ol';
      }
      parts.push(`<li>${renderInline(ordMatch[2])}</li>`);
      continue;
    }

    closeList();
    parts.push(`<p class="md-p">${renderInline(trimmed)}</p>`);
  }

  closeList();
  if (inCodeFence && codeLines.length > 0) {
    flushCode();
  }
  if (parts.length === 0) {
    return '<p class="md-empty">（暂无正文内容）</p>';
  }
  return `<div class="md-root">${parts.join('')}</div>`;
}
