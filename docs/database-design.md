# 数据库设计 v1

## 1. 存储范围与初始化

一个 SQLite 文件代表一个学期。资源、课程和安排在该文件内共享，不增加多租户或跨学期字段。`semester_settings.id=1` 为唯一学期；首次启动向导创建学期设置与允许排课时段。建表脚本不自动写入演示课程或固定开学日期。

初始化脚本：[001_initial.sql](sql/001_initial.sql)，共 11 张业务表，采用 SQLite 3.37+ 的 STRICT 表，避免小数课时或浮点人数通过整数业务字段。每个数据库连接在事务外执行 `PRAGMA foreign_keys=ON`，设置 `busy_timeout=5000`；本地文件可启用 WAL。初始化和升级使用 `PRAGMA user_version`，版本 1 脚本仅对新库执行一次；现有库版本异常则中止，不能重新建库覆盖数据。

ID 均为 `INTEGER PRIMARY KEY`，由数据库分配；业务编号去除首尾空白后保存，唯一比较按规范化后的 UTF-8 精确匹配，第一版区分字母大小写。数据库内文本为 UTF-8，时间戳为 UTC ISO 8601；学期开学日期为本地日历日期，不含时区。

## 2. ER 关系

```mermaid
erDiagram
    semester_settings ||--o{ semester_time_slots : permits
    teachers ||--o{ courses : teaches
    student_groups ||--o{ courses : attends
    courses ||--o{ schedule_entries : arranged_as
    classrooms ||--o{ schedule_entries : hosts
    teachers ||--o{ teacher_unavailability : unavailable
    classrooms ||--o{ classroom_unavailability : unavailable
    schedule_plans ||--o{ schedule_plan_entries : proposes
```

候选明细中的 course_id/classroom_id 关联该方案 context_json 内的快照对象，故意不对当前课程/教室建立外键。这样历史方案不会阻止当前资料删除，也不会在资料重命名后改变历史解释。确认执行时必须重新查验当前 ID 与版本。

## 3. 字段字典

完整类型、CHECK、外键和索引以 SQL 为准；下面列出字段语义。

| 表 | 字段 | 说明 |
|---|---|---|
| semester_settings | id, start_date, total_weeks, periods_per_day, revision | 固定 id=1；开学周一、总周数 1—30、每日 1—14 节、业务状态版本 |
| semester_time_slots | semester_id, weekday, period | 允许排课集合；三个字段联合主键；星期 1—7 |
| teachers | id, code, name | 工号唯一，姓名可重复 |
| student_groups | id, code, name, student_count | 班级编号唯一，人数 1—10000 |
| classrooms | id, code, name, capacity, room_type | 教室编号唯一；容量 1—10000；general/lab/sports |
| courses | id, code, name, teacher_id, group_id | 授课任务编号唯一，教师/班级外键；同名授课可并存 |
| courses | weekly_periods, session_periods, required_room_type | 周课时 1—98，每次连续 1—14 节，必须整除；类型完全匹配 |
| courses | week_from, week_to, week_rule | 闭区间周次 1—30；every/odd/even |
| schedule_entries | id, course_id, classroom_id, weekday, start_period, duration | 正式安排；周次继承课程；结束节由 start + duration - 1 计算 |
| teacher_unavailability | id, teacher_id, weekday, start_period, duration, week_from, week_to, week_rule | 教师的不可用时间 |
| classroom_unavailability | id, classroom_id, weekday, start_period, duration, week_from, week_to, week_rule | 教室的不可用时间 |
| schedule_plans | id, base_revision, lifecycle, result_status, termination_reason | 方案 ID、来源状态版本、生命周期、生成结果及终止原因 |
| schedule_plans | algorithm_version, contract_version | 算法版本字符串和快照协议版本 1 |
| schedule_plans | context_json, request_json, result_json | 输入快照、请求/偏好/预算、解释/评分/未排原因/执行结果 |
| schedule_plans | penalty, nodes_visited, elapsed_ms, complete_search, optimality_proven | 整数惩罚、搜索统计和证明标志 |
| schedule_plans | created_at, applied_at, applied_revision | 创建时间；成功执行时间和版本；非 Applied 后两项为空 |
| schedule_plan_entries | plan_id, entry_index, course_id, classroom_id, weekday, start_period, duration | 仅新增安排；方案 ID + 从零开始的序号为联合主键 |

JSON 由 C++ 序列化组件生成和校验，基础 SQL 不依赖 SQLite JSON 扩展。context_json 必须包含完整的 ScheduleContext；request_json 包含目标课程列表、评分权重和预算；result_json 包含结构化解释、未排项目、验证摘要，以及成功执行后新增的正式记录 ID。快照以只读方式保存，不直接当作当前业务状态。

