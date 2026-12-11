# 智能课表

智能课表实验课项目。

## C++ 系统设计基线

已确定采用 C++17、Win32 + Direct2D、SQLite 和本地智能排课智能体，支持一个学期内多班级排课，并保留已有安排进行智能补排。

设计、数据库 SQL、模块接口和 UML 从 [设计文档入口](docs/README.md) 阅读。

已提供可构建的 C++ 开发基线，包含公共模型、模块接口、SQLite 11 表初始化与只读示例课表窗口。A/B 按 [接手指南](docs/team-onboarding.md) 开发真实业务；完整课程管理、冲突检查、数据库仓储和智能体尚未完成。

本机开发工具已准备在 E 盘；其他电脑先按 [环境说明](docs/cpp-environment.md) 准备工具。PowerShell 检查并一键构建（不改系统 PATH）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check_cpp_tools.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1
```

运行 `build/mingw-debug/SmartScheduleApp.exe`。发布基线和启动检查：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -Configuration Release -Package
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1
```

基线窗口显示明确标记的示例数据，仅创建空数据库结构，未把示例伪装成数据库查询结果。开发包位于 `dist/`，不是最终安装包。真实构建/运行证据见 [C++ 基线验证](docs/baseline-verification.md)，早期 SQL 草案检查见 [设计验证记录](docs/verification.md)。

## C语言版本

C语言版本位于以下目录：

- `include/schedule.h`：智能课表模块接口。
- `csrc/schedule.c`：课程管理功能实现。
- `csrc/main.c`：命令行Demo。
- `ctests/test_schedule.c`：C语言单元测试。

在PowerShell中运行：

```powershell
.\scripts\build_c_project.ps1
```
