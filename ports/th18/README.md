# TH18 · 東方虹龍洞 ～ Unconnected Marketeers.

[适配检查](ADAPTATION.md) · [开发入口](docs/DEVELOPMENT.md)

本目录是日文 Windows v1.00a 的单人移植。Win32、SDL3 桌面和 Web 共用 `src/` 中的模拟、关卡脚本、录像和存档代码。源码与移植维护历史见[独立仓库](https://github.com/owo-aya/th18)。

## 在 Eagler Touhou 中构建

从主仓库根目录运行以下命令，将 SDK 参数替换为本机路径。需要 Node.js 24、CMake、Ninja 和 Emscripten。首次 Web 构建会获取指定版本的 SDL3 与 FreeType。

```sh
node tools/workspace.mjs select th18 --variant=normal
node launcher/scripts/build-runtime.mjs --game=th18 --variant=normal --emsdk=/path/to/emsdk
```

构建目录为 `ports/th18/build/web/normal`，可打包文件在其 `dist/` 中。Launcher 通过同源且已启用跨源隔离的页面加载 `th18.html`，提供游戏 DATA、字体和选定的音乐。Runtime 在 `/savesth18` 中保存配置、成绩、录像和截图。

## 本地资源

准备日文 v1.00a 的 `th18.dat`、`thbgm.dat`，安装 Python 3 与 thtk 的 `thdat`。音乐转换使用 PATH 中的 FFmpeg，也支持自托管工具安装的 `imageio-ffmpeg`。从主仓库根目录运行下列命令。

```sh
node launcher/scripts/prepare-th18-content.mjs --original=/path/to/TH18 --output=/path/to/th18-content
```

将 `EAGLER_TH18_CONTENT_DIR` 指向生成的内容目录，将 `EAGLER_DEVELOPMENT_VANILLA_FONT` 和 `EAGLER_DEVELOPMENT_UNICODE_FONT` 分别指向 `msgothic.ttc` 和 Unifont 的 `unifont.otf`，再设置 `EAGLER_DEVELOPMENT_GAMES=th18`。从 launcher 目录启动[联调服务器](../../launcher/docs/DEVELOPMENT.md)。原版程序、DAT、音乐与字体由用户提供。

Windows 上的 `portable/prepare-fonts.ps1` 可从本机字体生成原版 GDI 字面覆盖数据。组装拥有相应字体使用权限的私有游戏包时，可给上游 `package-server.mjs` 传入 `--th18-gdi-font=/path/to/th18-gdi.bin`。该文件随游戏数据挂载在 `/game/fonts/th18-gdi.bin`，独立页从本机资源目录的 `fonts/` 读取。普通 TTC 输入使用 FreeType。

## 独立运行

在源码仓库中，`portable/build.cmd` 构建 Win32，`portable/build-sdl.cmd` 构建 SDL 桌面，`portable/build-web.cmd` 构建独立网页。桌面目标使用 x86 工具链。独立运行说明、原版对照的范围与操作见[项目文档](https://github.com/owo-aya/th18/blob/main/README.md)。

方向键移动，Z 确定／射击，X 使用符卡，Shift 低速，C 使用主动能力卡，D 切换主动卡，Esc 暂停。游戏记录保持 TH18 的原版格式，录入额外触控位移的录像由 Launcher 导出为 `.rpyx`。

按 P 或 Home 可将当前画面保存到用户目录下的 `snapshot/th18_000.bmp` 等编号文件。网页端可在 Launcher 的文件管理中下载截图。

在 Launcher 的游戏选项中启用 thprac 后，可在标题或关卡练习选择页点击练习按钮，或按 Backspace 打开面板。可指定机体、难度、关段、持卡和初始资源。练习条件随录像保存。独立网页可通过 `?thprac=1` 启用，Win32 和 SDL 启动脚本接受 `--thprac`。

普通游戏和未标记的旧录像默认按日文原版的 XYZ 点积决定 Extra 六符的发弹端点。原版在 60 Hz 光栅等待和高刷新率的 QPC 调度下会读到不同的激光消除数据，因此同一录像可能换边。显式启用 thprac 后使用 XY 点积。带有明确选边标记的录像按录制时的规则播放，开合面板不改变当局的选边规则。

归属、素材来源及第三方组件的许可证见[项目声明](https://github.com/owo-aya/th18/blob/main/NOTICE.md)与[随附声明](portable/licenses/)。
