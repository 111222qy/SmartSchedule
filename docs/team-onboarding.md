# A/B 接手指南

当前进度：A 的 `feature/ui-database`（a89599a）与 B 的 `memberB`（4ea91de）已完成本地集成；PlanningService、后台线程和预览确认界面已接通。最新依据为 [集成验收记录](integration-verification.md)。下文保留最初分工与接手流程，不能将其中“尚未实现”的历史描述当成当前状态；后续协作从组长发布的新集成提交继续。

## 1. 现在是否可以开始

可以。总体设计、公共模型、错误/结果类型、仓储/智能体/冲突检查接口和可构建运行基线已经齐备。设计后续可以迭代，不必等每一页报告或每个算法细节都完成。

两人必须使用同一份基线。组长已授权将本次设计和可运行基线统一提交并发布到远程 `main`；两人从包含本指南的同一基线提交开始开发，不分别从旧 main 或 szm 开始扩写。离线交接也可使用 `dist/SmartSchedule-baseline-source.zip` 及其 SHA-256。

当前远程默认分支指向 szm，首次克隆必须明确选择 main：

```powershell
git clone --branch main git@github.com:111222qy/SmartSchedule.git
cd SmartSchedule
git rev-parse HEAD
```

两人先核对组长公布的基线提交号。A（szm）创建 `feature/ui-database`，B（lhy）创建 `feature/schedule-agent`；各自在自己的克隆中执行 `git switch -c 对应分支名`。已有克隆先确认工作区干净，再 fetch、切到 main 并 `git pull --ff-only origin main`；有本地改动时先保留，不强制覆盖。不要直接向 main 推送业务开发。

源码包内的 `BASELINE-MANIFEST.json` 列出所有文件 SHA-256；基线不含用户数据库、编译器、Git 历史和本机构建目录。

## 2. 首次构建

本机工具已准备；其他电脑先按 [环境说明](cpp-environment.md) 下载核对并解压工具，再在源码根部运行（PowerShell）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check_cpp_tools.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -Configuration Release -Package
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1
```

默认便携工具目录 `E:\SmartScheduleTools`，可用检查/构建脚本的 `-ToolsRoot` 改到其他有足够空间的路径。工具准备仅用于开发，不修改系统 PATH。源码已包含 SQLite，构建时不需要联网下载它。

MSVC 也有对应 CMake 分支，但本轮实际验证的是 GCC/MinGW；不能将其描述为已通过 MSVC 测试。完整环境和命令见 [基线验证记录](baseline-verification.md)。

## 3. A 从哪里开始

1. 先实现 `domain/conflict_checker.cpp`，补充 H01—H10 的真实规则测试；现有时间/周次值对象可直接复用。
2. 实现 `SQLiteScheduleRepository : IScheduleRepository`，复用 `DatabaseConnection` 初始化。按接口事务协议实现 CRUD、快照、revision、候选和幂等确认。
3. 实现 CatalogService/ScheduleService；强类型 Mutation 已在仓储头文件中冻结。
4. 将 MainWindow 的 BaselinePreviewService 替换为真实服务，增加资料管理、班级选择和手动排课。不要把示例 Context 当作数据库查询结果。
5. 复用 `app/preview` 绘制代码；只读视图适配与领域实体已分离，不能重新接回 timetable.txt。

`ConflictChecker` 和应用服务当前只有声明，故意没有“默认放行”的占位实现。未完成前不要在程序入口实例化它们，否则链接器会准确报告缺少实现。

## 4. B 从哪里开始

1. 基于 `IScheduleAgent` 实现 ScheduleAgent，并注入 `const IConflictChecker&`。
2. 先用 `BaselinePreviewService::exampleContext()` 或专用 fixture 构造输入；通过 `IConflictChecker` 测试替身验证搜索流程和异常传播，不依赖 A 的数据库进度。
3. 实现 CandidateGenerator、PlanEvaluator、有限回溯、预算/取消、结构化解释和未排原因。
4. A 完成真实 ConflictChecker 后替换测试替身，开展独立周次占用核验和小规模穷举对照，不能只凭共享校验器判断算法正确。
5. 与 A 集成 PlanningService 和预览/确认流程，补充版本过期、回滚、重复确认和 UI 取消测试。

共享类型在 `domain/planning.h`，不可自己另建同名但字段不同的 Course/PlanResult。数据库 JSON 形状见 [序列化契约](snapshot-format.md)。

## 5. 基线已完成与仍待完成

| 已完成公共基础 | A/B 后续业务工作 |
|---|---|
| C++17 私有字段模型、日期/时段/周次校验、快照 DTO | 完整跨实体冲突、课程/资源管理 |
| 公共接口、强类型错误、命令、取消标志 | 仓储 CRUD、原子确认、revision、幂等 |
| SQLite 3.51.1 静态库、11 表初始化、旧库保护 | 快照 JSON、候选与正式课表业务操作 |
| 对象化窗口、复用背景与周网格、只读示例 | 真实业务驱动的界面、编辑、导出、智能预览 |
| 基线自动测试和可运行 ZIP | 智能体正确性、系统测试、最终 Windows 安装包 |

接口变动应先附调用样例和受影响测试给组长，统一更新头文件与设计。用户本人撰写实验报告，组员提供实际代码、日志和截图，不将基线测试计为未实现业务的通过率。
