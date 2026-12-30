<div align="center">
  <img src="assets/app_logo.png" width="76" alt="CtrlWard" />
  <h1>CtrlWard</h1>
  <p><strong>Windows 桌面端轻量化插眼与回跳工具</strong></p>
  <p>把《英雄联盟》的「插眼」与「传送」搬到日常桌面，为网页评论、视频进度、本地文件与常用窗口留下随时可回访的标记。</p>

  <p><img src="https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0f172a?style=flat-square&logo=windows11&logoColor=white" alt="" /> <img src="https://img.shields.io/badge/License-MIT-059669?style=flat-square" alt="" /> <img src="https://img.shields.io/badge/Privacy-100%25%20Local-334155?style=flat-square" alt="" /> <img src="https://img.shields.io/badge/Browser%20Extension-Not%20Required-475569?style=flat-square" alt="" /></p>

  <p><a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/v/release/usernamedadad/CtrlWard?style=flat-square&label=Release&color=e11d48" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/releases"><img src="https://img.shields.io/github/downloads/usernamedadad/CtrlWard/total?style=flat-square&label=Downloads&color=059669" alt="" /></a> <a href="https://github.com/usernamedadad/CtrlWard/stargazers"><img src="https://img.shields.io/github/stars/usernamedadad/CtrlWard?style=flat-square&label=Stars&color=0f172a" alt="" /></a></p>

  <p><a href="README.md">English</a> · <strong>简体中文</strong></p>
</div>

<!-- 提示：后续可在此处放入工作台截图或插眼 / TP 演示动图 -->

## 核心功能

相比越积越乱的浏览器收藏夹，CtrlWard 更适合记录临时要回看的内容与高频切换的工作现场：

- **假眼（临时标记）**：鼠标停在目标上按 `Alt + W` 即可插眼，无需划选文字或切换窗口。默认保留 24 小时（时长可调），到期自动移入回收站。
- **真眼（永久保存与多目标组合）**：短按 `Alt + G` 永久保存单个目标；按住 `Alt + G` 可连续标记多个网页、文件或窗口并合成一组，后续一键依次切回或重开。
- **桌面小地图与 TP 回跳**：桌面角落悬浮可调大小与透明度的迷你小地图（支持真实峡谷、极简雷达、悬浮球，也可隐藏），展示最近眼位。点击标记或在工作台双击即可 TP 回去；默认带 TP 光柱动画，也可在设置里改为「直接跳转」。
- **守卫外观与纯特效模式**：内置多款带出场与待机动画的守卫皮肤（假眼 / 真眼可分别搭配，附带各款皮肤专属出场原声，也可切为轻柔合成音或静音），并支持导入本地 PNG / GIF 做成自定义皮肤。打开侧栏左下角的「纯特效模式」后，按快捷键仅放桌面动画，不记录眼位。
- **低干扰运行**：关闭工作台后自动留在系统托盘；进入全屏游戏时自动暂停快捷键与桌面守卫显示。

## 下载与上手

运行环境：**Windows 10 / 11（64 位）**，依赖系统自带的 Microsoft Edge WebView2 运行时，**无需安装浏览器扩展**。

从 [Releases](../../releases) 选择一种方式：

- **安装版**：运行 `CtrlWard-x64.msi`，安装后从开始菜单打开。
- **便携版**：将 `CtrlWard-portable.zip` 完整解压后，直接运行 `CtrlWard.exe`。

> 后续发布新版本时，工作台会自动提醒并支持**一键在线更新**（自动下载、校验 SHA-256、静默覆盖升级并重启，安装版与便携版均支持，保留全部眼位数据）；也可在「设置 → 系统」里手动检查或关闭自动检查。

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
| **网页与评论（Edge / Chrome）** | 自动记录评论或段落，TP 优先切回原标签页（已关闭则自动重开）并定位；标记图片 / GIF 时框出对应区域 | 仅支持普通网页；结构非常复杂的页面会回到原网页，可对照现场截图快速找到 |
| **视频进度** | 记录当前播放时间，**关闭网页重开也能恢复**——B 站 / YouTube 通过链接直接跳回原进度，其他支持自动播放与媒体进度控制的网页视频重开后也会自动拉回 | 插眼前建议先开始播放；若站点拦截自动播放或播放器不支持读写进度，会重新打开原视频页并提示记录的时间点 |
| **桌面软件与本地文件** | 切回原应用窗口；资源管理器里可直接打开目录并选中目标文件 | 不读取闭源桌面软件（如 B 站 / 抖音客户端）的内部评论区，评论定位建议用网页版 |
| **真眼多目标组合** | 依次切回或重开多个网页、文件与窗口，尽量恢复窗口原本的位置和大小 | 不保存未提交的编辑草稿、登录状态或跨虚拟桌面状态 |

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
