# Xnap (Pure C++ GUI & CLI)

纯 C++20 实现的 X 推文截图渲染工具，**零第三方库、零浏览器内核、零外部运行依赖**，同时提供 **极简白色原生 Windows GUI (`Xnap.exe`)** 与 **交互式命令行 CLI (`xnap-cli.exe`)**，并支持**多级回复上下文叠加截图**。

## 核心功能

- **极简白色桌面 GUI (`Xnap.exe`)**：全中文界面、浅色窗口、默认即「浅色 / 透明 / 无边距 / 自适应 / 2x」，配备分段轨道控件、渐变色板圆钮、独立字体输入框与下拉组合、硬件加速平滑滚动与缩放、多格式导出（PNG / JPEG / BMP / TIFF / WebP）与快捷键保存（`Ctrl+S`）/ 复制（`Ctrl+C`）。
- **交互式 CLI (`xnap-cli.exe`)**：无参数直接运行进入交互式引导，也可直接传参执行，默认使用系统预设字体，体积轻量。
- **仿 X 详情页多级回复链截图**：当输入链接是一条回复推文时，自动向上回溯上级回复（最多 8 级）；可在 GUI 一键开关 **「回复上下文」**，或 CLI 传 `--no-replies` 关闭。
- **FxTwitter 数据源**：通过 WinHTTP 请求 `api.fxtwitter.com` 获取主推文与上级回复链的完整文本、作者认证徽章、媒体图片/视频封面与互动/浏览量数据。
- **Direct2D + DirectWrite + WIC 渲染**：支持中/日/韩与彩色 Emoji、多字体回退组合、135° CSS 渐变、柔和阴影、1–4 图网格、1x–4x 缩放以及真透明背景 PNG。

## 功能截图

| 主界面 | 单条推文与视频封面 |
| --- | --- |
| ![主界面](docs/screenshots/01-main-ui.png) | ![单条推文与视频封面](docs/screenshots/02-single-tweet.jpg) |

| 单级回复上下文 | 多级回复链叠加 |
| --- | --- |
| ![单级回复上下文](docs/screenshots/03-single-reply.jpg) | ![多级回复链叠加](docs/screenshots/04-multi-reply.jpg) |

## 编译构建

```powershell
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## 使用示例

```powershell
# 启动中文桌面 GUI
.\build\Xnap.exe

# 带链接启动 GUI
.\build\Xnap.exe "https://x.com/NightBracelona/status/2128880080453619830"

# 直接运行 CLI 进入交互模式
.\build\xnap-cli.exe

# CLI 命令行模式生成截图
.\build\xnap-cli.exe "https://x.com/NightBracelona/status/2128880080453619830"
```

## 鸣谢

- **[xholic](https://xholic.ai/tools/tweet-to-image/)**：感谢 xholic 在推文卡片视觉设计与排版风格方面提供的灵感与参考。
- **FxTwitter (FixTweet)**：感谢 `api.fxtwitter.com` 提供的公开推文与译文数据接口。
