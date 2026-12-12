# SmartSchedule 新会话工作交接

更新时间：2026-12-13

工作目录：`S:\SmartSchedule`

最新进展见第 14 节：A/B 已完成本地集成与自动化验收。第 6—13 节保留此前阶段记录，不要再次从零设计，也不要把历史“尚未实现”的描述当作当前状态。

## 1. 项目目标

本项目是《软件工程》课程大作业“智能课表”。最终作品必须是一个使用纯面向对象方法开发、使用持久化数据库、包含可运行智能体并能够一键部署的软件系统。

用户自己编写实验报告，代理主要负责提供真实代码、设计数据、测试结果和可复现材料。除非用户明确要求，不要擅自提交、合并或推送 Git，也不要覆盖已有修改。

## 2. 原始要求与模板

课程大作业纲要：

`S:\wechat\xwechat_files\wxid_6ehywptklxgf22_7fe6\temp\RWTemp\2026-12\60128626571f4e543e989a48d4449251\2026-2027-1《软件工程》课程大作业纲要.pdf`

敏捷报告模板目录：

`S:\wechat\xwechat_files\wxid_6ehywptklxgf22_7fe6\msg\file\2026-12\敏捷报告模板`

模板包含：

1. 用户故事文档。
2. 产品功能设计。
3. 数据库设计。
4. 接口设计。
5. 白盒黑盒测试文档。
6. 软件使用说明。

## 3. 大作业硬性要求

- 必须使用纯面向对象编程。
- 必须使用持久化数据库。
- 至少实现一个可运行智能体。
- 智能体必须形成“感知—决策—执行”闭环并深度接入课表业务。
- 必须包含 UML 2.x 用例图、类图和顺序图。
- 必须提供 Docker Compose 或安装包形式的一键部署，智能体依赖需要自包含。
- 报告共16章，其中包含“智能体设计专章”。
- 测试必须验证智能体决策正确性。
- 最终交付包含：Git源码及一键运行README、40页以内PDF报告、10至13页PPT、3分钟以内演示视频、可执行文件、团队贡献Excel。

评分重点：

- 需求与设计：25%。
- 数据库与UI：15%。
- 智能体：30%。
- 测试、部署和文档：20%。
- 答辩：10%。

## 4. 团队角色

团队共3人。

### 用户本人

- 组长。
- 唯一架构师。
- 配置管理员。
- 负责确定技术路线、项目结构、核心类、数据库关系、模块接口和最终集成方案。
- 负责审核分支和处理合并，不要求另外两位组员共同担任架构师。

### 组员A

- 开发负责人。
- 负责 C++ 桌面端、面向对象业务层、SQLite数据库和冲突检测接入。
- 任务书：`S:\SmartSchedule\team-tasks\szm-桌面端与数据库任务书.md`
- 建议分支：`feature/ui-database`。

### 组员B

- 测试经理、智能体模块负责人。
- 负责智能排课智能体、决策解释、智能体正确性验证、白盒黑盒测试和系统测试。
- 任务书：`S:\SmartSchedule\team-tasks\lhy-智能体与测试任务书.md`
- 建议分支：`feature/schedule-agent`。

## 5. 已确定技术方向

- 统一语言：C++17。
- 桌面界面：Win32 + Direct2D，复用 `origin/szm` 的现有界面成果。
- 数据库：SQLite，替换目前的 `timetable.txt` 文本存档。
- 现有 C 版只作为课程增删改查、排序、搜索和冲突检测逻辑参考，不作为最终架构。
- 正式系统需要划分为界面层、应用/业务层、领域模型层、数据访问层和智能体层。
- 智能体不能只是一个排序函数，必须读取业务状态、生成并验证方案、解释决策，并在用户确认后保存结果。

第一版功能范围：

1. 课程、教师和教室管理。
2. 周课表显示及周次切换。
3. 课程增删改查。
4. 教师、教室、课程和容量冲突检测。
5. SQLite数据持久化。
6. 智能排课。
7. 排课方案预览、解释、确认和保存。

## 6. 当前Git状态

检查时状态：

```text
本地分支：main
本地提交：47739d8
远程 origin/main：4405ee4
本地 main 落后 origin/main 6个提交
远程桌面版分支：origin/szm，提交 6c21b7e
远程个人练习分支：origin/261201，提交 1a75960
未提交内容：team-tasks/ 目录
```

