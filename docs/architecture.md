# 总体架构 v1

## 1. 目标与设计状态

本设计将现有 Win32 + Direct2D 课表重构为 C++17 面向对象桌面系统，以 SQLite 持久化，以本地约束智能体完成感知、决策、验证、预览与用户确认后的执行。2026-12-11 组长已接受该方向；本文件细化实现契约。

当前已完成组长基线：公共模型与接口、SQLite 初始化、CMake 和只读示例窗口。完整应用服务、冲突检查、仓储和智能体仍为 A/B 的目标行为；实现边界与真实证据见 [基线验证](baseline-verification.md)。

## 2. 产品范围与用户操作

唯一业务角色为“排课用户”（教师或排课人员），不引入账号权限系统。支持教师、班级、教室、课程管理；按班级查看周课表和切换周次；手动安排与调整课程；CSV 导出；设置偏好并智能补排；查看解释、取消或确认候选方案。

数据库代表一个学期，设置总周数 1—30、每天 1—14 节、每周 7 天及允许排课的节次集合。界面第一版沿用七天、十四节网格，不可排时段仍可显示但不能保存安排。开学日期必须为该学期第 1 周的周一，当前周按本地日历日期差推算，并限制在学期范围内。

一条 `Course` 代表一次授课任务，绑定一位教师、一个行政班级；课程编号唯一，名称可以重复。人数取自该班级，班级人数变动也属于影响排课的业务修改。合班和选课个人冲突不在第一版内。

## 3. 分层与依赖

| 层/目录 | 职责 | 允许依赖 |
|---|---|---|
| `domain/` | 领域对象、值对象、冲突与完整性规则 | C++ 标准库 |
| `application/` | 用例编排、仓储接口、确认执行、任务生命周期 | domain、agent 的公开接口 |
| `agent/` | 输入分析、搜索、评分、解释 | domain、标准库 |
| `infrastructure/` | SQLite、配置、日志与仓储实现 | application 中的仓储接口、domain、SQLite |
| `app/` | Win32 窗口、Direct2D 绘制、输入、预览 | application、用于显示的 domain 类型 |

`app/bootstrap.cpp` 是组合入口，可依赖具体 SQLite 和智能体实现以创建对象。其他界面文件不持有数据库连接；agent 不依赖 application 或 SQLite。应用层持有仓储与智能体接口引用，基础设施实现仓储接口，以避免循环依赖。

```mermaid
flowchart TD
    UI[app 界面] --> APP[application 用例与仓储接口]
    APP --> AGENT[agent 智能体接口与实现]
    APP --> DOMAIN[domain 领域规则]
    AGENT --> DOMAIN
    INFRA[infrastructure SQLite 仓储] --> APP
    INFRA --> DOMAIN
    BOOT[bootstrap 组合入口] --> UI
    BOOT --> INFRA
    BOOT --> AGENT
```

核心业务字段私有，构造和修改经过校验；值对象通过只读访问器提供数据。没有业务行为的传输结果可用结构化记录，禁止用全局容器组织主要业务。Win32 回调通过窗口关联指针转发给 `MainWindow` 实例；SQLite 官方 C 库及系统回调封装在适配层。

## 4. 核心对象与不变量

| 对象 | 关键内容/职责 |
|---|---|
| `SemesterSettings` | 周一开学日期、总周数、每日节数、允许排课的 `(weekday, period)` 集合 |
| `Teacher` | ID、工号、姓名、不可用时间集合 |
| `StudentGroup` | ID、班级编号、名称、人数 |
| `Classroom` | ID、编号、名称、容量、类型、不可用时间集合 |
| `Course` | ID、课程编号、名称、教师 ID、班级 ID、周课时、连续节数、所需教室类型、WeekPattern |
| `WeekPattern` | 起止周、Every/Odd/Even；展开为实际生效周集合 |
| `TimeSlot` | 星期、起始节、连续节数；结束节为 `start + duration - 1` |
| `ScheduleEntry` | ID、课程 ID、教室 ID、TimeSlot；周次从所属 Course 获取 |
| `ConflictChecker` | 统一返回输入错误、冲突、容量/类型/可用性和课时完整性问题 |
| `ScheduleContext` | 一致性快照：所有实体、已有安排、学期配置、全局 revision |
| `SchedulePlan` | 上下文快照、目标课程、仅新增的安排、结果状态、预算、评分与解释 |

ID 为数据库生成的正 64 位整数；候选安排没有正式记录 ID，以方案内序号标识。没有跨模块传递裸资源指针。所有文本以 UTF-8 保存，Win32 边界转换 UTF-16。

仅首次配置向导之前，ScheduleContext 可缺少 SemesterSettings，并以 revision=0 表示未配置状态；此时禁止其他业务和排课，返回 NotConfigured。配置命令在事务内创建设置和可排时段并形成第一个正式版本。

课程 `weeklyPeriods` 为 1—98，`sessionPeriods` 为 1—14，前者必须能被后者整除。每条安排的连续节数必须等于课程的 sessionPeriods；第一版同一课程的所有安排继承同一 WeekPattern。不存在“同一条课程某周换时段”的特殊覆盖规则。

同一课程的已有安排计入其每个生效周的课时。比如每周 4 节、每次 2 节，已有一条 2 节安排，补排只新增一条 2 节安排。教师与教室的不可用时间可有独立的 WeekPattern。Every 加起止周即可表达指定连续周范围，旧版 WEEK_RANGE 无需单独的领域枚举。

## 5. 统一硬约束

