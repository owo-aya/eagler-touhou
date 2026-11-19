# TH18 在线逐帧对照

## 当前状态

更新于 **2026-11-19**。录像保存、成绩存档、结局返回、卡牌生命周期、自机攻击回调以及练习与 Demo/回放控制均已完成源码与有限原函数核对，正式 Win32 构建通过。六项结果见[总交接 G41～G46](2026-10-29-未解决机制补充与修复交接.md)。本次未启动游戏，下表仍按实际复跑过的版本记录。

11月13日运行收尾时游戏为 `6610d05`、工具为 `90a4d67`，对照实例已关闭。下表各份均在所列构建从头逐帧比较；终点实读原Replay+218的0x2位和候菜单的ReplayEnd原因3，退出码均为0。G36修复后的真实GameOver返回标题已从头严格到25137步，24837双方next4，最终标题state1/substate2、退出0；当时自然档包含38，输入见本地 `compare18-menu-return-20261113.input`。灵梦N结束菜单的G37已修复并从头重跑：100013输入/帧号保留一致，100313双方标题所属录像列表state12/substate2，退出0。

| 指定原录像 | 实际运行的游戏构建 | 最后对照步 | 录像终点 |
| --- | --- | ---: | --- |
| ReimuN | 05f1533 | 100313 | 六面23033，随后回录像列表 |
| ReimuE | 43448ff | 72000 | 四面1994 |
| ReimuH | bedc8c1 | 109000 | 六面27444 |
| ReimuL | e57e74d、efd7874，各完整一遍 | 106638 | 六面26093 |
| SakuyaL | 05f1533 | 120000 | 六面27994 |
| SakuyaE | 93a374b | 118000 | 六面29687 |
| SakuyaN | dfda500 | 143000 | 六面41948 |
| SakuyaH | dfda500 | 90000 | 六面20348 |
| SanaeNormal-15228 | 0894e1c | 100000 | 六面24497 |
| SanaeLunatic-15289 | 4d3cad4 | 110000 | 六面25283 |
| MarisaNormal-13353 | 05f1533 | 160000 | 六面43037 |
| MarisaLunatic-15113 | 05f1533 | 120000 | 六面27463 |
| ReimuExtra-15138 | e08da21 | 52000 | Extra 47922 |
| MarisaEx（根目录） | 05f1533 | 57000 | Extra 54083 |
| MarisaExtra-13578 | 05f1533 | 130000 | Extra 115140，保留原版失步 |

`SakuyaEx.rpy`／`SakuyaExtra-13759.rpy`尚未通过：05f1533三次及4d3cad4一次复跑均在59351/七面59137报表现RNG差，原比候多一次擦弹。已定位59337起的边缘发弹错端，原ECL637调用者使用未初始化Z栈值改变交点选择；完整来源链与修复入口见G38，不以补充的13619代替此样本。工具`c4c625f`已构建运行三槽最后写入观察，确认堆地址与ANM释放锁调用的旧值来源；游戏实现尚未修复。11月13日新增六份E/H/L中，魔理沙L15113已完成上表范围，其余状态见后文，未完成者不列入完成表。

早苗L15289暴露的G39已关闭：05f1533在56532/四面17908的四个攻击判定多上移8像素，原蛇弹已锁定、候漏锁。`4d3cad4`恢复原敌机坐标±16的边界计算顺序，官方构建2/2通过；同一原样本随后从头严格至110000，实读六面25283的原ReplayEnd位与候reason3，退出0。

魔理沙H7939在`6610d05`／工具`90a4d67`的本轮运行未完成：最后打印的MATCH为71700/五面11507，此后未报告状态首差，但原版在tick71983的`455F09`读取空指针，退出C0000005，控制器退出1。该指令位于`455EC0`图形surface取得链，`App+82C→+124→+30`得到空对象；根因尚未确认。两个实例已关闭，按用户收尾停止指示未重跑，同一原样本继续保留在待办。

