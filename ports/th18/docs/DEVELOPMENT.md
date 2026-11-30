# TH18 开发与验收

TH18 使用 `ports/th18` 的 `normal` 构建。Launcher 普通版编入可选的 thprac。百百世六符默认使用原版 XYZ 选边，激光消除写入的位置取决于原版使用光栅等待还是 QPC 调度。启用 thprac 的局使用 XY。回放优先采用录像内明确的规则。SDK、原版 DATA、字体和各端启动选项见[本作 README](../README.md)。

从仓库根目录检查当前源码和构建输入：

```sh
npm run ports:check -- --game=th18 --variant=normal
```

在 Launcher 中使用本次构建生成的 `ports/th18/build/web/normal/dist/`，按[本地联调指南](../../../launcher/docs/DEVELOPMENT.md)准备资源并开启单作会话。发布目录和 ZIP 使用[自托管工具](../../../launcher/docs/SELF_HOSTING.md)打包，按[适配表](../ADAPTATION.md)记录实际产物和运行结果。

在 `launcher/` 运行 `node scripts/build-launcher.mjs --force`，用同一次前端构建组装托管与导入站点。向 `package-server.mjs` 提供 `--feature-config=<配置路径>`，其 `games.th18.thprac` 设为 `true`。Launcher 依据前端产品目录显示练习开关，因此更新练习能力时需要同时更新前端与 Runtime。

原版逐帧对照使用 Win32 x86 和[本作 Replay Verifier](../tools/replay-verifier/README.md)。按样本记录固定刷新率、原版配置、逻辑帧和实际结束位置。
