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

## 单人 Web 帧率与 CPU 限速

在 Windows 11、Core Ultra 7 265K、RTX 5080、150 Hz 显示器上测试上文打包的 Release。Chrome 158.0.8127.37 通过 ANGLE D3D11 使用独显。协议宿主载入正式 Runtime、日文数据、GDI 字库和 OGG 音乐。浏览器视口为 1280×960，游戏内部绘制分辨率分别为 640×480 和 1280×960。

普通场景选用早苗 Normal 录像 15228 的一面道中，从关内第 600 帧起采样。压力场景在 thprac 里选择 Extra 终符「虫姬殿下的闪耀忙乱的日常」、阶段参数 4，灵梦、7 残机、3 符卡、400 火力，原地不操作，用原生菜单保存录像，再从第 360 帧起采样。每个场景重复使用同一份录像，各测约 600 个逻辑步。载入和预热结束后，用正常 SDL 时钟原速回放。CPU 倍率为 Chrome DevTools 的限速设置。

每次实际交换画布后才计一次呈现，逻辑步读取关内录像帧号。呈现间隔按提交该帧的 RAF 时间戳计算，处理耗时取整次游戏回调的同步墙钟时间。各列的 P95 单位均为毫秒。150 Hz 屏幕上锁 60 时，帧间隔会在约 13.33 和 20.00 ms 之间交替。共用统计器按本次实测刷新周期给出的间隔 P95 上限约为 20.8 ms，另要求呈现至少 59.5 FPS、逻辑 59.5–60.5 Hz、回调 P95 不高于 16.67 ms。[上游帧节奏统计器](../../tools/ports/frame-pacing.mjs) · [TH13 真实帧循环方法](../../ports/th13/archive/th13-performance-investigation-20261105/README.md)

| 内部分辨率 | 场景 | CPU 限速 | 呈现设置 | 呈现 FPS | 逻辑 Hz | 间隔 P95 | 回调 P95 | 超 16.67 ms 回调／总呈现 |
| --- | --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 640×480 | 一面道中 | 1× | 锁 60 | 60.00 | 60.00 | 20.02 | 3.16 | 0/600 |
| 640×480 | Extra 终符 | 1× | 锁 60 | 60.00 | 60.00 | 20.04 | 4.02 | 0/600 |
| 640×480 | 一面道中 | 1× | 跟随 150 Hz | 150.01 | 60.00 | 6.73 | 4.07 | 0/1500 |
| 640×480 | Extra 终符 | 1× | 跟随 150 Hz | 149.51 | 60.00 | 6.72 | 3.62 | 0/1495 |
| 640×480 | 一面道中 | 6× | 锁 60 | 9.64 | 38.56 | 133.36 | 129.35 | 150/150 |
| 640×480 | Extra 终符 | 6× | 锁 60 | 9.53 | 38.12 | 166.64 | 159.13 | 150/150 |
| 640×480 | 一面道中 | 12× | 锁 60 | 2.34 | 9.34 | 533.33 | 488.56 | 150/150 |
| 640×480 | Extra 终符 | 12× | 锁 60 | 2.51 | 10.02 | 533.29 | 457.94 | 150/150 |
| 1280×960 | 一面道中 | 1× | 锁 60 | 60.00 | 60.00 | 20.03 | 3.02 | 0/600 |
| 1280×960 | Extra 终符 | 1× | 锁 60 | 60.04 | 60.04 | 20.02 | 3.68 | 0/600 |
| 1280×960 | Extra 终符 | 1× | 跟随 150 Hz | 150.01 | 60.00 | 6.72 | 3.54 | 0/1500 |
| 1280×960 | Extra 终符 | 2× | 锁 60 | 58.80 | 60.00 | 20.03 | 6.74 | 12/588 |
| 1280×960 | Extra 终符 | 3× | 锁 60 | 55.04 | 58.86 | 26.68 | 11.58 | 18/561 |
| 1280×960 | Extra 终符 | 3× 复测 | 锁 60 | 55.70 | 59.25 | 26.67 | 11.86 | 18/564 |
| 1280×960 | Extra 终符 | 6× | 锁 60 | 10.39 | 41.34 | 133.33 | 128.74 | 151/151 |