灵梦E使用原文件，保留原版蜈蚣卡失步后进入三、四面的过程。灵梦L的二面消弹点和背景实例见G27、P03，咲夜L实读的伤害、敌机HP与分数封顶见G28、G29。最后两项负值计分分支的有限原函数结果记录于G29；11月13日在 `05f1533` 完整复跑灵梦N与咲夜L，均到原录像实际终点，灵梦N另完成结束菜单返回录像列表。

补充样本 `ReimuEasy-9652.rpy` 已独立完成六面，严格0～106500无首差，退出码0。六面录像帧25265已置原Replay+218结束位2。各样本的对照范围均为33个基础字段、卡牌、自机攻击及启用的有限对象字段。既有Practice四段、小槌、咲夜四面满火力短输入的结果见总交接G22、G20、G24。N此前的94934步属于 `d0fe6d2`，本轮最新构建结果见上表。

051c431把标题worker加入原加载服务，覆盖旧501的Debugger冻结所有原线程、候只等主线程的不对称；保留真实ready/180门槛，首次MenuReady前不开启，不推进输入/ANM/fade、不新增phase/字段。`compare18-live-stage-entry.input`只保存原操作与种子；比较档进度影响商店抽选，旧用户live携带14、051轮为10、f3首差轮为12。767轮严格至43553但商品已变、旧操作未成交，仍在三面，不能当Card12旧点已复现。原函数及真实编译helper两输入、咲夜短实机的各自范围见主交接G24。

a5448d8把省等待加速限制在两边MenuReady/seed握手之后：原仍在创建设备时准备IMMEDIATE，对齐前保留472DD0的1/60逻辑期限；候compare_unpaced仅握手后省QPC等待。输入和资源泵不变。该项恢复启动边界，尚不宣称原score/WAV共享LZSS窗口及候startup AV已动态关闭。

`p`增加Clear VM、二面339/340帧死亡效果44/146/142/46/47、14525→14526追踪回调及15840→15841表现RNG的有限观察，不参加核心首差判等。父/root用同组编号表示，effect资源两边均为8，339/340为119/113个匹配VM；47另读+90插值块。Homing目标0x72（114）、attack索引36（0x24），读取回调当次三块Motion及标量插值。RNG只计该帧逻辑/绘制阶段与确定的直接调用者，原32位入口402740、独立16位入口4026D0；MSG活动从GUI `*[4CF2E0]+1B0`读取，不能读Session同偏移。控制器将自身两窗口错开。原版曾一次Ready前77CC0932/C0000005退出，下一次正常启动；失败不计为通过。

三面33921→33922的有限消激光观察由`453ad2a`提供：只记录目标Line10014每次调用的序号、存在性/字段，以及奖励产点的来源、kind、XY和caller；包括Bomb内联4212EC及普通449010/44907D。`p`输出首处不同调用/产点；只留内存当前/前帧，不增加整局严格字段或保存轨迹。

`81b1c23`增加三面13300～13482的有限Line观察，范围由BossCard3_at的实际ET转Line资源链确定。原4490D0与候创建处采有意义的出生参数，每个FrameEnd按label比较几何、时钟、cursor和实际消费的ET；指针只用于各端对象生命周期。当前/前帧及存活对象出生记录保留在内存，消亡后清理，不比复制但未消费的ET前缀。核心严格项先判定，再对该窗口首差暂停。控制器大聚合零赋值曾触发0xC00000FD，`2b8d130`已改成原缓冲区直接清零并构建运行。

`b6209e0`补本段实际ET800的i0（21）；type2只推进cursor，不比较填充参数。手动`p`没有额外`CURRENT`分隔标记，解析时按实际tick定位，不能把筛选结果为空当作没有差异。

从普通交互桌面运行。屏保桌面下曾出现 `CreateDevice=0x8876086c`；恢复 Default 输入桌面后双方均正常启动。使用 `build/native/compare18.exe`，旧 `toolchains/re/compare18.exe` 继承 Low 完整性标签，不能写现有比较用户目录。入口不修改 ACL、UAC 或完整性标签。曾一次在原版成绩载入 `463A30` 异常退出，后续未复现，原因仍未确定。

