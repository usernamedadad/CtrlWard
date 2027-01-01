<div align="center">
  <img src="assets/app_logo.png" width="76" alt="CtrlWard" />
  <h1>CtrlWard</h1>
  <p><strong>轻量级 Windows 桌面应用 · 插眼与回跳工具</strong></p>
  <p>把《英雄联盟》的「插眼」与「传送」搬到日常桌面，为网页评论、视频进度、本地文件与常用窗口留下随时可回访的标记。</p>

  <p><img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0f172a?style=flat-square&logo=windows11&logoColor=white" alt="" /> <img src="https://img.shields.io/badge/License-MIT-059669?style=flat-square" alt="" /> <img src="https://img.shields.io/badge/Privacy-100%25%20Local-334155?style=flat-square" alt="" /> <img src="https://img.shields.io/badge/Browser%20Extension-Not%20Required-475569?style=flat-square" alt="" /></p>

  <p><a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/v/release/usernamedadad/CtrlWard?style=flat-square&label=Release&color=e11d48" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/downloads/usernamedadad/CtrlWard/total?style=flat-square&label=Downloads&color=059669" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/stargazers"><img src="https://img.shields.io/github/stars/usernamedadad/CtrlWard?style=flat-square&label=Stars&color=0f172a" alt="" /></a></p>

  <p><strong>简体中文</strong> · <a href="README.en.md">English</a></p>
  <p><strong><a href="https://github.com/usernamedadad/CtrlWard/releases/latest/download/CtrlWard-x64.msi">下载安装版 MSI</a></strong> · <a href="https://github.com/usernamedadad/CtrlWard/releases/latest/download/CtrlWard-portable.zip">下载便携版 ZIP</a></p>
</div>

<div align="center">
  <img src=".github/assets/demo.gif" width="800" alt="CtrlWard 演示 — 在网页评论上按 Alt + W 插假眼，切换标签页后点击小地图 TP 回跳定位" />
  <br />
  <img src=".github/assets/workbench.png" width="396" alt="CtrlWard 桌面工作台主界面" />
  <img src=".github/assets/skins.png" width="396" alt="CtrlWard 守卫外观与皮肤库" />
</div>

## 核心功能

相比越积越乱的浏览器收藏夹，CtrlWard 更适合记录临时要回看的内容与高频切换的工作现场：

- **假眼（临时标记）**：鼠标停在目标上按 `Alt + W` 即可插眼，无需划选文字或切换窗口。默认保留 24 小时（时长可调），到期自动移入回收站。
- **真眼（永久保存与多目标组合）**：短按 `Alt + G` 永久保存单个目标；按住 `Alt + G` 可连续标记多个网页、文件或窗口并合成一组，后续一键依次切回或重开。
- **桌面小地图与 TP 回跳**：桌面角落悬浮可调大小与透明度的迷你小地图（支持真实峡谷、极简雷达、悬浮球，也可隐藏），展示最近眼位。点击标记或在工作台双击即可 TP 回去；默认带 TP 光柱动画，也可在设置里改为「直接跳转」。
- **守卫外观与纯特效模式**：内置多款带出场与待机动画的守卫皮肤（假眼 / 真眼可分别搭配，附带各款皮肤专属出场原声，也可切为轻柔合成音或静音），并支持导入本地 PNG / GIF 做成自定义皮肤。打开侧栏左下角的「纯特效模式」后，按快捷键仅放桌面动画，不记录眼位。
- **低干扰运行**：关闭工作台后自动留在系统托盘；进入全屏游戏时自动暂停快捷键与桌面守卫显示。

## 下载与上手

运行环境：**Windows 10 / 11（64 位）**，依赖系统自带的 Microsoft Edge WebView2 运行时，**无需安装浏览器扩展**。

