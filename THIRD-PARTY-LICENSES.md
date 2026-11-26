# 第三方组件与开源许可证声明 (Third-Party Licenses & Qt Compliance)

本项目（**ProjectNote**）的原创源代码以 **MIT License** 开源（见根目录 [LICENSE](LICENSE)）。  
以下列出项目在编译、运行或二进制分发阶段所依赖的第三方框架、库及其许可证与合规说明（基于 `Qt 6.12.0`、`CMakeLists.txt`、`windeployqt`、`androiddeployqt` 与 `web/package.json` 实测检查结果）。

---

## 1. Qt 6 开源许可证核查与合规说明

### 1.1 已核查使用的 Qt 模块与插件
在 [CMakeLists.txt](CMakeLists.txt)、桌面端 `windeployqt` 与安卓端 `androiddeployqt` 依赖清单中，本项目仅链接/部署以下 Qt 组件：

| Qt 组件 / 插件 | 许可证（SPDX） | 链接方式 |
| --- | --- | --- |
| `Qt6Core` / `Qt6Gui` / `Qt6Widgets` / `Qt6Network` / `Qt6Svg` | `LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only` | 动态链接（Windows `.dll` / Android `.so`） |
| Qt 平台/样式/图像/网络/TLS 插件（`qwindows`、`qmodernwindowsstyle`、`qtforandroid`、`qandroidstyle`、`qsvgicon`、`qsvg`、`qgif`、`qico`、`qjpeg`、`qtuiotouchplugin`、`qnetworklistmanager`、`qandroidnetworkinformation`、`qcertonlybackend`、`qschannelbackend`、`qopensslbackend`） | `LicenseRef-Qt-Commercial OR LGPL-3.0-only OR GPL-2.0-only OR GPL-3.0-only` | 运行时动态加载插件 |
| Qt Android Java 绑定（`Qt6Android*.jar` / `org.qtproject.qt.android.bindings.*`） | `LicenseRef-Qt-Commercial OR BSD-3-Clause` | 编译与打包引用 |
| `Qt6LinguistTools` | 构建期工具（不作为运行时库链接至产物） | 仅构建期调用 |

### 1.2 核查结论：MIT 开源完全兼容
- **未使用任何仅 GPL 授权的 Qt 附加模块**（如 Qt Charts、Qt DataVisualization、Qt VirtualKeyboard 等）。
- **保持纯动态链接 Qt**：Windows 与 Android 均通过共享库（`.dll` / `.so`）动态加载 Qt 运行时，未使用静态链接。
- 根据 **GNU Lesser General Public License v3.0 (LGPL-3.0-only)**，使用动态链接的应用程序源代码可以使用 **MIT** 等宽松许可证发布，与 LGPLv3 兼容。

### 1.3 分发预编译二进制（Windows 安装包/便携包、Android APK）的义务提示
若你在 GitHub Releases 等渠道分发**包含 Qt 运行时库**的二进制安装包或 APK，请确保满足 LGPLv3 第 4 条要求：
1. **保留版权与许可证文本**：随分发包附带 Qt 版权声明，以及完整 **GPLv3 + LGPLv3** 许可证文本（可从 Qt 安装目录的 `Licenses/LICENSE` 或 https://www.gnu.org/licenses/lgpl-3.0.html 获取）。
2. **保留用户替换 / 重链接 Qt 库的自由**：
   - **Windows 端**：保留动态 `.dll` 形式（由 `windeployqt` 生成），用户可直接替换接口兼容的 Qt DLL。
   - **Android 端**：本仓库同时公开完整构建配置（[CMakeLists.txt](CMakeLists.txt) 与 [android/](android)），用户可使用自行修改并重编的 Qt `.so` 重新打包并签名安装 APK。

---

## 2. 其他第三方依赖

| 组件 | 用途 | 许可证 |
| --- | --- | --- |
| **AndroidX Core** (`androidx.core:core:1.17.0`) | Android 状态栏 / 安全区 WindowInsets 适配 | `Apache-2.0` |
| **MinGW-w64 运行时** (`libstdc++-6.dll`, `libgcc_s_seh-1.dll`, `libwinpthread-1.dll`) | Windows C++ 运行时库 | `GPL-3.0-with-GCC-exception` / `MIT` / `ZPL-2.1` |
| **zlib** | Windows 安装包（[pack_payload.cpp](packaging/windows/pack_payload.cpp) / [setup_main.cpp](packaging/windows/setup_main.cpp)）载荷压缩与解压 | `Zlib` |
| **`@vercel/blob`**（`web/`） | Vercel 私有/加密 Blob 存储 SDK | `Apache-2.0` |
| **`pg`**（`web/`） | Vercel Postgres / Neon PostgreSQL 客户端 | `MIT` |
| **CMake** / **Gradle** | 跨平台构建工具（仅构建期使用，不随应用链接） | `BSD-3-Clause` / `Apache-2.0` |
