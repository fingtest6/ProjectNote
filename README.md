# ProjectNote · 项目便签

> **🤖 100% AI 项目声明（100% AI-Generated Project）**  
> 本仓库从需求架构、C++/Qt 跨平台客户端代码、Android SAF/系统栏原生桥接、Windows 自研安装/卸载器，到 Vercel 私人网页端、安全加固与同步协议，**全部（100%）由 AI 协作编写、调试与验证完成**。

一个按**项目空间隔离**的轻量级跨平台 Markdown 便签应用，支持 **Windows 桌面端**、**Android 手机端** 与 **Vercel 私人网页端**，提供本地优先存储、局域网端到端加密同步，以及面向云端网页的「**只补缺、不覆盖、不同步删除**」增量同步机制。

本项目原生源码采用 **[MIT License](LICENSE)** 开源；所依赖的 Qt 6 运行时已核查为 **LGPL-3.0-only** 动态链接，详见 [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)。

---

## 核心特性

### 1. 本地优先的项目化 Markdown 便签（Windows & Android）
- **项目空间管理**：支持创建、切换、重命名、删除项目；支持全局/当前项目筛选与置顶便签。
- **富交互 Markdown 卡片与阅读**：支持标题、代码块、引用、待办勾选框（卡片与预览内直接点击切换完成状态）、本地图片附件（支持剪贴板粘贴/拖拽/选图并以 SHA-1 哈希去重保存）、`[[便签标题]]` 双链引用与反向跳转。
- **编辑历史与差异恢复**：每次保存自动记录历史快照，可查看前后修改差异并一键回滚。
- **个性化主题与移动端深度适配**：支持浅色 / 深色 / 跟随系统与 8 套内置强调色（[ThemeTokens](src/theme/ThemeTokens.h)）及自定义颜色；Android 端针对刘海屏/挖孔屏安全区、系统状态栏/导航栏适配、沉浸式返回键关闭浮层，以及通过 Storage Access Framework（[SafStorageBridge.java](android/src/top/rdu/stzr/projectnote/SafStorageBridge.java)）将外部可见文件夹与内部存储双向镜像同步。
- **数据目录友好提示**：首次启动即可查看默认数据存放路径，并支持桌面端迁移目录或安卓端授权自选存储文件夹（不强制迁移）。

### 2. 局域网多设备加密同步（[LanSyncManager](src/sync/LanSyncManager.h)）
- **自动发现 + 手动确认**：局域网 UDP 广播/组播发现配对设备，发起同步前需对端显式确认。
- **传输加密与防重放**：基于共享配对口令与随机 Nonce 派生子密钥（`PN-ENC-V1|` / `PN-MAC-V1|`），TCP 帧附带时间戳窗口（±120 秒）校验与防篡改 MAC 校验。

### 3. Vercel 私人网页端 &「只增不删」云同步（[web/](web) + [WebSyncManager](src/sync/WebSyncManager.h)）
- **密码门禁与防爆破**：支持明文 `APP_PASSWORD` 或 `scrypt` 哈希 `APP_PASSWORD_HASH`，连续错误触发按 IP、全局与签名惩罚 Cookie 的指数级冷却锁定（`429`）。
- **全面防注入与安全响应头**：
  - 严格 CSP（`default-src 'self'; script-src 'self'; style-src 'self'; object-src 'none'; frame-ancestors 'none'`）、`HttpOnly; SameSite=Strict; Secure` 会话与独立 `X-CSRF-Token`。
  - 纯转义 Markdown 渲染器（[public/markdown.js](web/public/markdown.js)），禁用原始 HTML 直出，拦截 `javascript:`/`data:` 伪协议与外链图片自动加载。
  - 上传图片强制检查 PNG/JPEG/GIF/WebP 文件魔数与 SHA-1，拒收 SVG/HTML 等主动内容；Postgres 存储全程使用参数化查询。
  - 若使用 Vercel Blob，支持在客户端侧先以 `AES-256-GCM` 本地加密后再写入云端（[blobStore.js](web/src/storage/blobStore.js)）。