本机原速的所有窗口均达到上游 60 Hz 门槛。1280×960 的 Extra 终符在 2× 限速时仍按 60 Hz 推进，实际呈现降至 58.80 FPS。3× 两次均低于门槛，单次回调最长分别达 152.54 和 147.49 ms。在 640×480 的 6× 与 12× 窗口，两个场景都用 150 次呈现推进了 600 个逻辑步。当前调度器每次最多补四步，每一步执行绘制队列，循环结束才交换一次画布。[补帧上限](../../ports/th18/portable/sdl/FrameCadence.hpp) · [SDL 帧循环](../../ports/th18/src/platform/sdl_app.cpp)

## 补帧优化后的单人 Web 复测

独立源码 `eef152f` 对应集成构建 `5db3d94d`。以同机重跑的旧 Release `19e13388` 为对照。两端读取上一节的早苗 Normal 一面录像 15228 和同一份灵梦 Extra 终符练习录像。在相同的 Windows 11、RTX 5080、Chrome 158、150 Hz 显示器上使用原速 SDL 时钟，打开 OGG，串行测试。表内均为 1280×960、锁 60 呈现，记录约 600 个逻辑步。最后一列从实际呈现间收集不重叠的约一秒窗口，给出其中最低的逻辑推进率。

| 场景 | CPU 限速 | 逻辑 Hz（旧 → 新） | 呈现 FPS（旧 → 新） | 回调 P95 毫秒（旧 → 新） | 新版最低一秒逻辑 Hz |
| --- | ---: | ---: | ---: | ---: | ---: |
| 一面道中 | 3× | 59.96 → 60.00 | 59.96 → 60.00 | 12.12 → 4.42 | 59.81 |
| Extra 终符 | 3× | 58.56 → 60.00 | 54.95 → 58.30 | 11.38 → 6.94 | 59.81 |
| 一面道中 | 6× | 40.04 → 60.04 | 10.01 → 60.04 | 127.94 → 11.61 | 59.42 |
| Extra 终符 | 6× | 35.86 → 56.68 | 8.96 → 52.90 | 180.11 → 15.65 | 37.01 |

Extra 终符在 6× 下仍有集中掉速。失误特效高峰中，正式包的最长回调为 237.13 ms，独立 Release 与正式包的整段平均逻辑推进率分别为 56.82 和 56.68 Hz。640×480 复测时，3× 的一面与 Extra 分别为 60.00、59.96 逻辑 Hz，6× 分别为 60.00、56.08 逻辑 Hz。1280×960 无 CPU 限速、跟随屏幕时，两段均为 60.00 逻辑 Hz，呈现分别为 150.00 和 150.01 FPS。

参照 TH13 和 TH17 在补帧中保留有状态绘制回调的做法，TH18 每个到期逻辑步仍处理输入、动画、背景过渡、两张游戏区离屏纹理和截图请求。前景战斗中即将被后续步覆盖的最终颜色合成可省，窗口只提交最终画面。Web ANM 按原队列顺序索引绘制层，WebGL 仅提交变化的状态；重复角度的 FSINCOS 按输入位、控制字和异常标志复用原始扩展精度结果。[TH13 实现](../../ports/th13-mp/web/cpp/sdl/SceneDisplay.cpp) · [TH17 实现](../../ports/th17-mp/web/cpp/sdl/BrowserRuntime.cpp) · [TH18 帧循环](../../ports/th18/src/platform/sdl_app.cpp)

逐步回放核对了两版本从第 1 帧至一面 1200、Extra 960 帧的公开游戏状态，包括输入、自机位置、残机、符卡、火力和分数，逐帧一致。另让候选在正常 SDL 路径连续补帧，比较两段各五个战斗画面和三个暂停动画画面，384×448 游戏区逐像素相同。Extra 在旧版自身的不同加载时长下也出现过两种 Boss 视觉相位，核对使用整段处于同相位的独立会话。

普通版重新通过上游源码、资源发布包及离线 ZIP 校验。正式 WASM 由 2,267,413 增至 2,583,113 字节；1280×960 的新旧样本中，WASM 线性内存均为 322,174,976 字节。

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
