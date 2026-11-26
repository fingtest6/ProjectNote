import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { BlobStorage } from './blobStore.js';
import { LocalFileStorage } from './localStore.js';
import { PostgresStorage } from './postgresStore.js';
import { UpstashStorage } from './upstashStore.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const DEFAULT_LOCAL_VAULT = path.resolve(__dirname, '../../.local-vault');

let cachedDriverSig = '';
let cachedStore = null;

export function detectStorageDriver(env = process.env) {
  const explicit = String(env.STORAGE_DRIVER || '').trim().toLowerCase();
  if (explicit === 'blob' || explicit === 'postgres' || explicit === 'upstash' || explicit === 'local') {
    return explicit;
  }
  if (env.BLOB_READ_WRITE_TOKEN || env.BLOB_STORE_ID) return 'blob';
  if (env.DATABASE_URL || env.POSTGRES_URL) return 'postgres';
  if ((env.KV_REST_API_URL && env.KV_REST_API_TOKEN) || (env.UPSTASH_REDIS_REST_URL && env.UPSTASH_REDIS_REST_TOKEN)) {
    return 'upstash';
  }
  if (env.VERCEL === '1') return 'unconfigured';
  return 'local';
}

export function getStorage(keys, env = process.env) {
  const driver = detectStorageDriver(env);
  const sig = `${driver}|${env.BLOB_READ_WRITE_TOKEN ? '1' : '0'}|${env.BLOB_STORE_ID || ''}|${env.DATABASE_URL || env.POSTGRES_URL || ''}|${env.KV_REST_API_URL || env.UPSTASH_REDIS_REST_URL || ''}|${env.LOCAL_DATA_DIR || ''}|${keys?.pwdGeneration || ''}`;
  if (cachedStore && cachedDriverSig === sig) {
    return cachedStore;
  }

  let store = null;
  if (driver === 'blob') {
    if (!env.BLOB_READ_WRITE_TOKEN && !env.BLOB_STORE_ID) throw new Error('missing_blob_token');
    store = new BlobStorage(keys, {
      token: env.BLOB_READ_WRITE_TOKEN || undefined,
      access: String(env.BLOB_ACCESS || '').trim().toLowerCase(),
    });
  } else if (driver === 'postgres') {
    const conn = env.DATABASE_URL || env.POSTGRES_URL;
    if (!conn) throw new Error('missing_postgres_url');
    store = new PostgresStorage(conn);
  } else if (driver === 'upstash') {
    const url = env.KV_REST_API_URL || env.UPSTASH_REDIS_REST_URL;
    const token = env.KV_REST_API_TOKEN || env.UPSTASH_REDIS_REST_TOKEN;
    if (!url || !token) throw new Error('missing_upstash_credentials');
    store = new UpstashStorage(url, token);
  } else if (driver === 'local') {
    const rootDir = env.LOCAL_DATA_DIR ? path.resolve(env.LOCAL_DATA_DIR) : DEFAULT_LOCAL_VAULT;
    store = new LocalFileStorage(rootDir);
  } else {
    return null;
  }

  cachedStore = store;
  cachedDriverSig = sig;
  return store;
}
