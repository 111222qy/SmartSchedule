# SmartSchedule 设计基线 v1

日期：2026-12-11。依据：组长在本次讨论中接受的 Windows 桌面、分层面向对象、SQLite、本地智能体方案。

本目录保留设计契约及阶段记录。当前已合并 A/B 实现并接通后台智能补排、预览、事务确认与保存。最新运行证据与交付路径见 [集成验收记录](integration-verification.md)，早期基线记录按原阶段保留。旧 C 版继续保留为独立目标。

## 阅读顺序

1. [总体架构](architecture.md)：范围、领域对象、依赖与业务规则。
2. [智能体设计](agent-design.md)：输入、约束、搜索、评分、解释和执行。
3. [数据库设计](database-design.md)：ER、字段、事务、版本与删除规则。
4. [模块接口](interfaces.md)：A/B 对接使用的数据契约和服务职责。
5. [开发基线与分工](development-baseline.md)：桌面代码迁移、构建和验收顺序。
6. [设计验证记录](verification.md)：本次实际检查结果与未验证项。
7. [C++ 基线验证](baseline-verification.md)：开发环境、实际构建/运行结果与剩余工作。
8. [组员接手指南](team-onboarding.md)：A/B 现在可以如何开始。
9. [快照 JSON 契约](snapshot-format.md)：候选持久化的字段与枚举映射。

## 可执行与图形材料

- [初始化 SQL](sql/001_initial.sql)：可在空 SQLite 数据库上执行的第一版建表草案。
- [数据库草案验证脚本](../scripts/verify_design_schema.py)：独立使用 Python 标准库验证 SQL 关系和约束，不是 C++ 系统测试。
- UML 2.x 源文件：[用例图](uml/use-case.puml)、[核心类图](uml/class-diagram.puml)、[智能排课顺序图](uml/schedule-sequence.puml)。
- 可直接查看的矢量图：[用例图 SVG](uml/use-case.svg)、[核心类图 SVG](uml/class-diagram.svg)、[顺序图 SVG](uml/schedule-sequence.svg)。

## 已确定的产品边界

- 一个数据库管理一个学期，支持多个班级、教师和教室；同一时间可安排互不冲突的多个班级。
- 一条课程需求绑定一个教师和一个班级；同名课程可创建多条授课记录，以课程编号区分。
- 课程以固定连续节数为一次上课单元，每个生效周有相同的周课时需求；单双周按学期绝对周号计算。
- 智能排课只补排指定课程的剩余课时，保留全部已有安排；部分结果可预览，完整方案才可确认执行。
- 本地约束搜索不依赖云服务或大模型；输出可检查的选择依据、评分和失败信息。
- 交付 Windows 安装包，随包包含 SQLite、资源和智能体依赖。

暂不覆盖合班、多人协同编辑、登录权限、跨学期管理、任意按周变更同一课程的上课地点，以及自动挪动已有课程。需要这些功能时，由组长更新本基线及对应测试。
