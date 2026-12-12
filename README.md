# GTA6 Assistant for Larp

Windows x64 Larp 单机助手，提供 DirectX 12 骨骼绘制、掩体判断、移动预判和中文菜单，通过 Larp 的 mods 加载。

## 功能

- 骨骼与相机同帧更新，自动隐藏无有效骨骼的对象。
- 过滤主角、同伴、队伍成员和受保护目标。
- 可见关节着色；锁定圈、连线与掩体状态同步。
- NPC 移动预判、部位选择和车内人物识别。
- 角色、武器、通缉、属性调整及位置书签。

## 安装与使用

环境：Windows x64、DirectX 12、游戏 **1.0.2.1**、LarpCity **v1.3.1-rc.3-test1**。

退出游戏，下载并解压 [Windows x64 安装包](https://github.com/YG917/gta6-assistant/releases/latest)，在解压目录执行：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\install.ps1 -LarpRoot 'E:\Games\Larp'
```

将路径替换为 Larp 安装目录。安装器备份原文件并保留已有配置。

| 操作 | 入口 |
| --- | --- |
| 启动助手 | Larp 目录中的 `GTA6助手.cmd` |
| 普通游戏 | 原 Larp 启动入口 |
| 打开／关闭菜单 | `Insert` 或 `F4` |

配套配置：[Larp 配置与启动增强包](https://github.com/YG917/larp-enhanced)。

## 构建

需要 Visual Studio 2022 或 Build Tools 的 C++ 桌面开发组件及 Windows SDK。脚本自动查找编译环境。

```bat
build_release.bat
test.bat
```

构建产物位于 `build\release\`。源码构建后使用相同的 `install.ps1` 安装；`-DllPath` 可指定 DLL，`-CheckOnly` 可检查安装条件。

## 数据与更新

书签 `assistant-bookmarks.tsv` 和布局 `assistant-imgui.ini` 位于 `LARP_DATA_DIR`，默认使用 Larp 的 `data` 目录。诊断日志位于 `logs\assistant-diagnostics.log`。

更新 DLL 需退出游戏后重新安装。普通启动关闭助手；隐藏菜单保留已启用功能。

接口与版本说明见 [COMPATIBILITY.md](docs/COMPATIBILITY.md)。

## 许可证

[GPL-3.0-or-later](LICENSE)，保留 WorldSmith 署名。感谢 **worldsmith by worldsmithh**、ACDevkit/Kerosene、Dear ImGui 与 NativeDB。完整来源及许可证见 [NOTICE.md](NOTICE.md) 和 [THIRD_PARTY.md](THIRD_PARTY.md)。
