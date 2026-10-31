# TH18 在线逐帧对照

## 当前状态

控制器、候选逻辑帧及恢复前观察点已集成并构建。固定输入已连续匹配 tick 0–121（标题、Normal／灵梦选择、发布首关 Session），并让双方在 tick 122 到达 `before-stage-cards`。该点之后仍在定位差异；Boss、购买及进入第二关尚未跑通，构建成功不代表这些路径已完成。

从普通交互桌面运行。屏保桌面下曾出现 `CreateDevice=0x8876086c`；恢复 Default 输入桌面后双方均正常启动。使用 `build/native/compare18.exe`，旧 `toolchains/re/compare18.exe` 继承 Low 完整性标签，不能写现有比较用户目录。入口不修改 ACL、UAC 或完整性标签。

## 构建与启动

项目根执行：

```powershell
& toolchains/re/compare18-build.cmd
& ports/th18/portable/build.cmd
```

在普通 Windows 文件资源管理器双击 `ports/th18/portable/compare.cmd`，或在普通桌面 PowerShell 执行：

```powershell
& 'C:\Users\87804\Documents\playground\th18\ports\th18\portable\compare.cmd'
```

入口首次把 `build/native` 现有的 `th18.cfg`、`scoreth18.dat`、`scoreth18bak.dat` 复制到其下独立的 `compare-original/`、`compare-candidate/`；已有比较用户文件保留。原版通过运行期改写用户路径缓冲区使用 `compare-original/`，候选通过 `--user-dir` 使用 `compare-candidate/`。两个目录是运行用户文件，按现有 build 忽略规则留在本地。需要换初始进度时，将同一份已选定的用户文件放入两个比较目录。录像也需分别放进两个目录的 `replay/`，文件名与菜单选择相同。

本轮两个比较目录已用同一份原生用户数据初始化，比较配置选择窗口模式 3、关闭 BGM/SE，仅修改比较目录中的配置。不需要管理员权限。工具产物为 `build/native/compare18.exe`，构建和启动入口不修改权限。

默认原版为 `toolchains/game18/th18.exe`，候选为 `ports/th18/build/native/th18.exe`。控制器可从任意工作目录调用；资源工作目录取原 EXE 所在目录。`compare.cmd` 将相对输入文件路径解释为项目根路径。

## 操作

双方先独立完成标题异步加载及入场动画，到标题 `state=1, substate=2` 可接受输入的时点暂停。该点为 tick 0；此时只初始化一次两个 RNG 的种子与计数器（默认 `0x1234`、计数 0），下一帧为 tick 1。初始化之前的加载帧不属于比较范围。

候选确认种子初始化后仍停在同一 Ready 边界，控制器保存双方初始化后的 tick 0 状态；第一帧出现差异时也有这一初始状态供比较。
该 Ready 状态立即参加比较；初始化差异报告为 tick 0，不推迟到第一工作帧。

每次放行，原版用调试器恢复，候选用事件恢复；各自执行相同物理输入。原版录像播放时，战斗输入由其录像系统读取；候选也走自身录像系统。控制器不会把原版得分、坐标、随机数结果或持卡状态逐帧写进候选。

关卡构造时，原版 `4432b0 → 4424e0` 工作线程先停在未持资源锁的入口，直到发布 Session 的主帧结束。下一帧主线程采样输入后，仅循环原有 `45357e–4535d4` 资源处理段，供 `486880` 等待的 ANM `+128` 进度归零；不重复输入、声音、ANM 或游戏回调。工作线程的卡组观察点仍正常暂停并比较，线程退出后主线程继续本帧。这样与候选的同步构造对应，不丢弃加载中的游戏逻辑帧，也不依赖工作线程先获得 CPU。

| 命令 | 行为 |
|---|---|
| `s` | 推进到下一帧末；途中恢复前观察点仍比较 |
| `c` | 一致则继续，遇下一处差异暂停 |
| `n 120` | 最多再执行 120 个逻辑帧；遇差异提前暂停 |
| `u 1` / `u 0` | 从下一帧按住射击／松开；数值为十六进制动作位，直到下一次修改 |
| `p` | 打印当前双方状态及上一完整逻辑帧 |
| `q` / Ctrl+C | 结束本工具拥有的两个进程，释放 IPC |

方向位为上 `10`、下 `20`、左 `40`、右 `80`；射击 `1`、Bomb `2`、低速 `8`、菜单确认 `80000`、取消 `100`、主动卡 `400`、切卡 `800`。组合值直接相或。真实商店操作也通过这些物理输入完成。

默认首差打印 tick、关卡、录像帧、观察阶段、字段和双方十六进制／整数值，随后保持原版调试事件与候选事件等待，不自动放行。`s/c` 是用户明确要求在当前差异之后继续调查。当前与上一完整帧只在内存保留。

```powershell
# 只运行 120 个一致帧；--batch 在首差退出，适合正常桌面环境的有界调用。
& ports/th18/build/native/compare18.exe --batch --limit 120

# 记录或复用最小输入文件；默认模式在首差保持暂停。
& ports/th18/portable/compare.cmd --compare-save ports/th18/build/native/compare18.input
& ports/th18/portable/compare.cmd --compare-load ports/th18/build/native/compare18.input
```