- **[安装版 MSI](https://github.com/usernamedadad/CtrlWard/releases/latest/download/CtrlWard-x64.msi)**（推荐）下载后双击安装，自动创建桌面和开始菜单快捷方式。
- **[便携版 ZIP](https://github.com/usernamedadad/CtrlWard/releases/latest/download/CtrlWard-portable.zip)** 完整解压后运行 `CtrlWard.exe`，无需安装。

[查看所有版本](../../releases) · [下载最新版 SHA256.txt](https://github.com/usernamedadad/CtrlWard/releases/latest/download/SHA256.txt)

默认开启现场截图。插眼时，CtrlWard 会将鼠标附近的画面保存为本地未加密的 PNG。可在「设置 → 常规」关闭。

- **发给 AI Agent 一键安装**：
  > 帮我安装 Windows 桌面工具 CtrlWard（https://github.com/usernamedadad/CtrlWard）：从最新 GitHub Release 下载 `CtrlWard-x64.msi`，核对 `SHA256.txt` 后静默安装并启动。

<details>
<summary>使用 PowerShell 一行安装</summary>

此命令会下载并执行[安装脚本](scripts/install.ps1)。脚本校验最新版 MSI 的 SHA-256，校验通过后静默安装并启动。

```powershell
irm https://raw.githubusercontent.com/usernamedadad/CtrlWard/main/scripts/install.ps1 | iex
```

</details>

> 安装版与便携版均支持在工作台内**一键自动更新**，升级后保留全部眼位；可在「设置 → 系统」随时关闭自动检查。

### 默认快捷键

| 快捷键 | 功能 |
| --- | --- |
| `Alt + W` | 插假眼（自动识别鼠标下的评论、视频、网页、文件或窗口） |
| `Alt + G` | 插真眼（短按记单处；按住可连续标记多处合并为一组） |
| `Alt + V` | 只记当前正在播放的视频进度 |
| `Alt + P` | 只记当前整页或文件夹 |
| `Alt + R` | 呼出操作轮盘（假眼 / 真眼 / 传送 / 工作台 / 排眼） |
| `Alt + J` | 打开或收起工作台 |

> 所有快捷键都能在「设置 → 快捷键」里改为 `Alt`、`Ctrl + Alt` 或单键，并自由更换字母。工作台左上角圆形图钉按钮可一键切换新眼默认「常驻在窗口上」还是「短暂显示」，单条眼位也可在详情里单独开关；桌面常驻眼支持拖动调位置，右键直接排眼。

## 支持范围与当前限制

| 场景 | 支持效果 | 当前限制 |
| --- | --- | --- |
| **网页与评论（Edge / Chrome）** | 记录评论、段落或图片 / GIF，TP 自动切回或重开原页并定位 | 部分动态加载或无限滚动页面会回到原页顶部，可对照截图快速找到 |
| **视频进度** | 记录播放位置，标签页开着或关闭重开都能直接跳回原进度 | 需先开始播放；不支持自动播放或进度控制的播放器会回到原页并提示时间 |
| **桌面软件与本地文件** | 切回原应用窗口；资源管理器直接打开目录并选中目标文件 | 不读取闭源桌面客户端内部评论区，评论定位建议用网页版 |
| **真眼多目标组合** | 一键恢复多个网页、文件与窗口，尽量还原窗口位置和大小 | 不保存未提交草稿、登录态或跨虚拟桌面状态 |

## 本地数据与隐私

CtrlWard 不设账号，也不会联网上传你的任何眼位记录：

- 眼位数据使用当前 Windows 账户加密保存在本机，不会上传到任何服务器；
- 仅在开启「启动时自动检查更新」或手动点击「检查更新」时访问 GitHub Releases 获取新版本信息，可在「设置 → 系统」里随时关闭；
- 开启「现场截图」后，插眼时会截取鼠标附近一小块画面保存为**普通未加密的 PNG**（默认存放在 `%LOCALAPPDATA%\CtrlWard\shots`），可在「设置 → 常规」里改路径或关闭；
- 请勿在包含密码、支付等敏感信息的页面插眼或截图。

## 从源码构建

安装 **Visual Studio 2022 C++ Build Tools** 与 **Windows SDK** 后，在仓库根目录运行：

```powershell
.\make.cmd release
```

首次构建会自动拉取依赖，编译结果输出至 `bin/release/CtrlWard.exe`。

## 开源许可与素材版权

CtrlWard 是独立的免费开源粉丝项目。原创源码与配套文档采用 [MIT 许可证](LICENSE)，版权归 CtrlWard 贡献者所有。

《英雄联盟》相关图标、守卫皮肤、动画、地图、指针与音效版权归 Riot Games, Inc. 所有，**不包含在 MIT 许可范围内**。其他第三方组件许可详见 [THIRD-PARTY.txt](THIRD-PARTY.txt)。

如对任何素材有版权异议或移除需求，请在仓库 Issues 中注明相关文件与版本（请勿公开个人隐私信息），我们会第一时间处理。

> CtrlWard was created under Riot Games' "Legal Jibber Jabber" policy using assets owned by Riot Games. Riot Games does not endorse or sponsor this project.
>
> CtrlWard isn't endorsed by Riot Games and doesn't reflect the views or opinions of Riot Games or anyone officially involved in producing or managing Riot Games properties. Riot Games, and all associated properties are trademarks or registered trademarks of Riot Games, Inc.