`origin/main` 相比本地主要增加合并记录、`.gitignore`变化和 `1201A1608/1201A.cpp` 简单练习文件，没有补充大作业核心功能。

不要直接假设远程状态不变。新会话开始时先执行：

```powershell
git status --short --branch
git fetch --all --prune
git branch -a -vv
git log --oneline --decorate --all -15
```

未经用户确认，不要切换分支、合并、提交或推送。

## 7. 已有代码审计结果

### 本地 main / origin/main

已有 C 语言功能：

- 课程创建和参数校验。
- 添加课程。
- 时间冲突检测。
- 按星期查询并按节次排序。
- 按名称或教室搜索。
- 按课程名删除。
- C单元测试和命令行Demo。

测试命令：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build_c_project.ps1
```

最近一次实际运行结果：全部 C 测试通过，Demo运行正常。生成文件位于 `S:\SmartSchedule\cbuild`。

局限：C版是过程式实现，不符合最终“纯面向对象”要求；没有数据库、UI、智能体和部署。

### origin/szm

该分支有一套独立 C++ 桌面课表：

- Win32 + Direct2D 图形界面。
- 一周七天、每天14节的课表网格。
- 课程新增、编辑、删除。
- 周次切换、单双周和周次范围。
- CSV导出。
- 独立的贪心排课器。

已发现的问题：

- 桌面端使用 `timetable.txt`，不是数据库。
- 界面新增课程没有接入冲突检测。
- 贪心排课器与桌面课表是两套独立代码，尚未集成。
- 代码只有部分面向对象，仍存在大量结构体、全局状态和过程式函数。
- 没有智能体感知—决策—执行闭环或决策解释。
- 没有 C++、界面、数据库或智能体测试。
- `build.bat` 和 `Makefile` 只构建控制台程序，没有构建桌面程序。
- README提到桌面可执行文件，但仓库没有对应可执行文件或完整桌面构建命令。
- 没有 UML、接口文档、数据库设计、Docker/安装包或最终交付材料。

当前电脑没有在 PATH 中发现 `cl`、`g++`、`gcc` 或 `cmake`。开始 C++ 开发前需要准备 Visual Studio Build Tools 的“使用C++的桌面开发”组件。用户之前说明：必要的真实环境可以安装到C盘，其余内容优先放到E盘。安装软件前应向用户说明具体组件和空间用途。

## 8. 建议的目标架构

最终目录结构需要由架构师确认，可从以下方案开始：

```text
SmartSchedule/
├─ app/                  # Win32入口和界面
├─ domain/               # Course、Teacher、Classroom、ScheduleEntry
├─ application/          # 课程管理、排课用例和应用服务
├─ infrastructure/       # SQLite实现、配置和日志
├─ agent/                # 感知、决策、验证、解释和执行
├─ tests/                # 单元、集成、智能体决策和系统测试
├─ docs/                 # 架构、UML、数据库、接口和测试材料
├─ resources/            # 图片等资源
└─ CMakeLists.txt
```

建议核心类或等价设计：

- `Course`
- `Teacher`
- `Classroom`
- `TimeSlot`
- `ScheduleEntry`
- `ConflictChecker`
- `IScheduleRepository`
- `SQLiteScheduleRepository`
- `ScheduleAgent`
- `ScheduleContext`
- `PlanResult`
- `DecisionExplanation`

建议的模块契约，最终由用户作为架构师确定：

```cpp
ScheduleContext loadScheduleContext();
std::vector<ScheduleEntry> loadCurrentSchedule();
ConflictResult checkConflict(const ScheduleEntry& entry);
bool saveSchedulePlan(const std::vector<ScheduleEntry>& plan);

PlanResult generatePlan(const ScheduleContext& context,
                        const SchedulingPreferences& preferences);