| 编号 | 规则 |
|---|---|
| H01 | ID 引用存在，日期、人数、容量、周次、星期和节次合法；课程至少有一个生效周 |
| H02 | 整个连续区间都在学期允许排课集合内，且不跨日、不越界 |
| H03 | 生效周相交且节次相交时，同一教师不得重叠 |
| H04 | 相同条件下，同一班级不得重叠 |
| H05 | 相同条件下，同一教室不得重叠 |
| H06 | 相同条件下，同一课程不得重叠 |
| H07 | 教室容量不小于班级人数，教室类型与课程要求完全一致 |
| H08 | 安排不与教师、教室不可用时间重叠 |
| H09 | 现有安排加新增安排不得超过目标周课时；执行完整方案时所选课程须恰好排满 |
| H10 | 智能补排不得删除、移动或修改已有安排 |

时间重叠条件：星期相同、`max(start1,start2) <= min(end1,end2)`、两个 WeekPattern 展开的周集合交集非空。Odd/Even 使用学期周号，不使用“从起始周数起的奇偶”。编辑记录时只排除被编辑记录自身 ID。

手动排课允许暂时少排，以支持逐条编辑，但不能超排或违反其余硬约束。修改课程、教师、教室、班级或学期设置后，必须验证受影响的现有安排；产生违规则整次修改回滚，返回关联记录。删除被正式课表引用的课程或资源时返回依赖错误，由用户先删除相关安排。

## 6. 应用服务与执行边界

- `CatalogService`：教师、班级、教室、课程、不可用时间和学期设置的管理。
- `ScheduleService`：手动安排增删改、查询和 CSV 导出。
- `PlanningService`：读取一致性快照、同步生成并复核候选、确认执行；`PlanningTask` 负责后台线程和取消。
- `IScheduleRepository`：快照、事务化业务写入、候选存储与确认执行的数据边界。

公共头文件补充 `IConflictChecker` 作为可替换的领域校验接口，生产 `ConflictChecker` 实现它。应用服务与智能体通过该接口依赖规则；B 可在模块测试中注入替身，后续必须换成 A 的真实实现验证。

任何影响可行性或评分的业务写入，均在同一事务中使 `semester_settings.revision` 加一。候选创建、查看、拒绝不改变 revision。确认执行在 `BEGIN IMMEDIATE` 中比较版本、重载并验证完整课表、插入新增安排、更新方案状态和 revision，最后提交。任何一步失败全部回滚。

已执行方案再次确认返回 `AlreadyApplied` 和原结果，不重复插入。版本不一致返回 `StaleContext`，用户重新生成。草稿引用资源的内容以快照保存，删除资源不会破坏历史解释。

## 7. 桌面交互与并发

主窗口增加班级选择、教师/班级/教室/课程管理入口和“智能排课”入口。预览明确区分已有安排与新增安排，显示未排课程、状态、评分分项及解释。只有 Complete 且验证通过的草稿显示可用的确认按钮；取消或关闭不修改正式课表。

长时排课工作由 `PlanningTask` 的单一工作线程处理，线程内创建独立数据库连接；读取快照释放事务后运行纯内存搜索，不在搜索期间持有写锁，不跨线程共享连接。UI 每 80ms 轮询互斥保护的进度/结果，结果带递增 taskId，一次只允许一个待处理任务；不向 HWND 投递裸指针。关闭预览先取消生成并等待任务结束，再释放窗口；已开始的确认完成原子事务，未确认候选转为 Rejected。若数据库故障使清理失败，候选仍不会自动执行。资料/手动编辑沿用 UI 会话的短事务。预览为模态窗口，同一窗口内不能同时修改资料；其他实例修改仍由全局 revision 检测。

## 8. 部署与数据位置

目标为 Windows 10/11 x64、C++17、Win32/Direct2D/DirectWrite/WIC。采用 CMake，SQLite 源码固定版本随源码归档，初始化 SQL 编入程序。CPack 生成免安装 ZIP，`scripts/package_installer.ps1` 使用 NSIS 生成当前用户安装包，包含背景、许可和静态编译的 SQLite/智能体/运行库；终端用户无需编译器、Python、Java、API Key 或联网服务。安装目录默认 `%LOCALAPPDATA%\Programs\SmartSchedule`，卸载保留用户数据库。

安装文件与用户数据分开：数据库置于 `%LOCALAPPDATA%/SmartSchedule/schedule.db`，由 Windows 已知文件夹 API 解析；不写入 Program Files。启动失败报告路径和错误，不以重新生成示例数据覆盖旧库。示例数据由用户显式选择导入；首次启动空库可进入管理页面。

旧 timetable.txt 迁移需要用户补充班级、人数、资源编号及课程课时，先预览验证后事务导入；初版可以先保留旧文件并手动录入，不自动推断缺失业务数据。

## 9. 目录与构建目标

```text
app/                         # Windows 界面和 bootstrap
domain/                      # 领域对象、值对象、ConflictChecker
application/ports/           # IScheduleRepository
application/                 # Catalog/Schedule/PlanningService
agent/                       # IScheduleAgent、搜索、评分、解释
infrastructure/sqlite/       # SQLite 仓储及迁移
third_party/sqlite/          # 固定版本源码与许可
resources/                   # 复用背景等资源
tests/domain/ tests/agent/ tests/integration/
docs/sql/ docs/uml/           # 设计基线
scripts/                     # 构建与验证入口
```

预期 CMake 目标：`ss_domain`、`ss_agent`、`ss_application`、`ss_sqlite`、`SmartScheduleApp` 和各类测试。domain 与 agent 可脱离 Win32 运行。当前 C 版构建入口在迁移期间保留，不把它的测试结果计为 C++ 系统测试结果。