2026-11-06一次普通速度运行在tick13350后记录`ORIGINAL_DEVICE_REBUILD / 88760869`，原版自动暂停、候选多前进一帧；用户随后说明曾合盖再开盖。该运行在此前仍严格一致，设备事件后的不同步不作为G14修复结论，已结束并从头重跑。 11月11日用户再次确认合盖是主动操作，该记录只保留为当次运行背景。

加速模式已记录三次tick0的Intel `igd9trinity32.dll` C0000005，偏移C90B0E、CA60D3、CA8025；也有多次正常启动及完整有限步数运行。原因未确认。用户允许6cc9abe当轮原速作为例外，此后所有回放默认`--fast`，可针对首差/相关分支复跑。暂停期间曾合盖造成双窗白屏，取值后已关闭，未沿该显示设备状态继续判等。

9892b83在473B98同步原473B7E的`56AC70 &= ~80h`；该位参与调度及呈现参数，仍不能宣称驱动异常已解决。3895b53只在现有AV日志增加访问地址、寄存器和16个栈字，保持异常交系统处理，不重试或改OS/驱动。再次静态核对fast跳段只越过等待/节拍返回，初始化、A/B、固定期限、Present和错误路径保留。

d05ae33首次集成启动还发生候自身RVA1CE2F（upload_segment）的AV，事件时间早于同次原版CA8025异常。原因是新前景worker误请求fronttr.anm；原43A870/4B65B4为front.anm。9c2b2a6恢复原资源名，未加空段表兜底；随后出现的G19由43ec147处理。GUI的43B800仍按原请求fronttr.anm并复用已存在slot5，不能把两个调用者混改。

Extra `15138` 的两处首差已由G33/G35修复，同一原文件现已到实际终点。魔理沙 `13353` 的G31/G34激光/Bomb修复已在05f1533完整重跑到原实际终点；公共ECL栈及菜单改动后的灵梦N、咲夜L也已通过。其他Extra和更多难度按下方来源逐份推进，已完成范围以上表为准。Card12已完成Easy普通Record真实现金购买、携卡至四面、400P高低速及三向转向射击：严格0→41558/四面617、退出0，完整输入为本地 `compare18-card12-easy9652-rank12-run.input`，具体原/候攻击字段见G24。此前87A7 Normal两店无12的路线严格到31640，退出0，另存其实际输入，未替代指定录像。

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

`34613bd`增加可选`--fast`。候选已有无等待对照模式；工具仅在原进程内存跳过472B50/472DD0/472FD0的实际等待，并在473B98的CreateDevice/Reset参数汇合点设置即时Present。保留A/B、输入、绘制、1/60期限递增、RNG和全部比较，不改原版磁盘文件，不使用录像内快进。首次1800对照步约6秒并逐帧一致；这不是普通游戏性能测量。本轮使用：

```powershell
& 'ports/th18/build/native/compare18.exe' --fast --limit 115000 --compare-load 'ports/th18/portable/compare18-reimul.input'
```

入口首次把 `build/native` 现有的 `th18.cfg`、`scoreth18.dat`、`scoreth18bak.dat` 复制到其下独立的 `compare-original/`、`compare-candidate/`；已有比较用户文件保留。原版通过运行期改写用户路径缓冲区使用 `compare-original/`，候选通过 `--user-dir` 使用 `compare-candidate/`。两个目录是运行用户文件，按现有 build 忽略规则留在本地。需要换初始进度时，将同一份已选定的用户文件放入两个比较目录。录像也需分别放进两个目录的 `replay/`，文件名与菜单选择相同。

两个比较目录使用相同的 `th18.cfg`、`scoreth18.dat`、`scoreth18bak.dat`，窗口模式3、skip0、wait2、SE0。BGM mode0、flags1按原476E42走流式播放，flags bit0x10是预载开关。换样本时，将同一份指定源文件分别复制到两边的 `replay/th18_01.rpy`。工具产物为 `build/native/compare18.exe`。

本地 `reps/` 中 `ReimuE.rpy`、`ReimuN.rpy`、`ReimuH.rpy`、`ReimuL.rpy` 均为灵梦，N/H/L 是六关 All，E 只含前三关及第四关开头。用户指定站点的额外原版输入保存在 `reps/isndes/`，未纳入 Git；以下仅记录可重取来源，不表示已经运行通过：