候选明细与 JSON 中的新增安排必须在同一事务中生成，并由仓储检查一致。恢复方案若发现 JSON 版本不支持、内容损坏或两处不一致，返回 StorageError，禁止执行。

## 4. 数据库约束与领域约束分工

数据库实际保证：主键、外键、唯一编号、非空、人数/容量/周次/时间的静态边界、连续节数整除、候选状态的基本字段一致性、正式安排完全相同键不重复。

数据库 CHECK 不跨表读取，故以下规则必须由领域层和仓储写事务保证：

- 真实日期合法且为周一、周次不超过学期总周数、奇偶范围非空。
- 节次不超过当前 periods_per_day，整个连续区间位于 semester_time_slots。
- duration 等于课程 session_periods，课程每个生效周课时不超额。
- 教师/班级/教室冲突、不可用时间、容量和类型要求。
- 业务修改后已有安排仍合法、revision 正确递增、生命周期只按允许方向迁移。
- 方案完整性、来源版本、原安排不变，以及仅向所选课程新增记录。

因此直接在数据库里 INSERT 成功不等于业务排课合法；正式界面只能通过应用服务写入。

## 5. 读取与写入事务

读取上下文使用一个短读事务，先读 revision，再读全部实体、不可用时间、允许时段和正式安排，保证来自同一快照。搜索使用内存快照，释放读事务后才开始。

所有影响排课输入的写操作，包括姓名/编号变更（影响解释和排序）、不可用时间、班级人数、配置与正式课表变更，均经仓储事务并使 revision 恰好加一。候选的创建、拒绝、标记过期不改变 revision。

确认方案的事务协议：

```text
BEGIN IMMEDIATE
  读取方案并检查生命周期
    已 Applied：读取原执行结果后结束，返回 AlreadyApplied，不增加 revision
    非 Draft 或非 Complete：结束，返回 NotExecutable
  读取最新 revision
    不等于 base_revision：将 Draft 标为 Stale，提交该状态，返回 StaleContext
  读取完整当前上下文，验证快照、目标范围、增量、硬约束和目标课程完整性
    不通过：ROLLBACK，返回 ValidationFailed
  插入全部新增 schedule_entries，获得正式记录 ID
  UPDATE semester_settings SET revision = revision + 1 WHERE id = 1
  写入 lifecycle=Applied、applied_at、applied_revision、result_json 中的执行结果
COMMIT
```

应用层通过 `commitPlan(planId, expectedBaseRevision, validator)` 提交领域验证器；仓储在持锁事务内调用该验证器，避免“事务外验证后直接写入”的竞争窗口。验证器只计算，不打开数据库、不更新 UI。即使新增记录为零，首次成功确认也作为一次业务执行增加版本并记录幂等结果。

普通 CRUD 使用同样的 expectedRevision 检查和事务内验证。若 BUSY、IO 错误或验证器异常，回滚并返回结构化错误，界面保留用户输入。成功只在 COMMIT 完成后报告。

## 6. 删除与历史规则

- 正式安排引用课程和教室，删除被引用对象受 RESTRICT 保护。
- 课程引用教师和班级，须先删除或修改课程关系才能删除教师/班级。
- 教师或教室成功删除时，其不可用时间 CASCADE 删除；同一业务事务只增加一次 revision。
- 候选明细随方案删除 CASCADE；第一版只允许清理 Rejected/Stale 的历史方案，不删除 Applied 的执行证据。
- 改动教师、班级人数、教室或课程可能令草稿过期；不必批量更新所有草稿，预览显示版本差异，确认时强制检查。

## 7. 初始化与恢复

应用首次运行检查库文件：不存在则事务建表并进入学期配置向导；存在则检查 user_version 和完整性，错误时报告并停止写入。向导取消允许保留尚未配置的空结构，任何正式业务服务返回 NotConfigured。

备份使用 SQLite backup API；不在 WAL 活跃时仅复制主 db 文件。升级前备份，失败回滚。正式版本尚未实现升级与恢复，不能在使用说明中宣称已具备。

M1 基线已用 `DatabaseConnection` 实现新库初始化、每连接开启外键、user_version 检查、quick_check、11 个表名检查及对未知版本/未版本化非空库的拒绝。它没有实现完整迁移、备份、列级 schema 比对或仓储 CRUD。

## 8. 数据库验证边界

`scripts/verify_design_schema.py` 使用临时文件数据库实际执行 SQL，验证外键、唯一约束、基本 CHECK、重开持久化和事务回滚。这只能证明建表草案可用。跨表规则、原子确认、重复确认及 revision 更新，仍须在 SQLiteScheduleRepository 实现后进行 C++ 集成测试。
