# ProjectNote 私人网页端（Vercel 版）

独立、无第三方前端框架依赖、支持密码解锁与防注入防护的 ProjectNote 私人网页端，配套 Windows / Android 客户端「只同步缺失便签、绝不同步删除」增量补缺同步。

## 安全特性

- **密码访问与防爆破**：使用 `scrypt` + `crypto.timingSafeEqual` 校验访问密码，支持明文 `APP_PASSWORD` 或预生成哈希 `APP_PASSWORD_HASH`（`npm run hash-password -- "你的强密码"`）；触发连续错误密码后按 IP、全局与签名 Cookie 进行指数级冷却锁定（`429`）。
- **会话与 CSRF 防护**：Cookie 使用 `HttpOnly; SameSite=Strict; Secure`；所有网页端写操作校验同源 `Origin` / `Sec-Fetch-Site` 与独立 `X-CSRF-Token`。
- **客户端 HMAC 防重放鉴权**：桌面/安卓客户端通过 `X-PN-Ts`、`X-PN-Nonce`、`X-PN-Sig`（HMAC-SHA256）请求 `/api/sync/*`，时间窗限制 ±120s 且一次性 Nonce 防重放。
- **全面防注入**：
  - **防 XSS**：严格 CSP（`script-src 'self'; style-src 'self'; object-src 'none'`），Markdown 渲染器完全禁用原始 HTML 直出，屏蔽 `javascript:` / `data:` 协议链接及自动加载外链图。
  - **防 SQL 注入**：Postgres 存储全部使用 `$1, $2` 参数化查询。
  - **防路径穿越 / 原型污染 / 伪造上传**：严格白名单校验 `project`、`noteId`、`assetName`；拦截 `__proto__` / `constructor`；上传图片强制检验 PNG/JPEG/GIF/WebP 二进制魔数与 SHA-1，拒收 SVG/HTML。
- **静态存储加密（Vercel Blob）**：存入 Vercel Blob 的便签与图片均先使用 `AES-256-GCM` 本地派生密钥加密后再写入。

## Vercel 部署步骤

1. 在 Vercel 中导入本仓库，将 **Root Directory** 设置为 `web`（Build Command 留空，Output Directory 留空，使用标准 Serverless API + 静态 `public/`）。
2. 在 **Settings -> Environment Variables** 添加：
   - `APP_PASSWORD`：你的访问密码（网页端登录与客户端同步共用）。
3. 在 **Storage** 中绑定任意一种持久化存储（代码自动识别环境变量）：
   - **推荐（无需第三方账号）**：Vercel 原生 **Blob**（自动注入 `BLOB_READ_WRITE_TOKEN`）
   - 或 Vercel Marketplace 中的 **Neon Postgres**（`DATABASE_URL` / `POSTGRES_URL`）
   - 或 **Upstash Redis / KV**（`KV_REST_API_URL` + `KV_REST_API_TOKEN`）
4. 重新部署后访问 `https://你的域名.vercel.app` 即可解锁使用。
5. 在 ProjectNote Windows / Android 客户端点击右上角「同步」按钮，切换到 **Vercel 网页端** 标签页，填入站点根地址与同一访问密码即可开启只增不删同步。

## 本地开发测试

```bash
cd web
npm install
APP_PASSWORD="dev-strong-password" npm run dev
```