| 文件 | 原版输入范围 | 来源 |
| --- | --- | --- |
| `ReimuEasy-9652.rpy` | 灵梦 Easy 六关 All，六段均无卡；v6/shot0/continues0 | [9652](https://www.isndes.com/jc/rpy/th18_ud02Vg.rpy) |
| `ReimuEasy-13222.rpy` | 灵梦 Easy 六关 All，含Mukade54，触发G25所述原版录像风险 | [13222](https://www.isndes.com/jc/rpy/th18_ud03RG.rpy) |
| `MarisaNormal-13353.rpy` | 魔理沙 Normal 六关 All | [13353](https://www.isndes.com/jc/rpy/th18_ud03TN.rpy) |
| `SakuyaNormal-13762.rpy` | 咲夜 Normal 六关 All | [13762](https://www.isndes.com/jc/rpy/th18_ud03Zy.rpy) |
| `SanaeNormal-15228.rpy` | 早苗 Normal 六关 All | [15228](https://www.isndes.com/jc/rpy/th18_ud03xc.rpy) |
| `ReimuExtra-15138.rpy` | 灵梦 Extra 通关 | [15138](https://www.isndes.com/jc/rpy/th18_ud03wA.rpy) |
| `MarisaExtra-13578.rpy` | 魔理沙 Extra 通关 | [13578](https://www.isndes.com/jc/rpy/th18_ud03X0.rpy) |
| `SakuyaExtra-13759.rpy` | 咲夜 Extra 通关 | [13759](https://www.isndes.com/jc/rpy/th18_ud03Zv.rpy) |
| `SanaeExtra-14365.rpy` | 早苗 Extra 通关 | [14365](https://www.isndes.com/jc/rpy/th18_ud03jh.rpy) |
| `SakuyaExtra-13619.rpy` | 咲夜 Extra，初卡55；补充无蜈蚣卡路径，未运行 | [13619](https://www.isndes.com/jc/rpy/th18_ud03Xf.rpy) |
| `SanaeExtra-13912.rpy` | 早苗 Extra，初卡56/56/56/55；补充无蜈蚣卡路径，未运行 | [13912](https://www.isndes.com/jc/rpy/th18_ud03cO.rpy) |
| `MarisaEasy-8875.rpy` | 魔理沙 Easy 六关 All，空卡组 | [8875](https://www.isndes.com/jc/rpy/th18_ud02J9.rpy) |
| `MarisaHard-7939.rpy` | 魔理沙 Hard 六关 All，空卡组 | [7939](https://www.isndes.com/jc/rpy/th18_ud0243.rpy) |
| `MarisaLunatic-15113.rpy` | 魔理沙 Lunatic 六关 All，空卡组 | [15113](https://www.isndes.com/jc/rpy/th18_ud03vl.rpy) |
| `SanaeEasy-8870.rpy` | 早苗 Easy 六关 All，空卡组 | [8870](https://www.isndes.com/jc/rpy/th18_ud02J4.rpy) |
| `SanaeHard-7345.rpy` | 早苗 Hard 六关 All，空卡组 | [7345](https://www.isndes.com/jc/rpy/th18_ud01uT.rpy) |
| `SanaeLunatic-15289.rpy` | 早苗 Lunatic 六关 All，空卡组 | [15289](https://www.isndes.com/jc/rpy/th18_ud03yb.rpy) |

根目录四份Extra也保留：`MarisaEx.rpy`为54463帧/seed24655/初卡55，`ReimuEx.rpy`为97327帧/seed27177/初卡42、26、34、55，均不同于上表对应样本，须分别运行。`SakuyaEx.rpy`与13759、`SanaeEx.rpy`与14365分别为相同文件内容，每组共一次运行并注明两个名称即可。新增六份E/H/L与上述根目录独立样本均未以头部All标记代替运行结论。

默认原版为 `toolchains/game18/th18.exe`，候选为 `ports/th18/build/native/th18.exe`。控制器可从任意工作目录调用；资源工作目录取原 EXE 所在目录。`compare.cmd` 将相对输入文件路径解释为项目根路径。

## 操作

双方先独立完成标题异步加载及入场动画，到标题 `state=1, substate=2` 可接受输入的时点暂停。该点为 tick 0；此时只初始化一次两个 RNG 的种子与计数器（默认 `0x1234`、计数 0），下一帧为 tick 1。初始化之前的加载帧不属于比较范围。

候选确认种子初始化后仍停在同一 Ready 边界，控制器保存双方初始化后的 tick 0 状态；第一帧出现差异时也有这一初始状态供比较。
该 Ready 状态立即参加比较；初始化差异报告为 tick 0，不推迟到第一工作帧。

每次放行，原版用调试器恢复，候选用事件恢复；各自执行相同物理输入。原版录像播放时，战斗输入由其录像系统读取；候选也走自身录像系统。控制器不会把原版得分、坐标、随机数结果或持卡状态逐帧写进候选。

关卡构造时，原版 `4432b0 → 4424e0` 工作线程先停在未持资源锁的入口，直到发布 Session 的主帧结束。下一帧主线程采样输入后，仅循环原有 `45357e–4535d4` 资源处理段，供 `486880` 等待的 ANM `+128` 进度归零。加载线程还在 `443166` 等待 BGM 请求队列 `56d204` 清空；队列非空时通过原栈调用原版 `476d20` 完成请求，再返回资源段。不重复物理输入、ANM 或游戏回调。无上传／声音请求时主线程挂起，让加载线程完成解压和成绩 I/O；有实际请求或加载线程退出才唤醒。工作线程的卡组观察点仍正常暂停并比较，线程退出后主线程继续本帧。这样与候选的同步构造对应，不依赖工作线程先获得 CPU；此处理不证明普通加载时输入、ANM和呈现调度已一致，候选同步阻塞的已确认差异见总交接H。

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

`--observe` 用于定性回放：仍按原字段严格比较，打印首个原始差异后继续；每 300 tick 及自机状态／残机变化时输出双方进度，恢复前观察点仍打印双方值。`exact=no` 和退出码 1 表示出现过原始字段差异，不自动判为游戏行为失步。默认不加该选项时仍在首差暂停。

手动同步入口为`ports/th18/portable/compare-live.cmd`：默认`--live --observe`、普通速度，聚焦左侧原版窗口游玩。原401C50采样后、404E90计算按下沿前读取action mask，同帧送给候选；沿用原版键盘/XInput/DirectInput及当前配置，A1重扫仍用该帧首次样本。帧内检查点不一致时只推进尚未到FrameEnd的一侧，双方完成本帧才采下一帧。启动前只把原版比较目录的cfg/主成绩/备成绩同步到候选比较目录。

默认保存到`ports/th18/build/native/compare18-live.input`，只记录种子、动作变化和第一处差异的单条注释；该文件在下次同入口启动时覆盖，可用`--compare-save`指定其他输入文件。发现差异继续运行；关任一游戏窗口、控制台q或Ctrl+C结束双方。复跑用`--fast --compare-load`，不加live；live与load并用时只读取种子，操作来自原版实时采样。用户已要求不使用computer-use或其他UI自动化，实际按键交用户操作。

```powershell
# 只运行 120 个一致帧；--batch 在首差退出，适合正常桌面环境的有界调用。
& ports/th18/build/native/compare18.exe --batch --limit 120

# 记录或复用最小输入文件；默认模式在首差保持暂停。
& ports/th18/portable/compare.cmd --compare-save ports/th18/build/native/compare18.input
& ports/th18/portable/compare.cmd --compare-load ports/th18/build/native/compare18.input
```

输入文件记录种子和物理动作变化；首差可附一条注释，不保存整局内部状态或预期轨迹：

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

最初固定场景文件为 `ports/th18/portable/compare18-reimu-normal.input`：灵梦、Normal、bank 0 的 Kozuchi（42），同上述三次单帧确认，tick 140 起按住射击，tick 577、1867 单帧 Bomb 救回决死，tick 800 起左右往返。该输入要求两份比较用户数据的 bank 0 为 `[42]`；后续 ReimuL 采用另一份录像与菜单输入，不能混用初始条件。真实购买及携带结果进入第二关仍需补齐。

本地 `reps/ReimuL.rpy` 为无卡灵梦／Lunatic／六关 All，机签 FCN_NN，共 101600 帧。源录像只读、不提交；已进行的回放使用两个比较目录的 `replay/th18_01.rpy` 副本。菜单输入保存在 `ports/th18/portable/compare18-reimul.input`，从标题六次上移选择 Replay，再选择第一槽、第一关：

```powershell
& ports/th18/build/native/compare18.exe --fast --batch --observe --limit 20000 --compare-load ports/th18/portable/compare18-reimul.input
```

早期 tick 90 的录像菜单时序差异已修复。此前首关商店结果恢复前双方实际均为金币 249／残机 2，录像记录为金币 169／残机 3；这说明回放会覆盖实际结果。比较购买与结算必须看恢复前观察点，不能据恢复后的相等关闭差异。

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
| `4432b0`，Session 构造线程入口 | Session worker入口门 | 在主线程资源处理段开放前暂停构造线程，避免两种线程启动顺序产生不同的加载帧数 |
| `45357e`／`4535d4` | 主线程加载资源服务段 | 工作线程仍运行时，只重复原有主线程资源处理段，保留一次输入及一次游戏逻辑推进 |

各 TH18 断点由确定的主线程或 Session 构造线程调用，恢复原指令后单步重装。若另一线程已经同时命中不同断点，只暂停并排队该线程，前一条单步结束后在仍未放行的调试事件内处理；区分调试事件所属线程和要执行断点指令的线程。启动环境设置 `_NO_DEBUG_HEAP=1`。未使用 TH20 地址。

目前比较33个具名状态字，定义在`toolchains/re/compare_fields.h`：原32项app/status、输入、两套RNG、玩家、标题、会话、录像及卡牌字段保持索引，末尾追加`laser.id_counter`。该项仅FrameEnd读取原管理器指针4CF3F4的+79C、候laser::manager->field79c；其他检查点为0，未创建/已销毁为0，创建后初值10000h。活动数归零不清累计编号，对象label可另行覆盖。

自机弹池按原版 `Player+20574`、1024 槽、步长 `9c` 整段读取，仅比较 flags 位 0 有效的槽，保留真实槽号。每槽比较 flags、XYZ、角度、判定宽高、前／当前寿命与浮点寿命、伤害／累计／上限、命中间隔、上次敌机 ID、冷却、命中组、攻击槽及 kind。仅对原版 `45f7c0` 追踪回调，关联攻击对象的已存目标 ID 和该目标在帧末的 XYZ／存在状态也参加比较，用于区分追踪弹自身运动与目标坐标的分歧；其他回调的 `+90` 不解释为目标 ID。目标坐标不是追踪回调入口参数的临时采样。打印首差槽的当前和上一帧；其他不同槽也显示，不保存整局状态。

标题等没有关卡会话的观察点，双方会话标志均记 0；候选采集器不调用只适用于已有会话的 `stage_session_flags()`。持卡对象按取得顺序另外比较 ID、value、flags、冷却整数与浮点原始位。未比较虚表、指针、ANM 句柄等进程本地标识。完整敌机、敌弹、激光、道具、完整 ANM 状态，以及商品列表／选择状态尚未接入，不能据此声称全游戏状态一致。

原版物理输入 `4ca210`，战斗输入 `4ca428`（pressed `4ca434`），RNG `4cf288/4cf280`，状态块 `4cccdc`，玩家指针 `4cf410`，标题指针 `4cf43c`，会话 `4cf2e4`，录像 `4cf418`，卡管理器 `4cf298`。录像帧读取管理器 `+20c`；卡链表从管理器 `+1c` 取节点，节点 `+0` 是卡对象、`+4` 是下一节点。XY、卡牌浮点计时器保留 IEEE 32 位模式，无浮点容差。

首差若为 `alignment.tick/phase`，先处理帧／观察点对应关系；其余字段先核实采集含义再判断游戏机制。首关异步加载、开场恢复前及商店结果恢复前观察点均已实际经过；真实购物路径的核对仍待完成。
