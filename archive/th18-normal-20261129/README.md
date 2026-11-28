# TH18 普通版验收记录

[适配检查](../../ports/th18/ADAPTATION.md) · [源码接入登记](../../docs/migration/th18-eagler-20261129.json)

## Launcher 普通版构建

| 字段 | 记录 |
| --- | --- |
| 提交及源码 | `19e1338853e3dd33a310c73c6ff0b4979d99d6d9` 的 `ports/th18`，干净源码树 |
| 公共库 | 同一提交的 `common`，干净源码树 |
| 构建与环境 | Windows，Emscripten 7.0.0，CMake / Ninja，`normal`、Release、`TH18_PLATFORM=web`、`TH_ENABLE_THPRAC=ON`、`TH_ENABLE_THCRAP=OFF`、`TH_EXTERNAL_ASSETS=ON`、`TH_WEB_MUSIC=BASE`、`TH_WEB_SHARED_FONT=ON` |
| 检查编号 | BUILD-02、BUILD-03 |
| 操作与结果 | 运行 `node launcher/scripts/build-runtime.mjs --game=th18 --variant=normal --emsdk=<SDK>`。成功输出 `ports/th18/build/web/normal/dist/`，Runtime 声明 `thprac: true`。 |
| 附件 | 上游执行记录 `artifacts/validation/source-builds/th18-normal.json`，构建文件清单 `dist/runtime-files.json`。`runtime/th18.wasm` 为 2,267,413 字节，SHA-256 为 `a9f3e7f97a617cfd2860e0cec994016cb51b4a96ec57ad46094f1ccf3eb6ee3a`。 |

适配表中的 `e8d4e578` 对应先前的浏览器验收，`19e13388` 对应归档中的重新构建和最终打包。期间 `ports/th18` 只有文档改动，两次构建的 WASM 文件身份相同。

从该 `dist/` 用 `package-server.mjs` 组装单作托管验收站点，选用 `web-validation-th18` 和启用 thprac 的功能配置。站点的 `runtime-manifest.json` 指向代次 `8eea75691df340a8759e43ada355a3f33febdff1af6a25ae33ef402f990d62bd`，WASM 字节数与哈希同本次构建清单，`site-manifest.json` 对应作品功能为 `thprac: true`。托管站点的 `release-manifest.json` 标识为 `sha256-63c060f959ac3707b04595ca6a61f715a55fbd0bfdce6f8824470bfb6bd8d947`，Launcher 与 Runtime 源码均取自上述干净提交。该站点使用单作 Runtime 目录打包路径，清单中的 `runtimeBuildProvenance` 为 `not-verified-by-packager`。

使用 `verify-server-build.mjs` 核对两个本地站点。托管站点的 649 个文件通过，导入站点的 626 个文件通过。导入站点的 `web-validation-th18-import` 发布标识为 `sha256-968f0df95372c14f9835515eba91cd9aa81fd3c87667f32dba33e3910a773227`，同样声明该 Runtime 代次和 `thprac: true`。以托管站点的游戏包描述生成 `artifacts/validation/th18-offline.zip`，通过 `node launcher/scripts/verify-offline-game-package.mjs artifacts/validation/th18-offline.zip th18`，版本 `760f5e8ba799cf12`，包含 22 个资源文件，ZIP 为 192,012,163 字节。

## Launcher 实际运行

以下浏览器验收使用 `e8d4e578aa160c3d459359a24f45431c3f8a5cba` 的正式 Runtime，以及该次打包时的 Launcher 工作树（身份 `86c04027aee7e1848b694d710ea7ce891b8b7848b50e670218fe10c8c3f5d6a1`）。该次 Runtime 与上面干净提交重新构建的 Runtime 代次相同。

Windows Chrome 在本地托管站点 8139 经作品卡、首次使用提示和高级设置启用 thprac。收到 `first-frame` 后从练习面板启动一面，进入 `playerState=1`、`world>100`。本地导入站点 8140 通过离线 ZIP 安装后也能打开练习面板。两站点及离线运行都挂载了 24,552,098 字节的 GDI 字库。

停止 8140 服务并禁用 Chrome HTTP 缓存，确认直接请求失败。此时刷新站点仍可打开作品卡并实际开局，136 字节的原生 `th18.cfg` 逐字节一致。

开发站点的流式音乐以 `3a02a301` 的集成为准。首次选择无音乐时启动未请求 OGG，刷新后切回流式播放。打开完整原生正常通关录像的第六关时，请求顺序为 01、03、04（已在途）、13、14、05。第六关在其余曲目完成前开始且输出非零 PCM，切到扩展录像的一面也有 PCM。

更新后的 8138 Launcher 在浏览器持久文件中打开 `th18_01.rpy`，工作台列出灵梦 Easy 六个可选关卡和分数 707,279,860。选择六面后确认实际使用该录像，世界时钟推进且 BGM 输出非零 PCM。同一实例切换到触控录像 `th18_02.rpyx` 的一面后，也确认世界时钟推进和出声。

## 独立 Win32 原版参考

