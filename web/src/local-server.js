import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createApiHandler } from './app.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const PUBLIC_DIR = path.resolve(__dirname, '../public');

const MIME_BY_EXT = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.ico': 'image/x-icon',
};

function setStaticSecurityHeaders(res) {
  res.setHeader('X-Content-Type-Options', 'nosniff');
  res.setHeader('X-Frame-Options', 'DENY');
  res.setHeader('Referrer-Policy', 'no-referrer');
  res.setHeader('Permissions-Policy', 'camera=(), microphone=(), geolocation=()');
  res.setHeader(
    'Content-Security-Policy',
    "default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; font-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'"
  );
}

const apiHandler = createApiHandler();
const port = Number(process.env.PORT) || 3080;
const host = process.env.HOST || '127.0.0.1';

if (!process.env.APP_PASSWORD && !process.env.APP_PASSWORD_HASH) {
  console.error('[ProjectNote Web] Refusing to start: set APP_PASSWORD or APP_PASSWORD_HASH first.');
  process.exit(1);
}

const server = http.createServer(async (req, res) => {
  try {
    const parsed = new URL(req.url || '/', 'http://localhost');
    if (parsed.pathname.startsWith('/api/')) {
      await apiHandler(req, res);
      return;
    }

    setStaticSecurityHeaders(res);
    const reqPath = parsed.pathname === '/' ? '/index.html' : decodeURIComponent(parsed.pathname);
    if (reqPath.includes('\0') || reqPath.includes('..') || reqPath.includes('\\')) {
      res.statusCode = 400;
      res.end('Bad Request');
      return;
    }
    const rel = reqPath.replace(/^\/+/, '');
    const targetPath = path.resolve(PUBLIC_DIR, rel);
    if (!targetPath.startsWith(PUBLIC_DIR + path.sep)) {
      res.statusCode = 403;
      res.end('Forbidden');
      return;
    }

    try {
      const data = await fs.readFile(targetPath);
      const ext = path.extname(targetPath).toLowerCase();
      res.statusCode = 200;
      res.setHeader('Content-Type', MIME_BY_EXT[ext] || 'application/octet-stream');
      res.end(data);
    } catch {
      const indexHtml = await fs.readFile(path.join(PUBLIC_DIR, 'index.html'));
      res.statusCode = 200;
      res.setHeader('Content-Type', 'text/html; charset=utf-8');
      res.end(indexHtml);
    }
  } catch (err) {
    res.statusCode = 500;
    res.end('Internal Server Error');
  }
});

server.listen(port, host, () => {
  console.log(`[ProjectNote Web] Listening on http://${host}:${port}`);
});