- **「只同步没有的便签、绝不同步删除」增量协议**：客户端通过 `X-PN-Ts`、`X-PN-Nonce`、`X-PN-Sig`（HMAC-SHA256，时间窗 ±120 秒 + 一次性 Nonce）请求 `/api/sync/*`，仅双向补齐对方缺失的 `(project, noteId)` 便签与附件，绝不覆盖已有修改，也不会把任意一端的删除传播到另一端。

---

## 目录结构

```text
ProjectNote/
├── main.cpp                         # Qt 客户端入口
├── CMakeLists.txt                   # Windows / Android 跨平台构建配置
├── ProjectNote_zh_CN.ts             # Qt 翻译模板
├── src/
│   ├── storage/                     # 本地 Markdown/图片存储、历史版本、Android SAF 协同
│   ├── sync/                        # 局域网加密同步 & Vercel HTTPS HMAC 增量同步
│   ├── theme/                       # 主题配色令牌与 Markdown 语法高亮
│   └── ui/                          # 桌面/移动端主窗口、卡片列表、编辑器与各类浮层弹窗
├── android/
│   ├── AndroidManifest.xml          # 权限与 Activity/FileProvider 配置
│   ├── build.gradle                 # Android Gradle 构建脚本（含 compileSdk >= 36 兜底）
│   └── src/top/rdu/stzr/projectnote/# 原生 Activity、SAF 存储桥接与 HTTPS 请求桥接
├── packaging/windows/               # Windows 便携 ZIP 与基于 zlib 的原生 Setup/Uninstall 打包器
├── resources/                       # 图标、Windows .rc 与内置示例资源
└── web/                             # 独立零前端框架 Vercel 私人网页端与同步服务端（含 node:test 测试）
```

---

## 快速构建与部署

### A. Windows 桌面端
**前置环境**：Qt 6（Widgets + Network + Svg + LinguistTools，如 Qt 6.12 MinGW 64-bit）、CMake >= 3.16、MinGW。

```powershell
cmake -S . -B build/win-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build/win-release
```

如需生成便携压缩包与原生安装/卸载程序（`ProjectNote-Portable-*-win64.zip` 与 `ProjectNote-Setup-*-win64.exe`），可执行：

```powershell
powershell -ExecutionPolicy Bypass -File packaging/windows/build_windows_installer.ps1
```

### B. Android 手机端
**前置环境**：Qt 6 for Android（如 `android_arm64_v8a`）、Android NDK 27+、Android SDK Platform >= 36（`androidx.core:core:1.17.0` 要求；[android/build.gradle](android/build.gradle) 已自动兜底将低于 36 的选项抬升至 `android-36`）、JDK 17+。

使用 Qt Creator 打开根目录 [CMakeLists.txt](CMakeLists.txt)，选择 `Android` 套件并构建即可生成 APK（正式分发请自行配置并妥善保管本地签名 Keystore，切勿上传至公开仓库）。

### C. Vercel 私人网页端（[web/](web)）
详细部署与环境变量说明见 [web/README.md](web/README.md) 与 [web/.env.example](web/.env.example)。

```bash
cd web
npm install
npm test        # 运行安全鉴权、防注入与存储驱动单元测试
APP_PASSWORD="your-strong-password" npm run dev
```

---

## 开源许可与 Qt 许可证声明

- **本项目源代码**：基于 **[MIT License](LICENSE)** 开源。
- **Qt 框架许可证核查**：经对 [CMakeLists.txt](CMakeLists.txt)、所有 `#include <Q*>` 头文件与部署插件的核查，本项目仅动态链接 Qt 6 的 **LGPL-3.0-only** 模块（`Qt6Core`、`Qt6Gui`、`Qt6Widgets`、`Qt6Network`、`Qt6Svg`）与 `BSD-3-Clause` 的 Android Java 绑定，**不包含任何仅 GPL 授权的 Qt 模块**。
- 如果你向他人分发预编译后的 Windows 安装包或 Android APK，请遵守 LGPLv3 及其他第三方组件（Apache-2.0 / Zlib / GCC Runtime Exception 等）的随附通知与动态重链接要求；完整依赖许可证清单见 **[THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)**。
