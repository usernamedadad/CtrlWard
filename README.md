<div align="center">
  <img src="assets/app_logo.png" width="76" alt="CtrlWard" />
  <h1>CtrlWard</h1>
  <p><strong>A lightweight desktop warding &amp; teleport tool for Windows</strong></p>
  <p>Bring <em>League of Legends</em> wards and Teleport to your desktop — drop quick markers on comments, video timestamps, local files, and active windows, then jump right back whenever you need them.</p>

  <p><img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0f172a?style=flat-square&logo=windows11&logoColor=white" alt="" /> <img src="https://img.shields.io/badge/License-MIT-059669?style=flat-square&logoColor=white" alt="" /> <img src="https://img.shields.io/badge/Privacy-100%25%20Local-334155?style=flat-square" alt="" /> <img src="https://img.shields.io/badge/Browser%20Extension-Not%20Required-475569?style=flat-square" alt="" /></p>

  <p><a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/v/release/usernamedadad/CtrlWard?style=flat-square&label=Release&color=e11d48" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/downloads/usernamedadad/CtrlWard/total?style=flat-square&label=Downloads&color=059669" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/stargazers"><img src="https://img.shields.io/github/stars/usernamedadad/CtrlWard?style=flat-square&label=Stars&color=0f172a" alt="" /></a></p>

  <p><strong>English</strong> · <a href="README.zh-CN.md">简体中文</a></p>
</div>

<!-- Tip: Add a short warding + TP demo GIF or workbench screenshot here for the best GitHub first impression -->

## Features

Unlike browser bookmarks that pile up endlessly, CtrlWard is built for temporary return points and fast context switching across your desktop:

- **Stealth Wards (Temporary Anchors)**: Hover over any comment, video, webpage, file, or window and press `Alt + W` — no text selection or window switching required. Expires automatically after 24 hours (configurable) into Trash.
- **Control Wards (Permanent & Multi-Target Scenes)**: Tap `Alt + G` to permanently save a single target, or hold `Alt + G` to chain multiple tabs, files, and windows into one Control Ward group and restore them together.
- **Desktop Minimap & One-Click TP**: A resizable floating minimap in the corner of your screen (supports Rift, Radar Glass, Orb, or Hidden) displays your recent wards. Click a marker or double-click in the workbench to Teleport back — with either classic TP beam effects or instant jump.
- **Ward Skins & Pure-VFX Mode**: Includes multiple animated ward skins with spawn/idle animations and skin-specific placement audio (soft synth and mute options also available), plus custom PNG / GIF skin import. Toggle **Pure-VFX Mode** in the sidebar to drop wards purely for fun without saving entries.
- **Low-Friction Background Operation**: Closing the workbench minimizes quietly to the system tray; automatically pauses hotkeys and overlays when a fullscreen game is active.

## Getting Started

Requires **Windows 10 / 11 (64-bit)** with the built-in Microsoft Edge WebView2 Runtime. **No browser extension is needed.**

Download from [Releases](../../releases):

- **Installer**: Run `CtrlWard-x64.msi` and launch CtrlWard from the Start Menu.
- **Portable**: Extract `CtrlWard-portable.zip` completely and run `CtrlWard.exe`.

> Built-in **one-click auto-update**: when a new release is published, the workbench prompts you to update directly in-app (downloads, verifies SHA-256, silently upgrades both MSI and Portable installs, and relaunches automatically while preserving all wards). You can also check manually or turn off startup checks in **Settings → System**.

### Default Hotkeys

| Hotkey | Action |
| --- | --- |
| `Alt + W` | Drop Stealth Ward (auto-detects comment, video, webpage, file, or window under cursor) |
| `Alt + G` | Drop Control Ward (tap for single target; hold to chain multiple targets into a group) |
| `Alt + V` | Capture active video timestamp only |
| `Alt + P` | Capture whole webpage or current folder only |
| `Alt + R` | Open radial action wheel (Stealth / Control / TP / Workbench / Clear) |
| `Alt + J` | Show or hide the workbench |

> Every hotkey can be customized in **Settings → Shortcuts** (`Alt`, `Ctrl + Alt`, or single key + custom letter). Use the circular pin button at the top-left of the workbench to switch between keeping new wards visible on target windows or auto-hiding them after the spawn animation. Persistent wards on desktop can be dragged to reposition or right-clicked to clear.

## Supported Scope & Current Limits

| Scenario | What Works | Current Limits |
| --- | --- | --- |
| **Webpages & Comments (Edge / Chrome)** | Saves comments or passages, reuses the original tab (or reopens it if closed), and scrolls back; frames images/GIFs when targeted | Standard web pages only; highly dynamic layouts fall back to the page URL with your saved snapshot for quick reference |
| **Video Timestamps** | Records playback time and restores it even after closing the tab — Bilibili & YouTube reopen directly at the exact timestamp, and other web players that autoplay & expose media controls seek back automatically | Start playback before warding; if a site blocks autoplay or uses a protected player that doesn't expose seek controls, CtrlWard reopens the page and shows the saved timestamp |
| **Desktop Apps & Local Files** | Brings back the original app window; File Explorer opens the folder and highlights the exact file | Does not inspect internal feeds/comments inside closed-source desktop clients (use the browser version for comment-level tracking) |
| **Control Ward Groups** | Switches back to or reopens all saved items and restores regular window bounds | Does not save unsaved editor drafts, login sessions, or cross-virtual-desktop layouts |

## Local Data & Privacy

CtrlWard requires no account and never uploads your wards:

- Saved ward records are stored locally and encrypted under your current Windows user account and are never uploaded.
- Network access is only used to query GitHub Releases when **Auto-check for updates on startup** is enabled or when you click **Check for updates** (can be turned off anytime in **Settings → System**).
- When **Snapshot Capture** is enabled, a small region around the cursor is saved as a **standard unencrypted PNG** (default: `%LOCALAPPDATA%\CtrlWard\shots`). You can change the folder or turn snapshots off anytime in **Settings → General**.
- Avoid dropping wards or taking snapshots on pages containing passwords, payments, or other sensitive information.

## Build from Source

Install **Visual Studio 2022 C++ Build Tools** and the **Windows SDK**, then run from the repository root:

```powershell
.\make.cmd release
```

The first build fetches dependencies automatically and outputs `bin/release/CtrlWard.exe`.

## License & Asset Notice

CtrlWard is a free, independent open-source fan project. Original source code and documentation are licensed under the [MIT License](LICENSE), copyright CtrlWard contributors.

*League of Legends* icons, ward skins, animations, maps, cursors, and sound effects are copyright Riot Games, Inc. and are **excluded from the MIT License**. Third-party software notices are listed in [THIRD-PARTY.txt](THIRD-PARTY.txt).

For any rights inquiry or asset removal request, please open an issue in this repository noting the affected file and version (do not include private contact details).

> CtrlWard was created under Riot Games' "Legal Jibber Jabber" policy using assets owned by Riot Games. Riot Games does not endorse or sponsor this project.
>
> CtrlWard isn't endorsed by Riot Games and doesn't reflect the views or opinions of Riot Games or anyone officially involved in producing or managing Riot Games properties. Riot Games, and all associated properties are trademarks or registered trademarks of Riot Games, Inc.
