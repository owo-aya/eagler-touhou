# 归属与许可范围

《东方虹龙洞 ～ Unconnected Marketeers.》及其原版程序、角色、图像、文字、音乐和其他游戏内容的权利属于上海爱丽丝幻乐团／ZUN 及各自权利人。本项目是独立的源码重建工程，并非原作官方发布。

仓库不分发原版 EXE、DAT 资源包或本地存档；运行所需资源由使用者自行提供。实测截图用于说明具体问题，其包含的原版画面仍属于原权利人。

本仓库尚未指定源码的开源许可证。公开仓库与本说明不构成对原版内容或第三方代码的重新许可。第三方工具与参考项目的来源见 [docs/toolchains.md](docs/toolchains.md)，各自许可适用范围保持不变。

移植版的 x87 软件运算使用 Bochs 的 FSINCOS 实现及所需 SoftFloat 子集。来源、适用文件与许可证文本见 [数值依赖说明](ports/th18/src/numeric/bochs/README.md)；这些文件保留原作者声明和各自许可。

SDL 图形目标使用 stb_image 解码图片，来源及许可见 [图片解码依赖说明](ports/th18/src/platform/stb/README.md)。

Web 字体目标使用 [FreeType](https://freetype.org/)，适用 [FreeType License](ports/th18/portable/licenses/FreeType.txt)。本软件的部分实现基于 FreeType 团队的工作；本地 Windows 字体由使用者提供，不包含在仓库中。

Web 版使用 Xiph.Org Foundation 的 libogg 与 libvorbis 解码本地音乐。两者的分发声明分别见 [libogg](ports/th18/portable/licenses/libogg.txt) 和 [libvorbis](ports/th18/portable/licenses/libvorbis.txt)。

TH18 练习模式的关段、符卡名称和 ECL 跳转配方来自 [touhouworldcup/thprac](https://github.com/touhouworldcup/thprac)。移植版在本局已读取的 ECL 数据中应用这些改动。原项目许可证随包提供，见 [thprac MIT 许可](ports/th18/portable/licenses/thprac.txt)。
