# TH18 移植开发

## 平台与范围

- `main` 包含 Win32、SDL3 桌面和 wasm32 三个目标，共用游戏机制。Web 入口支持独立页面和 Eagler Touhou 的同源 iframe。
- Windows x86 的 SDL 目标已接通窗口、计时、键盘／手柄、OpenGL 3.3、SDL 音频和 FreeType 字形。相机和动画使用可移植数值库。原生目标使用 D3D9、D3DX、DirectSound 和 GDI。
- DAT 与外部文件的读写已使用 C 文件流及 64 位寻址；递归文件锁保留，解密／压缩与文件格式沿用原实现。已用实际设置菜单写入音量并重启读回、进入一面加载资源。

[项目规则](../AGENTS.md)继续适用。用户已授权按“开发、自己测试、修复、下一项”推进；测试优先走源码和命令行接口，需要人工操作时交给用户，非必要不使用 computer use。

## 浏览器版

先按[根目录 README](../README.md#运行资源)放置原版 DAT，并按下方路径准备工具链。在 Windows PowerShell 中从仓库根目录执行。已有字体和构建产物时，可以直接启动本地服务。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\ports\th18\portable\prepare-fonts.ps1
.\ports\th18\portable\build-web.cmd
.\ports\th18\portable\serve-web.cmd
```

服务只监听本机。打开 [东方虹龙洞](http://127.0.0.1:8180/)，点击“开始游戏”后才读取素材、绘制游戏和启用游戏音频。标题、难度和选人用方向键选择、Z 确认。一面用方向键移动，Z 射击，Shift 低速，X 符卡，Esc 暂停或继续。

`build-web.cmd` 使用 `toolchains/emsdk/` 中已激活的 Emscripten 7.0.0、CMake 和 Ninja。SDL 3.4.2 和 FreeType 2.15.0 优先使用 `toolchains/sdl/SDL3-3.4.2-src/` 和 `toolchains/freetype/freetype-2.15.0/` 的源码，缺少的库由 CMake 在首次配置时按固定提交下载。上游分发目录为 `ports/th18/build/web/dist/`，入口是 `th18.html`。

SDL 在浏览器动画帧回调中以 60 Hz 推进游戏逻辑。高刷呈现复用该逻辑帧已经提交的顶点和绘图状态，在独立的颜色、深度及 `@R` 表面中绘制。同一 ANM 实例连续两帧的位移用于从当前位置向前预测，最多一帧。出生、脚本重新绑定、瞬移与场景切换时直接绘制当前姿态。启动器的 `limitPresentationTo60` 关闭额外呈现。键盘事件由画布进入 SDL 和原按键映射。WebGL 2 使用 GLES 3 着色器，上传时把原版像素转换为对应的 RGBA8、RGBA4 或 RGB565。

`portable/web/serve.py` 为 Wasm 线程设置跨源隔离响应头，并从主项目 `toolchains/game18/` 提供本机的 `th18.dat`、`thbgm.dat` 和字体。设置、成绩与录像写入 IndexedDB 挂载的 `/savesth18`，下次启动时恢复。

托管页面与启动器同源，顶层文档和 iframe 均需支持跨源隔离。启动器在 URL 中提供 `managedData=1`、`gameGeneration`、`runtimeEpoch`。页面向启动器的 `__eaglerPrepareManagedRuntimeDataV1` 领取日文版数据并挂到 `/game/th18.dat`，随后上报 `ready`。`configure` 接收共用字体 `/msgothic.ttc` 和所选音乐资源。Web 版字体使用 RGB ClearType 和 1200 对比度，宿主可用 `/game/fonts/gdi-settings.dat` 覆盖。收到 `launch` 后开始游戏，SDL 交换首帧时上报 `first-frame`。构建产品登记和正式发布使用上游的目录型 Runtime 入口。

已在静音的无窗口 Chromium 用页面键盘从标题进入一面，核对了移动、射击、低速、符卡、暂停和同局恢复。`game.mjs` 的 `gameState()` 可读取菜单、自机、关卡帧和混音状态。

### 本地 OGG 音乐

`python ports/th18/portable/prepare-music.py toolchains/game18` 使用 PATH 中的 `thdat`（Touhou Toolkit）与 `ffmpeg`，按原版 `th18.dat` 内的曲表从 `thbgm.dat` 切出 18 首音乐，输出到本地 `toolchains/game18/bgm-ogg/`。这些曲目只在部署者的素材目录中生成。

本地服务的 `/?music=ogg` 将压缩曲目挂到 `/bgm-ogg/`。游戏按原曲表的样本位置定位和循环，逐块解码到原有的半秒 PCM 缓冲。`/?music=none` 保留音效并跳过音乐下载。直接打开 `/` 时，后台工作线程通过本地 HTTP Range 按需读取原版 `thbgm.dat` 中的 PCM。流式设置按四秒缓冲启动、每半秒补充，预载设置只读取原游戏注册的曲目。

## SDL 构建与开发操作

官方 SDL3 3.4.2 VC 开发包放在主项目 `toolchains/sdl/SDL3-3.4.2/`，FreeType 2.15.0 源码放在 `toolchains/freetype/freetype-2.15.0/`。`ports/th18/portable/build-sdl.cmd` 从 Git common-dir 定位依赖，构建到本工作树 `ports/th18/build/sdl/`；`run-sdl.cmd` 使用主项目的原版素材和本工作树独立用户目录，并通过 `prepare-fonts.ps1` 导入本机字体及字体平滑设置。使用控制器直接启动前也执行一次此脚本。字体放在忽略的 `toolchains/game18/fonts/`，不随源码分发。原生入口继续使用 `build.cmd`／`run.cmd`。

```powershell
.\ports\th18\portable\build-sdl.cmd
.\ports\th18\portable\run-sdl.cmd
```

`toolchains/re/control18-build.cmd` 构建 `ports/th18/build/control/control18.exe`，复用现有 TH18 帧边界 IPC，启动参数为 `EXE GAME_DIR USER_DIR`，均可使用绝对路径。游戏初始化到标题可输入状态后暂停，控制命令如下：

| 命令 | 行为 |
| --- | --- |
| `p` | 输出当前逻辑帧、菜单、关卡、输入和自机位置 |
| `n 40` | 推进 40 个逻辑帧，保留真实场景与加载流程 |
| `u 81` | 直接输入 TH18 动作位，十六进制；此例为射击与向右 |
| `pad 1008` | SDL 目标通过 SDL 虚拟手柄输入原 XInput 按钮位；此例为 A 与方向右，经过真实 SDL 设备采样及游戏按键映射 |
| `axis 7849 0` | SDL 虚拟手柄左摇杆 X/Y，范围 -32768～32767，Y 正值向下 |
| `image PATH.bmp` | 明确请求读回上一绘制帧的场景纹理，原地暂停；图片放本工作树 build 下并按需覆盖 |
| `sound` | 原地查询 SDL 实际混音／提交帧数、非零 PCM、音乐游标和块续写；音频按实际时钟继续运行，字段不参与逻辑帧对照 |
| `q` | 退出控制器拥有的游戏进程 |

输入保持至下一次 `u`／`pad`／`axis` 命令；`u` 切回动作位输入。默认不保存画面或状态。通道新增了按需画面读回、音频查询及虚拟手柄字段，游戏、`control18` 和旧 `compare18` 均须用本工作树源码重编译；控制器退出时返回游戏的实际退出码。

本机曾因 worktree 的 `ports/th18/build/` 继承 Low 完整性标签而使对照器在启动前返回 2；从桌面运行或在该目录重编译均不能消除标签。此工作树生成目录已修正为 Medium，原版对照可直接运行。其他工作树若出现同样提示，用 `icacls` 查看 EXE 和生成目录的完整性标签，同时确认启动终端的级别。

SDL 与原生目标均已构建。SDL 虚拟手柄已走通标题、选人、进入一面、移动射击、低速、Bomb、暂停恢复及退出；摇杆 X=7848 不触发、7849 触发。直接读回标题、关卡和暂停图像正常；实体键盘／手柄、全部显示模式和普通异步运行的画面仍需继续检查。

`platform/gfx_types.h` 定义本作实际使用的矩阵、视口和绘制状态；共用图形头文件已不包含 Windows／DirectX 头文件，原生后端负责类型转换。`gfx_common.cpp` 保留原相机、Fog／ZWRITE 缓存及初始化顺序；`gfx_sdl.cpp` 实现实际 OpenGL 纹理、固定功能着色器、混合、深度、场景复制和读回。ANM、背景、文字及菜单通过同一组图形函数提交。内嵌 THTX 的低分辨率上传按原段标记缩放已使用的矩形。text.anm 中两张 `@R` 取内部渲染尺寸，按原绘制任务交替作为颜色目标。扭曲网格直接采样前一张目标；即时暂停截图从第二张目标按 D3DX 点采样复制，延迟复制读最终画面。OpenGL 已实际进入一面并显示卡牌详情，固定输入的 5000 帧原版对照通过当前启用的状态字段，范围止于一面残机耗尽；同输入画面仍有像素差异，外部图片缩小的精确舍入、深度和雾的像素语义继续核对，不能视为完整画面验收。

独立数值库已覆盖 FSINCOS、乘法、乘加及 ANM 124／125 的原 CRT 三角函数，保留原控制字和写回边界。`numeric/crt_trig.cpp` 保留 binary64 相位表及运算顺序，大角度走独立 FSIN／FCOS 与 FPREM1，归约常量为原版的 2π×2^61。数值目标须启用严格浮点选项。

`numeric/d3dx_matrix.cpp` 和 `d3dx_camera.cpp` 负责矩阵乘法、三轴旋转、左手透视、相机朝向、向量归一化和两种屏幕投影。x86 使用本机 SSE 倒数和倒平方根近似指令，Wasm 复现本机 Intel 原 DLL 的近似初值。单点投影先做透视除法再映射视口，数组投影先把视口乘入矩阵。原 DLL 在超过 10 个点时按 4 个点一组改变加法顺序，一面背景的 16 点裁剪会走到这条路径。原生后端的 `platform/d3dx_native.cpp` 继续直接调用系统 DLL。

数值库可独立编译。在已激活 Emscripten 的终端，从工作树根目录执行以下命令。线程选项使 x87 控制字按线程保存。

```sh
emcmake cmake -S ports/th18/src/numeric -B ports/th18/build/wasm-numeric -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-pthread
cmake --build ports/th18/build/wasm-numeric --target th18_x87
```

`AppWorker` 与 ANM 递归锁已使用标准线程设施，加载线程入口保留原 CRT 控制字 `0x027f`；标题、关卡、结尾和帮助页仍按原时点交给主线程上传纹理。SDL 用户录像枚举保留原文件名匹配和 50 个用户槽，原始 `ReimuN.rpy` 已经由实际菜单载入播放。存档目录使用可移植目录创建，Windows 原版存档导入仍仅在 Windows 上执行。

SDL 的启动、事件、逐帧更新和退出在 `platform/sdl_app.cpp`，命令行及外部文件路径使用 UTF-8。标题加载线程和手柄插拔回调只请求刷新，主线程在下一次设备采样前更新句柄。标题签名的生命周期按原函数 464b80 交接：加载 title／title_v，等待 180 个签名显示帧或退出信号，主线程释放槽 1，再启用菜单任务 A8。原版 4867e0 在解析前发布资源槽，失败向调用者返回空并留下非空槽位；移植版将该空壳保留到槽位回收。

`presentation/sound.cpp` 共用原声音队列、分阶段请求、音量曲线、暂停／恢复与循环点；设备操作分别由 `platform/audio_native.cpp` 和 `audio_sdl.cpp` 实现。72 个实际 WAV 涵盖 8／16 位、单／双声道、22050／44100 Hz，SDL 以 44100 Hz 双声道浮点混音，音乐保留八个半秒缓冲块。流式与预载两条路径均已实际输出非零 PCM，观察到通知续写、暂停时音乐游标冻结及恢复后继续推进；后续继续核对整局场景和听感。

`platform/text_freetype.cpp` 按实际使用的字形缓存 FreeType 光栅结果，CP932 表由 `portable/gen_cp932.py` 生成；排版、描边、ARGB4444 后处理仍由 `presentation/text.cpp` 共用。字体高度按 Windows ascent/descent 换算，固定宽字体先舍入半角宽度，合成粗体横向增加一像素。MS Gothic 的小号点阵使用标称像素高度选取内嵌字形，字符推进仍按 GDI 的横向舍入。启用 ClearType 时采用 FreeType 的子像素 TrueType 解释器。本机未安装明朝／Meiryo，原 GDI 实际选中 MS Gothic。卡牌详情已显示且固定输入的 5000 帧状态对照通过；字缘抗锯齿仍与 GDI 不同，当前 gamma 混合不能视为 ClearType 的精确实现。

## 内容放在哪里

| 内容 | 位置与维护方式 |
| --- | --- |
| 游戏逻辑与平台实现 | 在本 worktree 的 `ports/th18/src/` 修改；共用游戏逻辑保留一份，按实际调用拆出需要迁移的平台代码 |
| 构建与启动入口 | `ports/th18/CMakeLists.txt`、`ports/th18/portable/`；现有 `portable/build.cmd` 仍构建 Windows 原生版，目录名不表示 SDL 移植已完成 |
| 移植文档 | 本文作为入口，记录实现决定、源码入口和当前待办；具体格式笔记在需要时再增加 |
| 构建产物与用户文件 | 本 worktree 自己的 `ports/th18/build/`，沿用 Git 忽略规则 |
| 工具、原版素材与字体 | worktree 不复制其他目录的未跟踪或忽略文件；使用时明确指定已有路径，按需设置本地依赖位置 |

## 实现顺序

1. **编译与数值边界。** 从现有 CMake 目标增加实际需要的可移植构建。处理 MSVC 调用约定、x87 运算和平台类型；先以 x86 桌面及 wasm32 为目标。当前代码有 32 位指针槽和按偏移访问的对象，原生 64 位需另行迁移这些布局。
2. **窗口、资源与输入。** 将 `platform/win32_app.cpp`、`platform/input.cpp` 和 `resources/dat.cpp` 中的系统调用接到可移植实现。保留 `core/input.cpp` 的按键语义、游戏任务调度顺序和资源解析逻辑。
3. **绘制与文字。** 迁移 `platform/gfx.*` 及 ANM、背景、商店等直接调用 D3D9 的位置；实现本作实际使用的混合、深度、雾、采样与离屏效果。替换 GDI 字形生成，保留文字排版与定位。
4. **音频、加载与存储。** 替换 DirectSound、Windows 工作线程及文件枚举；保留声音请求消费时点、循环点、暂停恢复、加载交接及原版存档／录像格式。
5. **Wasm 运行入口。** 复用完成的平台代码，处理浏览器帧调度、音频和文件持久化。随后在上游集成分支接入共用启动器。

迁移后的计算和调用顺序以原版为准；Windows 还原版作为实现对照。x87 的中间精度、三角函数和写回舍入需按对应原版函数处理，不能仅把汇编替换成普通浮点表达式。

## 开发与上游接入

- `codex/portable` 是移植开发分支。独立 worktree 使用各自的构建目录，移植改动通过 Git 合并进入 `main`。
- 每项改动完成源码核对与所需构建后单独提交，明确构建结果和用户实测状态。
- 上游集成时 fork Eagler Touhou，将 `ports/th18/` 按其目录和来源历史要求接入。远程推送及发布按用户指示进行。

## 参考实现

| 问题 | 已查阅的参考源码 |
| --- | --- |
| 桌面与 Web 共用应用、SDL 回调 | [TH12 Application.cpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th12/portable/sdl/Application.cpp)、[CMakeLists.txt](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th12/CMakeLists.txt) |
| GLES 状态、顶点提交与场景复制 | [TH10 Renderer.cpp](https://github.com/Ritosa2333/th10/blob/portable/portable/sdl/Renderer.cpp) |
| x87 数值兼容与普通浮点路径 | [TH10 ExactFloat.hpp](https://github.com/Ritosa2333/th10/blob/portable/portable/numeric/ExactFloat.hpp)、[ScalarMath.hpp](https://github.com/Ritosa2333/th10/blob/portable/portable/numeric/ScalarMath.hpp)；适用性按 TH18 运算语义确定 |
| CP932、FreeType 字形与排版 | [TH12 TextRaster.cpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th12/portable/sdl/TextRaster.cpp) |
| 按需字形和游戏独立的 ARGB4444 合成 | [共享 RuntimeFontRaster.hpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/common/include/eagler/text/RuntimeFontRaster.hpp)、[TH17 FontDevice.hpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th17/web/cpp/sdl/FontDevice.hpp)；该路径使用 SDL_ttf 灰度字形，不是 Windows ClearType 的逐像素实现 |
| 移除 DirectX 类型依赖 | [TH10 GraphicsState.hpp](https://github.com/Ritosa2333/th10/blob/portable/portable/sdl/GraphicsState.hpp)；采用游戏自有的状态／矩阵／顶点类型，TH18 保留现有直接函数调用，不引入其虚接口 |
| SDL 音频流、混音与音乐循环点 | [TH12 Audio.cpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th12/portable/sdl/Audio.cpp) |
| 文件操作与录像目录 | [TH17 FileStore.cpp](https://github.com/Ritosa2333/eagler-touhou/blob/main/ports/th17/web/cpp/sdl/FileStore.cpp) |

参考项目提供平台实现方法；本作机制和完成标准仍由原版及项目规则确定。