输入文件只存种子和物理动作变化，不存内部状态或预期值：

动作按不晚于目标帧的最大 tick 生效；同 tick 最后一次修改优先。交互插入当前动作不会覆盖文件里更晚的定时动作。

在第 N 帧内部观察点暂停时，`u` 记录为第 N+1 帧；继续本帧仍保持已经采样的第 N 帧输入。终端的 `INPUT tick=...` 给出生效帧号。

```text
seed 1234
at 1 00000001
at 2 00000000
at 40 00000001
at 41 00000000
at 80 00000001
at 81 00000000
```

固定场景文件为 `ports/th18/portable/compare18-reimu-normal.input`：灵梦、Normal、bank 0 的 Kozuchi（42），同上述三次单帧确认，tick 140 起按住射击。两份比较成绩文件的 bank 0 均为 `[42]`。可用 `compare.cmd --compare-load ports/th18/portable/compare18-reimu-normal.input` 继续定位。当前本地 `build/native/replay/th18_01.rpy` 为灵梦／Normal／第一关、3880 帧，没有完整跨关录像；Boss、购买和第二关操作仍需沿固定场景补齐。

`--original EXE --candidate EXE --original-user-dir DIR --candidate-user-dir DIR` 可指定路径；`--compare-seed N` 可指定初始种子；`--help` 不启动游戏。

## 观察点与字段

原版 TH18 地址来自本地指定原 EXE 汇编及既有 Ghidra 结果，社区资料只作入口：

| 原版入口 | 候选入口 | 意义 |
|---|---|---|
| `404e90`，仅 `ECX=4ca210` | 平台调用 `input_update` 前 | 物理设备采样已写 held、prev；只替换 held，让原函数算 pressed/repeat |
| `4013ed`，且本次经过物理输入任务 | `thread_run_logic()` 返回后、绘制前 | A 队逻辑执行完毕；原版所有线程停在待处理调试事件 |
| `462d20` 函数入口 | `replay_prepare_stage_cards()` 入口 | 恢复卡牌数量值及选中卡之前 |
| `462ea0` 函数入口 | `replay_start_stage()` 入口 | 恢复关卡初始状态和玩家位置之前 |
| `4178d4`，商店与录像管理器均存在的分支 | `replay_shop_result()` 清零战斗输入后 | 商店结果保存／录像恢复之前；跳过 `417880` 的无商店或无录像管理器销毁调用 |
| `4543a0` 函数入口 | `--user-dir` | 仅在启动时把原版 `568c61` 用户目录改到独立目录；不改磁盘原 EXE |
| `4432b0`，Session 构造线程入口 | 同步 `stage_session_load()` | 在主线程资源处理段开放前暂停构造线程，避免两种线程启动顺序产生不同的加载帧数 |
| `45357e`／`4535d4` | 同步资源加载 | 工作线程仍运行时，只重复原有主线程资源处理段，保留一次输入及一次游戏逻辑推进 |

软件断点恢复原指令后单步重装；单步期间暂停其他线程，防止其他线程穿过临时移除的断点。启动环境设置 `_NO_DEBUG_HEAP=1`。未使用 TH20 地址。

目前比较 32 个具名状态字，定义在 `toolchains/re/compare_fields.h`：app 当前／请求状态；原版 status 的关卡、起始关卡、机体、shot、难度、十分之一分数、金币、火力、残机／碎片、Bomb／碎片；物理及战斗 held/pressed；两个 RNG 的 16 位状态和调用计数；玩家存在、XY 原始浮点位、自机状态；标题主／子状态；会话标志；录像全局逻辑计数；持卡数及选中卡 ID。

标题等没有关卡会话的观察点，双方会话标志均记 0；候选采集器不调用只适用于已有会话的 `stage_session_flags()`。持卡对象按取得顺序另外比较 ID、value、flags、冷却整数与浮点原始位。未比较虚表、指针、ANM 句柄等进程本地标识。敌人、子弹、激光、道具、完整 ANM 状态，以及商品列表／选择状态尚未接入，不能据此声称全游戏状态一致。

原版物理输入 `4ca210`，战斗输入 `4ca428`（pressed `4ca434`），RNG `4cf288/4cf280`，状态块 `4cccdc`，玩家指针 `4cf410`，标题指针 `4cf43c`，会话 `4cf2e4`，录像 `4cf418`，卡管理器 `4cf298`。录像帧读取管理器 `+20c`；卡链表从管理器 `+1c` 取节点，节点 `+0` 是卡对象、`+4` 是下一节点。XY、卡牌浮点计时器保留 IEEE 32 位模式，无浮点容差。

首差若为 `alignment.tick/phase`，先处理帧／观察点对应关系；其余字段仍需核实采集含义后再判断游戏机制。异步加载、录像恢复前各调用点尚缺动态确认，属于当前未完成工作。
