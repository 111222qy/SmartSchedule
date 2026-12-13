# 智能课表

智能课表实验课项目。

## C++ 桌面系统

### 一键运行（Windows x64）

双击 `SmartSchedule-0.2.0-setup.exe`，安装后从开始菜单打开 SmartSchedule。也可以完整解压 `SmartSchedule-0.2.0-win64.zip`，在含 `SmartScheduleApp.exe` 的目录打开 PowerShell 并运行：

```powershell
.\SmartScheduleApp.exe
```

在免安装版目录运行以下命令，可用单独的临时数据库查看示例并体验智能补排：

```powershell
& .\SmartScheduleApp.exe --seed-demo --database (Join-Path $env:TEMP ("SmartSchedule-demo-" + [guid]::NewGuid() + ".db"))
```

### 设计、构建与验证

已确定采用 C++17、Win32 + Direct2D、SQLite 和本地智能排课智能体，支持一个学期内多班级排课，并保留已有安排进行智能补排。

设计、数据库 SQL、模块接口和 UML 从 [设计文档入口](docs/README.md) 阅读。

已集成 A 的资料管理、手动排课、共享冲突检测与 SQLite 仓储，以及 B 的本地约束搜索、评分与决策解释。桌面端通过后台任务接通“生成候选→预览→确认→保存”，支持取消、过期检查、事务回滚和重复确认幂等。实际验证见 [集成验收记录](docs/integration-verification.md)。

搜索型智能体的 [NP-Hard 归约、性能实测与复现命令](docs/agent-complexity-and-benchmark.md) 单独记录。

本机开发工具已准备在 E 盘；其他电脑先按 [环境说明](docs/cpp-environment.md) 准备工具。PowerShell 检查并一键构建（不改系统 PATH）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check_cpp_tools.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1
```

运行 `build/mingw-debug/SmartScheduleApp.exe`。首次启动为空数据库，按“资料”菜单配置学期、教师、班级、教室和课程；在“排课→智能补排”中生成方案，检查新增安排、罚分和解释后确认。数据库保存于 `%LOCALAPPDATA%\SmartSchedule\schedule.db`，退出后保留。

发布构建、自动冒烟和安装包：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -Configuration Release -BuildDirectory build/integrated-release -Package
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1 -BuildDirectory build/integrated-release
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_installer.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_installer.ps1
```

交付文件在 `dist/`：`SmartSchedule-0.2.0-setup.exe` 为当前用户安装包（无需管理员权限），`SmartSchedule-0.2.0-win64.zip` 为免安装运行包。两者包含静态编译的 SQLite 和本地智能体，无需编译器或云服务。卸载保留用户数据库。源码包通过 `py -3 scripts/package_baseline.py` 重建，附逐文件 SHA-256。

自动冒烟仅使用新建临时数据库，并实际确认一份方案；直接使用 `--smoke-test` 必须同时提供 `--seed-demo --database <测试库> --result <结果文件>`。正常启动不自动导入示例数据。[早期基线验证](docs/baseline-verification.md)与[SQL 草案检查](docs/verification.md)保留作阶段记录。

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
