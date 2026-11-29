# 坦克世界国服输入法修复 · 1.0.9

坦克世界国服输入法修复让玩家在车库聊天、组队聊天、战斗聊天和联系人搜索中使用 Windows 中文输入法。当前版本 **1.0.9** 适配国服 **2.4.2.0（64 位）**。[下载与发布说明](https://github.com/itkzj/wot-native-ime/releases/tag/v1.0.9)

- **中文输入与选词**　游戏已支持的输入法沿用原版候选和选词方式。对于游戏未支持的中文输入法，模组在上述输入框显示候选。使用数字键或空格选词，再按回车发送聊天消息。
- **候选框定位**　修正界面缩放导致的原版候选框偏移。车库组队聊天的候选框显示在输入栏下方，连续输入时复用已有排版，减少重绘。
- **输入法兼容性**　改善豆包、讯飞、水杉、手心、搜狗五笔和冰凌五笔的候选显示与选词。搜狗五笔连续输入时，前四码自动上屏后，第五码会作为下一组的首码，立即显示对应候选。

## 在 Windows 上构建

准备与目标版本匹配的国服客户端、MSYS Bash 和支持 C++17 的 x64 MinGW-w64。构建脚本从仓库同级的 `tools/` 目录读取以下依赖。

```text
tools/
  python27/python.exe                              Python 2.7（64 位）
  python27/include/Python.h
  python27/libs/python27.lib
  jre/jdk-21.0.13+9-jre/bin/java.exe               Temurin 21
  flex/bin/compc                                   Apache Flex SDK
  flex/bin/mxmlc
  flex/frameworks/libs/player/32.0/playerglobal.swc  Flash Player 32 API
```

在仓库根目录打开 MSYS Bash，按本机路径替换下面的编译器和 `gui-part3.pkg`。脚本从同一客户端读取原版资源，编译原生模块和 Flash 资源，运行回归测试后将安装 ZIP 写入 `dist/`。

```bash
CXX='/c/mingw64/bin/g++.exe' bash build.sh 'D:/Games/World_of_Tanks_CN/res/packages/gui-part3.pkg'
```

## 安装与卸载

1. 退出游戏，从[发布页](https://github.com/itkzj/wot-native-ime/releases)下载与当前游戏版本匹配的安装 ZIP。保留该 ZIP，卸载时用它核对文件清单。
2. 从旧版升级时，先按旧安装包的清单移除旧版。若其他模组在相同路径安装了同名文件，覆盖前请在游戏目录外备份，并记下原路径。
3. 将完整 ZIP 解压到游戏根目录，让包内的 `mods` 和 `res_mods` 分别合并到游戏的同名目录。启动游戏，打开车库组队聊天框，切换中文输入法即可选词输入。

卸载时退出游戏，按安装 ZIP 内的相对路径逐个移除本模组的文件，保留目录和其他模组的文件。安装前备份的同名文件可放回原路径。

## 许可

项目源码及构建脚本采用 GNU 通用公共许可证第 3 版（GPL-3.0）。构建时从本机客户端读取原版 Flash 资源和组队聊天脚本，相关客户端资源的权利归各自权利人所有。[许可证正文](LICENSE)