Windows x86，日文原版 v1.00a，固定 60 Hz，原生录像菜单，`--fast`，TH18 诊断观察器。读取已审查的 `replay-reference-v1` 参考集，比较录像输入及 RNG、自机、分数和资源、卡牌与自机弹。原版 EXE、资源、各录像与逐帧文件的身份见本地参考集 `manifest.json`，比较结果见 `replay-reference-v1-comparison.json`。逐帧参考对应纯原版 XYZ 策略。正式编入 thprac 的版本使用 XY 策略，另行验收。

| 样本 | 已比较逻辑帧 | 原版结束位置 |
| --- | ---: | --- |
| 内置 Demo 1 | 4,844 | 三面录像帧 4,844 |
| 内置 Demo 2 | 5,607 | 二面录像帧 5,607 |
| 内置 Demo 3 | 5,429 | 四面录像帧 5,429 |
| 内置 Demo 4 | 5,502 | 一面录像帧 5,502 |
| 魔理沙 Lunatic 15113 | 105,446 | 六面录像帧 27,463，通关结算 |
| 魔理沙 Extra 13578 | 115,140 | 七面录像帧 115,140，原版商店后失步至 ReplayEnd |
| 魔理沙 Extra 13721 | 54,388 | 七面录像帧 54,388，通关结算 |

七份样本的已比较字段均一致。15113 和 13721 的关底分数加关卡、残机与符卡奖励后，与录像的通关分数一致。13578 的终点对应原版失步后的实际回放结束。命令、样本来源与参考维护办法见[本作 Replay Verifier](../../ports/th18/tools/replay-verifier/README.md)。

独立源码 `340e0ad` 的 Win32 Release 候选（`TH_ENABLE_THPRAC=ON`）另行执行 `suite.mjs quick`，读取上述固定原版参考。四份内置 Demo 都完整比较到表中所列的结束位置，结果均为逐帧相等。

同机 Windows 150 Hz 对照使用咲夜 Extra 13759。未改原版与按 60 Hz 查询的原版均到达七面录像帧 115,372。两次运行发生 69 次激光选边差异，结束擦弹分别为 56,791 和 56,603。固定 60 Hz 对照采用后者。

## 历史 Win32 普通输入通关

本机 Win32 x86 构建包含 ANM 声明顺序修正（后纳入 `44c334e`）和 A7 修正。灵梦 Easy 从标题进入普通模式，打完六面，经过结局与职员表，回到标题并保存 92,952 字节的原版格式录像。再用这份通关存档进入已解锁的 Extra，普通输入打完七面并保存 41,118 字节的原版格式录像。输入、存档与日志分别保存在本地 `th18-validation/regular-easy-clear.input`、`ports/th18/build/native/full-clear/` 和 `ports/th18/build/native/extra-clear/`。这两次运行的精确源码树身份未登记。

## Win32 整局输入与刷新率

日文原版 v1.00a 和 Win32 Release 候选读取同一份 `regular-easy-clear.input` 的种子与按键，双方在普通游戏路径推进。候选为 `ports/th18/build/native/th18.exe`（`TH_ENABLE_THPRAC=ON`），路线覆盖主线六面。使用的游戏修正随后纳入 `44c334e`（ANM 声明顺序）和 `26545c7`（解锁通知的加载门槛）。控制器修正随后纳入 `168f8ed`，用于同步结局加载和流程边界。

```text
compare18 --batch --fast --offscreen --display-60hz --observe --limit 112615 --compare-load ../th18-validation/regular-easy-clear.input
```

观察字段至 112,615 逻辑帧无首差，返回 0，最后状态为 `app=4/4 menu=1/1 substate=2/2`。两端都通关并保存 `replay/th18_01.rpy`，本地输出分别在 `ports/th18/build/native/story-scenes-original/` 和 `ports/th18/build/native/story-scenes-candidate/`。

结局鉴赏另行从两端菜单打开两页。修正 ANM 两条绘制队列和鉴赏菜单的标题子状态后，以 `--fast` 运行并观察两页画面，两端都显示月亮和结局内容。

编入 thprac 的两次 Win32 候选运行分别采用 60 Hz 和 150 Hz，使用同一份咲夜 Extra 13759 录像。双方都到达 ReplayEnd，导出的 115,586 个 FrameEnd 记录逐帧相等。灵梦 Extra 13896 在物理 150 Hz 的第 66,816 tick 显示配置差异。未改原版以 XYZ 计算选近端，编入 thprac 的候选沿用 thprac 的 XY 计算（200.110641）选远端。

## 历史 Web Runtime

Chromium 158.0.8127.37 使用私有原版 DATA 运行正式普通版 Runtime 和协议宿主。工作台报告记录提交 `2b4ecbc6b25627f1f40b054780daaa46496935aa`，Runtime WASM SHA-256 为 `f2009d3311e4c65bd9b2bf248b8735468fb3ef501b7ce80abb11031ff92e8f11`。完成选择普通录像和扩展录像、定位与倍速播放。扩展录像经原生菜单回放后，在一面第 131 个逻辑帧恢复录制位置 `(39.5, 381.25)`。工作台报告及 Runtime 文件身份保存在本地输出 `ports/th18/build/workbench-verification/report.json`。

虚拟手柄报告记录提交 `fecea2a3d69508bd7a749c16bf5f209c38d1425a` 和独立 WASM。Chromium 的虚拟设备经 Launcher 映射传递射击、低速和方向；松开按键和断开设备后恢复中立输入。报告见本地输出 `ports/th18/build/eagler-host-results/report.json`。
