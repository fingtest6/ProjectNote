import { createApiHandler } from '../src/app.js';

export const config = {
  api: {
    bodyParser: false,
  },
};

const apiHandler = createApiHandler();

export default async function handler(req, res) {
  try {
    await apiHandler(req, res);
  } catch (err) {
    console.error('[projectnote-web] unhandled error:', err?.message || err);
    if (!res.headersSent) {
      res.statusCode = 500;
      res.setHeader('Content-Type', 'application/json; charset=utf-8');
      res.setHeader('Cache-Control', 'no-store');
      res.end(JSON.stringify({ error: 'internal_server_error' }));
    }
  }
}
