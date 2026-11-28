# TH18 Replay Verifier

适配器在 TH18 已完成的逻辑帧读取两端的输入、RNG、自机、分数与资源数值、卡牌和自机弹。原版在商店结束时提前更新关号，轨迹按 `StageStart` 的录像恢复边界分段。每条 tick 对应一个实际推进的录像帧，保留逻辑帧号和录像帧号。跨关缺帧、路线不完整或尚未到达 ReplayEnd 会得到 `INCOMPLETE`。浏览器帧率和音频另由上游 Runtime 驱动检查。

`corpus.json` 的 quick 顺序来自标题菜单使用的 `demo1.rpy` 至 `demo4.rpy`。从本机日文版的 `th18.dat` 解出这四个文件。daily 使用魔理沙的 Lunatic 六关和 Extra 录像，来源链接在各自的条目中。两组均由原生 Replay 菜单选择实际录像。

15113 的六面与 13721 的七面在关底结束，实测结算前分数加关卡、残机与符卡奖励后与录像的通关分数一致。13578 单独保留原版蜈蚣卡在 Extra 商店后的失步，比较到原版实际打开 ReplayEnd 的时刻。

## 日常检查

在 Windows x86 的重建可执行文件和 `compare18.exe` 构建完成后运行。从 TH18 独立仓库可直接执行 `toolchains/re/compare18-build.cmd`。从 Eagler Touhou 检出时，下列 PowerShell 命令从主仓库根目录取出集成历史里配套的控制器源码并编译：

```powershell
git worktree add --detach ../th18-compare-src 340e0ad
& ../th18-compare-src/toolchains/re/compare18-build.cmd
$controller = (Resolve-Path ../th18-compare-src/ports/th18/build/native/compare18.exe).Path
```

以下命令从作品目录 `ports/th18` 执行。PowerShell 变量指定本机绝对路径，`$capture`、`$reference` 是验收工作区内的两个独立目录，`$work` 是本机运行用户文件目录。

```powershell
$player = @('--compare', $controller, '--candidate', $candidate, '--profile', $profile,
            '--work', $work, '--output', $capture, '--common', $eaglerCommon)
node tools/replay-verifier/suite.mjs quick @player --game-dir $gameDir --golden $reference --demos $demos
node tools/replay-verifier/suite.mjs daily @player --game-dir $gameDir --golden $reference --daily $isndes
```

无人值守时，给 `--profile` 指定已完成首次启动的 TH18 用户目录，并在该配置的分辨率窗口取消「Ask each startup time」。控制器按 `portable/compare18-reimul.input` 的菜单操作打开第一个录像槽，每次在 `--work` 下分配独立槽位。quick 和 daily 用当前构建的重建版对照已审查的原版参考轨迹，全部 compare 运行带 `--fast`。

## 原版参考维护

需要更新参考时，从保留 `th18.dat` 和 `thbgm.dat` 的日文版目录显式指定 `$retailExe`。`capture-original` 同步运行原版和重建版，使用原有的 60 Hz 对照选项。原版每次仅能运行一个实例。

```powershell
node tools/replay-verifier/suite.mjs capture-original @player --original $retailExe --demos $demos --daily $isndes
```

审查原版来源、逐关结束位置和两端实际轨迹后，用 `accept-original` 把原版轨迹交给上游的 `acceptFileSuite`。它要求整套比较通过，发布目录由调用者指定为新目录。上游工具生成内容身份和清单。

```powershell
node tools/replay-verifier/suite.mjs accept-original --common $eaglerCommon --output $capture --golden $newReference
```

单份复现使用 `capture.mjs`，以 `--replay` 与 `--input` 指定录像、菜单输入，以 `--expected` 指定已有 JSONL 或压缩参考文件。明确选择 `--original` 时同时输出 original 和 candidate 两份 JSONL。常规 compare 命令继续只在内存中比较。
