# 开发基线与协作计划 v1

状态更新（2026-12-11）：M1 公共基线已实际构建运行，工具放在 E 盘；用户现已授权将统一基线提交并推送到 main。第 1—4 节保留原计划与核查背景，最新交付与命令以 [基线验证](baseline-verification.md) 和 [接手指南](team-onboarding.md) 为准。

## 1. 当前事实（2026-12-11）

- 当前工作区 `S:\SmartSchedule`，本地 main 为 `47739d8`，远程 main 为 `4405ee4`，本地落后 6 个提交。
- 桌面基础 `origin/szm` 为 `6c21b7e`；远程 HEAD 当前指向 szm，不等于正式集成分支已选择 szm。
- 现有 C 测试和 Demo 在本次前一轮阅读中实际运行通过；它们不是 C++、SQLite 或智能体完成证据。
- 当前有未提交的 Agent.md、team-tasks/；本次新建设计文档应与它们一并保留。
- PATH 未检测到 cl/g++/gcc/cmake；vswhere 返回空列表，仅检测到 Visual Studio 安装器。Java 17 与 Python 3.11 可用于设计材料验证。

本次只落地设计材料，不自动切换分支、合并、提交、推送，不通知组员，不安装开发组件。

## 2. 建立统一 C++ 基线的方法

建议由组长批准并实施后续 Git 操作，按以下顺序集成：

1. 保留所有未提交材料，核对 origin/main 与本地差异。同步集成主线前先确认工作区处理方案。
2. 在集成主线上建立 `codex/architecture-baseline` 工作分支（建议名，尚未创建）。将本设计及统一领域/接口头文件加入基线。
3. 以 `origin/szm` 的 `app/`、背景资源为迁移来源，先比较再有选择地引入；避免把独立控制台模型、旧调度器或旧 README 直接覆盖进新结构。
4. 桌面入口改为窗口对象，原 CourseItem 转为视图数据；渲染保留，数据通过应用服务提供。原 Timetable::Load/Save 由 SQLite 仓储替代。
5. 建立统一 CMake，形成可构建启动的最小窗口、领域库、SQLite 初始化和测试目标。
6. 做基线构建与最小持久化验证，记录确定的基线提交。组长审核后，两位组员从同一提交开始功能分支。

原任务书的 `feature/ui-database`、`feature/schedule-agent` 是组员分支建议名，不受代理默认 codex/ 前缀约束；不会在本设计任务中创建。

## 3. 旧代码映射

| 旧文件/对象 | 保留/迁移方式 |
|---|---|
| `origin/szm:app/ui.cpp` 的网格和绘制 | 移至 TimetableView/Renderer，读取只读视图数据 |
| `app/main.cpp` 全局 AppState 与回调 | MainWindow 持有状态，窗口关联实例，bootstrap 创建依赖 |
| `CourseItem` | 拆为 Course、ScheduleEntry、WeekPattern 和界面显示项 |
| `Timetable::Load/Save` | 替换为 IScheduleRepository/SQLiteScheduleRepository |
| `WeekRule` 0/1/2/3 | 0、3 映射 Every 加范围；1→Odd，2→Even；先校验周次 |
| `scheduler.cpp` | 仅参考候选排序/容量匹配，不直接作为完整智能体 |
| `models.h` 资源裸指针 | 用稳定 ID、拥有数据的 Context 替代 |
| `build.bat`、Makefile | 仅构建旧控制台，正式构建统一为 CMake |
| 本地 `csrc/`、`ctests/`、`src/` | 保留为历史/练习，不纳入正式 C++ 业务目标 |

旧文件缺少班级、人数、教室类型、资源 ID 和完整课时需求，不能无提示自动导入。

## 4. 构建环境准备（待开发阶段实施）

需要 Visual Studio Build Tools 的 C++ 桌面开发工作负载：MSVC x64/x86 工具集、Windows SDK、C++ CMake 工具。正式打包阶段另需 NSIS；SQLite 采用固定版本源码和许可归档。安装前说明组件、安装路径与实际下载/磁盘占用，不能把估算当成安装器实测值。

已知用户偏好：必要真实环境可位于 C 盘，其他下载、缓存和工具优先 E 盘。组件安装方案在实施前说明；本次设计不触发安装。

正式基线形成后，目标命令如下，目前尚不能执行成功：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure
cmake --build build --config Release
cpack --config build/CPackConfig.cmake -C Release
```

生成器名称须按实际安装版本调整。业务数据写入 LocalAppData；安装包在干净 Windows 环境验证，不能仅在开发机启动后宣称一键部署通过。

## 5. 责任与交接

| 工作 | 责任人 | 交付/验收 |
|---|---|---|
| 领域模型、目录、接口和基线决策 | 组长 | 正式头文件、类图、可构建基线 |
| 领域校验与 ConflictChecker | A | 手动与智能体共享规则，B 独立核验 |
| SQLite、事务、revision、资料管理 | A | CRUD、重启持久化、回滚、版本与幂等集成测试 |
| 界面、班级选择、预览和确认接入 | A | 真实业务数据驱动窗口、冲突提示和完整流程 |
| 智能体搜索、评分与解释 | B | 正常/资源不足/预算耗尽/偏好场景 |
| 自动化、白盒、黑盒与系统测试材料 | B | 输入/预期/实际/结果、覆盖分析和缺陷记录 |
| 最终集成、安装包与交付材料审查 | 组长 | 从源码构建及干净机器安装演示 |

现有两份组员任务书继续保留角色和总体职责，具体接口以 docs/interfaces.md v1 为准。组员遇到边界变化先向组长提交实例、影响和建议，再更新设计。

## 6. 开发里程碑与验收门槛

| 阶段 | 完成条件 |
|---|---|
| M0 设计基线 | 本目录、SQL 和 UML 一致，组长已认可方向 |
| M1 可构建基线 | 已完成：C++17 窗口、domain 库、agent 接口目标、统一 CMake、SQLite 首次初始化；agent 实现由 B 在 M3 提供 |
| M2 手动排课 | 资料 CRUD、按班级周视图、周次/资源冲突、持久化、CSV |
| M3 智能补排 | 模拟 Context 搜索、评分、解释、独立正确性测试 |
| M4 业务闭环 | 真实 SQLite→生成→预览→确认→重开，包含过期和重复确认 |
| M5 最终交付 | 安装包、UML、真实测试证据和截图，支持报告/PPT/视频/贡献表 |

需求追踪：纯面向对象对应 M1/M2 类及调用；数据库对应 M2/M4；智能体闭环和决策正确性对应 M3/M4；一键部署对应 M5。用户自己撰写报告，代理提供真实设计与可复现证据，不生成虚构完成率或截图。