ValidationResult validatePlan(const std::vector<ScheduleEntry>& plan);
DecisionExplanation explainDecision(const PlanResult& result);
```

## 9. 新会话下一步

当前不要立即让两位组员各自扩写代码。下一步应由组长兼架构师先完成架构基线：

1. 重新核对Git远程状态，但不自动合并。
2. 编写总体架构说明和统一项目目录。
3. 明确核心类、依赖方向和模块边界。
4. 完成数据库ER设计和建表草案。
5. 确定智能体输入、输出、硬约束、软目标和失败结果。
6. 绘制用例图、类图和“智能排课”顺序图。
7. 确定如何以 `origin/szm` 为C++界面基础建立统一开发基线。
8. 准备并验证 C++ 构建环境。
9. 架构方案经用户确认后，再通知组员A、B从统一基线创建功能分支。

建议首先创建但尚未创建的文件：

```text
docs/architecture.md
docs/database-design.md
docs/interfaces.md
docs/uml/use-case.puml
docs/uml/class-diagram.puml
docs/uml/schedule-sequence.puml
```

## 10. 工作原则

- 用户是唯一架构师，代理可以提出方案和指出风险，但重要架构决定要让用户看得懂并确认。
- 保留用户和组员已有改动，不做破坏性Git操作。
- 不要把简单贪心排序直接描述成符合要求的智能体。
- 每个报告结论必须有真实代码、测试、截图或日志作为依据。
- 开发完成后需要实际构建和运行，不能只检查源码。
- 新建或修改文件后说明具体路径，不自动提交，除非用户明确要求。

## 11. 2026-12-11 架构设计基线 v1

用户已明确回复“按照你的建议来，我认为可以，开始设计吧”，接受 Windows 单体桌面、五层面向对象、SQLite、本地规则智能体，以及以下产品边界：一个学期、多班级、一条课程绑定一位教师和一个班级、保留已有安排只补排、完整方案经用户确认后事务保存。该方向已经授权，不重复请求批准同一方案。

已创建的设计入口：`docs/README.md`。包含总体架构、数据库 ER/字段/事务、模块接口、智能体算法/状态/评分、开发基线、初始化 SQL、三张 UML 的 puml 与 SVG。

初始化 SQL 为 11 张 STRICT 表，要求 SQLite 3.37+。`scripts/verify_design_schema.py` 在 Python 3.11.1 / SQLite 3.39.4 上完成 14 项草案验证；结果位于 `docs/design-schema-results.txt`。UML 已用 PlantUML 1.2025.0 渲染并查看 PNG 检查。详情与限制见 `docs/verification.md`。

重要接口决策：课程周次由 WeekPattern 表达，安排继承课程周次；ConflictChecker 为手动/智能排课共享规则；所有业务变更递增全局 revision；候选与正式安排分离；确认时在写事务内重读和验证；重复确认幂等返回原结果。资料修改不能令已有安排非法。

当前仅完成设计，尚未创建正式 C++ 目录、头文件或应用实现，也未同步 main、整合 origin/szm、创建分支、提交或推送。原有 Agent.md 与 team-tasks/ 改动已保留；任务书补充了设计基线链接。

本次重新 fetch 后：本地 main 47739d8，origin/main 4405ee4（落后 6 个提交），origin/szm 6c21b7e，origin/HEAD 指向 szm。当前没有 VS C++ 工具链，vswhere 返回空列表，仅有 VS 安装器。PlantUML 验证工具缓存位于忽略目录 tmp/design-tools，不是最终程序依赖。

下一阶段按 `docs/development-baseline.md` 建立可构建 C++ 基线：先说明构建组件与磁盘用途，再准备环境、落实领域/接口头文件和 CMake、选择性迁移桌面代码。Git 操作仍遵守原授权边界；不要把开始设计的授权扩展为提交、合并、推送或给组员发送消息。

## 12. 2026-12-11 组长可运行基线

用户随后要求继续，并明确选择“完成组长的设计、环境、公共模型、接口与可运行基线，A/B 按任务书继续开发”。不要擅自接管两位组员的全部业务实现。

已在 E:\SmartScheduleTools 准备便携 GCC 16.2.0（w64devkit 2.12.0）和 CMake 4.5.1；工具和缓存实测约 1003.8 MiB。C 盘仅余约 1 GB 且无管理员权限，故未装 VS，未改系统 PATH。源码提供只读工具检查脚本和官方下载/散列说明，不提供自动下载执行安装器的脚本。

已创建 domain、agent 接口、application 接口/只读示例服务、infrastructure SQLite 初始化、app 对象窗口和视图适配；CMake 支持 C++17 与原 C 版。SQLite 3.51.1 原版源码已随仓库提供。完整冲突检查、仓储、应用服务与智能体仍留给 A/B，头文件没有“默认放行”的伪实现。

已用 Debug/Release 实际构建：9 项 C++ 基线检查与旧 C 回归均通过；真实桌面 exe 在仅系统 PATH 下成功初始化 schema、绘制背景和示例课表、执行内置周次/滚动检查。实际证据见 docs/baseline-verification.md。当前没有 node_repl Computer Use 工具，未声称人工操作和截图检查通过。

入口：docs/team-onboarding.md。A 实现 ConflictChecker、SQLiteScheduleRepository、Catalog/ScheduleService 和业务 UI；B 实现 IScheduleAgent，可注入 IConflictChecker 替身先开发，最终换真实规则并独立验算。公共头文件与 JSON 契约已提供，后续接口改动由组长统一。

构建：powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1；发布加 -Configuration Release -Package；桌面冒烟 scripts/test_desktop_baseline.ps1。开发运行包和源码包位于 dist（忽略目录），源码包通过 scripts/package_baseline.py 重建，包含逐文件散列。

没有改变分支、合并、提交或推送，也未通知组员。A/B 现在可以使用同一源码包开始；正式 Git 分支协作仍由组长先统一提交基线。不要把此开发 ZIP 说成最终安装包，不要把基线检查说成完整智能体/系统测试。

## 13. 2026-12-11 统一基线发布授权

用户明确要求“进行推送”，授权提交并推送本次设计与 C++ 基线到 origin/main，以及为正常推送而保留、同步远程 main 的已有更新。无需再次询问同一推送的权限，不使用强制推送。

本轮开始 fetch 后 origin/main 仍为 4405ee4，本地 main 47739d8 落后 6 个提交。远程差异主要为 .gitignore 的 IDE/助手目录忽略规则与个人练习文件，必须保留。正式发布使用包含本节的 Git 提交号作为共同基线；具体散列和推送成功与否以实际 Git 操作结果为准。

工作区任务书文件已由用户改名：A 对应 szm-桌面端与数据库任务书.md，B 对应 lhy-智能体与测试任务书.md，保留这些文件名。组员接手指南补充显式克隆 main 的方法，因为远程默认分支仍为 szm；本次不改变 GitHub 默认分支设置，也不替用户发送组员通知。

## 14. 2026-12-13 业务集成与验收

用户在 A/B 分支复核后要求开始下一步，授权保留历史合并两人实现、解决 CMake 冲突、补全 PlanningService 与后台生成/预览/确认/保存，并进行系统验收。工作在 `codex/integrate-scheduling` 完成，通过后快进本地 main。该授权不扩展为新的远程推送、变更默认分支或给组员发消息；此前“进行推送”针对初始基线，不据此自动推送本轮业务集成。

已集成 A：a89599a（feature/ui-database）；B：4ea91de（memberB）。此前复核的时长校验、准备阶段时间预算、null 时限反序列化和算法版本丢失问题均已修复。新实现位于 `application/planning_service.cpp`、`app/planning_task.*`、`app/ui/planning_dialog.*`；PlanPreview 附加 lifecycle/receipt 展示字段，不改变数据库 schema v1 或快照 JSON 契约。工作线程独立建连接，UI 80ms 轮询值结果；关闭取消生成并清理候选，已开始的确认事务仍完成。只有完整且未过期草稿可确认，确认在写事务内重读与复核，重复确认返回原 receipt。

实际 Debug/Release CTest 均 7/7（6 个 C++ 目标加旧 C 回归）；新增集成检查 11/11，原智能体测试 16/16。Debug/Release 真实 exe 自动冒烟均验证生成不写正式表、预览控件填充、确认新增、重载；已验证解压运行包与安装后的程序在系统 PATH 下完成同样流程。NSIS 在隔离目录实际安装、卸载，临时数据库散列保留。没有人工 UI 截图或干净机器验收，不把它们描述成已通过。

详情和证据入口：`docs/integration-verification.md`。交付：`dist/SmartSchedule-0.2.0-setup.exe`、`SmartSchedule-0.2.0-win64.zip`、`SmartSchedule-source.zip`（含 tools/dbdump.cpp，附 manifest/SHA-256）。源码包用 `py -3 scripts/package_baseline.py` 重建。构建目录 `build/integrated-debug`、`build/integrated-release`；安装打包 `scripts/package_installer.ps1`，安装检查 `scripts/test_installer.ps1`。README、运行说明、接口、架构及 UML 已同步。不要重新实现已完成模块，也不要生成虚构报告、PPT、演示视频或贡献数据。
