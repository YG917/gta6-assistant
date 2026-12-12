# GTA6 Assistant for Larp

用于 Windows x64 Larp 单机环境的独立助手。源码来自作者实际使用并修复的版本，菜单使用中文，`Insert` / `F4` 打开。

源码仓库：[YG917/gta6-assistant](https://github.com/YG917/gta6-assistant)。配套运行配置：[YG917/larp-enhanced](https://github.com/YG917/larp-enhanced)。本项目不是 Rockstar Games、Take-Two 或 LarpCity 的官方项目。

## 功能

- DirectX 12 骨骼绘制，同一游戏帧采集人物与相机；没有可用骨骼的对象不显示。
- 同伴、主角、队伍和伤害保护过滤；掩体判断、可见关节着色，以及统一的锁定圈和连线。
- NPC 移动预判和部位选择；车内人物筛选改进。
- 中文菜单中的单机角色、武器、通缉、属性和位置书签选项。

修复版曾由用户确认：颜色稳定、掩体锁定显示一致、近处/车内漏绘消失，行驶目标的命中有所改善。这不代表所有任务、武器和车辆均已测试，尤其不保证所有剧情同伴都使用同一种保护标记。

## 支持范围

仅针对已核对的 **游戏 1.0.2.1** 映像布局，原使用环境为 **LarpCity v1.3.1-rc.3-test1 / Windows / DirectX 12**。代码带有映像身份和部分指令校验，但不具备跨游戏版本自动适配能力。其他运行器或游戏版本没有验证。

通过 Larp 自带的 `mods` 加载。仓库不含游戏本体、存档、缓存、字体文件、原生游戏代码导出、注入器或反作弊绕过工具。

## 构建与安装

需要 Windows、Visual Studio 2022 或 Build Tools 的“使用 C++ 的桌面开发”工作负载，以及 Windows SDK。脚本自动使用 `vswhere`；也可在 x64 Native Tools 命令行中执行。

```bat
build_release.bat
test.bat
```

DLL 和调试符号输出到 `build\release\`，构建不会修改任何游戏目录。

也可以从 [Releases](https://github.com/YG917/gta6-assistant/releases) 下载已构建的 ZIP，解压到单独目录后运行其中的安装脚本；不要直接覆盖整个 Larp 目录。

退出要安装到的游戏后，在仓库目录执行（路径换成自己的 Larp 根目录）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\install.ps1 -LarpRoot "C:\Games\Larp"
```

`-CheckOnly` 只检查安装条件。可用 `-DllPath "完整 DLL 路径"` 明确选择产物；默认选择源码构建的 `build\release\GTA6Assistant.dll`，否则选择发布 ZIP 根目录的 DLL。安装器打印校验值，复制 DLL 与独立入口，备份需要改动的旧文件，保留 `user.ps1` 原内容并在末尾添加模式配置。然后：

- **普通启动**：使用原来的 Larp 入口，不加载 mods。
- **助手启动**：使用 Larp 根目录新增的 `GTA6助手.cmd`。
- **菜单**：`Insert` / `F4`；隐藏菜单不会关闭已经启用的功能。

安装器不会启动或关闭游戏，也不会改存档。已有第三方 mods 在助手模式下仍按 Larp 的规则加载；首次验证建议只保留本助手。

安装前会检查原配置语法及助手配置块是否完整；遇到损坏配置会停止，先保留现场供你修正。

## 数据与更新

书签 `assistant-bookmarks.tsv` 和界面布局 `assistant-imgui.ini` 跟随 `LARP_DATA_DIR`，未设置时位于 Larp 的 `data` 目录。诊断输出为 `logs\assistant-diagnostics.log`。中文字体从系统 Windows 字体目录读取，没有随仓库重新分发。

DLL 安装后常驻到游戏退出。`GTA6Assistant_Stop` 仅请求协作停止，**不支持强制热卸载或运行中替换 DLL**；更新时退出游戏后重新构建并安装。

停用时直接使用普通启动入口。需要完全移除时，退出游戏，再移除 `mods\GTA6Assistant.dll`、`GTA6助手.cmd`、`assistant-mode.ps1` 与 `user.ps1` 中的 `BEGIN/END GTA6 ASSISTANT` 配置块；保留自己的存档和其他配置。

## 许可与来源

**GPL-3.0-or-later**，并保留 WorldSmith 的作者署名条款。核心研究与方法来源包含 **worldsmith by worldsmithh**、ACDevkit/Kerosene；界面为 Dear ImGui。详见 [NOTICE.md](NOTICE.md)、[THIRD_PARTY.md](THIRD_PARTY.md) 和 [LICENSE](LICENSE)。

发布整理只调整构建、安装、存储路径和可见署名，未把剧情跳过工具混入本助手。构建与测试范围见 [docs/VALIDATION.md](docs/VALIDATION.md)。
