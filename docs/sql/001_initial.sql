-- SmartSchedule schema v1. Apply once to a new database.
-- Each SQLite connection MUST enable foreign_keys before any transaction.
PRAGMA foreign_keys = ON;

BEGIN IMMEDIATE;

CREATE TABLE semester_settings (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    start_date TEXT NOT NULL CHECK (length(start_date) = 10),
    total_weeks INTEGER NOT NULL CHECK (total_weeks BETWEEN 1 AND 30),
    periods_per_day INTEGER NOT NULL CHECK (periods_per_day BETWEEN 1 AND 14),
    revision INTEGER NOT NULL DEFAULT 0 CHECK (revision >= 0)
) STRICT;

CREATE TABLE semester_time_slots (
    semester_id INTEGER NOT NULL DEFAULT 1 CHECK (semester_id = 1),
    weekday INTEGER NOT NULL CHECK (weekday BETWEEN 1 AND 7),
    period INTEGER NOT NULL CHECK (period BETWEEN 1 AND 14),
    PRIMARY KEY (semester_id, weekday, period),
    FOREIGN KEY (semester_id) REFERENCES semester_settings(id) ON DELETE RESTRICT
) STRICT;

CREATE TABLE teachers (
    id INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE CHECK (length(trim(code)) > 0),
    name TEXT NOT NULL CHECK (length(trim(name)) > 0)
) STRICT;

CREATE TABLE student_groups (
    id INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE CHECK (length(trim(code)) > 0),
    name TEXT NOT NULL CHECK (length(trim(name)) > 0),
    student_count INTEGER NOT NULL CHECK (student_count BETWEEN 1 AND 10000)
) STRICT;

CREATE TABLE classrooms (
    id INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE CHECK (length(trim(code)) > 0),
    name TEXT NOT NULL CHECK (length(trim(name)) > 0),
    capacity INTEGER NOT NULL CHECK (capacity BETWEEN 1 AND 10000),
    room_type TEXT NOT NULL CHECK (room_type IN ('general', 'lab', 'sports'))
) STRICT;

CREATE TABLE courses (
    id INTEGER PRIMARY KEY,
    code TEXT NOT NULL UNIQUE CHECK (length(trim(code)) > 0),
    name TEXT NOT NULL CHECK (length(trim(name)) > 0),
    teacher_id INTEGER NOT NULL,
    group_id INTEGER NOT NULL,
    weekly_periods INTEGER NOT NULL CHECK (weekly_periods BETWEEN 1 AND 98),
    session_periods INTEGER NOT NULL CHECK (session_periods BETWEEN 1 AND 14),
    required_room_type TEXT NOT NULL
        CHECK (required_room_type IN ('general', 'lab', 'sports')),
    week_from INTEGER NOT NULL CHECK (week_from BETWEEN 1 AND 30),
    week_to INTEGER NOT NULL CHECK (week_to BETWEEN week_from AND 30),
    week_rule TEXT NOT NULL CHECK (week_rule IN ('every', 'odd', 'even')),
    CHECK (weekly_periods % session_periods = 0),
    FOREIGN KEY (teacher_id) REFERENCES teachers(id) ON DELETE RESTRICT,
    FOREIGN KEY (group_id) REFERENCES student_groups(id) ON DELETE RESTRICT
) STRICT;

CREATE TABLE schedule_entries (
    id INTEGER PRIMARY KEY,
    course_id INTEGER NOT NULL,
    classroom_id INTEGER NOT NULL,
    weekday INTEGER NOT NULL CHECK (weekday BETWEEN 1 AND 7),
    start_period INTEGER NOT NULL CHECK (start_period BETWEEN 1 AND 14),
    duration INTEGER NOT NULL CHECK (duration BETWEEN 1 AND 14),
    CHECK (start_period + duration - 1 <= 14),
    UNIQUE (course_id, classroom_id, weekday, start_period),
    FOREIGN KEY (course_id) REFERENCES courses(id) ON DELETE RESTRICT,
    FOREIGN KEY (classroom_id) REFERENCES classrooms(id) ON DELETE RESTRICT
) STRICT;

CREATE TABLE teacher_unavailability (
    id INTEGER PRIMARY KEY,
    teacher_id INTEGER NOT NULL,
    weekday INTEGER NOT NULL CHECK (weekday BETWEEN 1 AND 7),
    start_period INTEGER NOT NULL CHECK (start_period BETWEEN 1 AND 14),
    duration INTEGER NOT NULL CHECK (duration BETWEEN 1 AND 14),
    week_from INTEGER NOT NULL CHECK (week_from BETWEEN 1 AND 30),
    week_to INTEGER NOT NULL CHECK (week_to BETWEEN week_from AND 30),
    week_rule TEXT NOT NULL CHECK (week_rule IN ('every', 'odd', 'even')),
    CHECK (start_period + duration - 1 <= 14),
    FOREIGN KEY (teacher_id) REFERENCES teachers(id) ON DELETE CASCADE
) STRICT;

CREATE TABLE classroom_unavailability (
    id INTEGER PRIMARY KEY,
    classroom_id INTEGER NOT NULL,
    weekday INTEGER NOT NULL CHECK (weekday BETWEEN 1 AND 7),
    start_period INTEGER NOT NULL CHECK (start_period BETWEEN 1 AND 14),
    duration INTEGER NOT NULL CHECK (duration BETWEEN 1 AND 14),
    week_from INTEGER NOT NULL CHECK (week_from BETWEEN 1 AND 30),
    week_to INTEGER NOT NULL CHECK (week_to BETWEEN week_from AND 30),
    week_rule TEXT NOT NULL CHECK (week_rule IN ('every', 'odd', 'even')),
    CHECK (start_period + duration - 1 <= 14),
    FOREIGN KEY (classroom_id) REFERENCES classrooms(id) ON DELETE CASCADE
) STRICT;

CREATE TABLE schedule_plans (
    id INTEGER PRIMARY KEY,
    base_revision INTEGER NOT NULL CHECK (base_revision >= 0),
    lifecycle TEXT NOT NULL DEFAULT 'draft'
        CHECK (lifecycle IN ('draft', 'applied', 'rejected', 'stale')),
    result_status TEXT NOT NULL
        CHECK (result_status IN ('complete', 'partial', 'infeasible',
                                 'budget_exceeded', 'cancelled', 'invalid_input')),
    termination_reason TEXT NOT NULL
        CHECK (termination_reason IN ('exhausted', 'node_limit', 'time_limit',
                                      'user_cancelled', 'precheck')),
    algorithm_version TEXT NOT NULL CHECK (length(trim(algorithm_version)) > 0),
    contract_version INTEGER NOT NULL DEFAULT 1 CHECK (contract_version = 1),
    context_json TEXT NOT NULL,
    request_json TEXT NOT NULL,
    result_json TEXT NOT NULL,
    penalty INTEGER CHECK (penalty >= 0),
    nodes_visited INTEGER NOT NULL CHECK (nodes_visited >= 0),
    elapsed_ms INTEGER NOT NULL CHECK (elapsed_ms >= 0),
    complete_search INTEGER NOT NULL CHECK (complete_search IN (0, 1)),
    optimality_proven INTEGER NOT NULL CHECK (optimality_proven IN (0, 1)),
    created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
    applied_at TEXT,
    applied_revision INTEGER CHECK (applied_revision >= 0),
    CHECK ((lifecycle = 'applied' AND result_status = 'complete'
             AND applied_at IS NOT NULL AND applied_revision IS NOT NULL
             AND applied_revision = base_revision + 1)
        OR (lifecycle <> 'applied' AND applied_at IS NULL AND applied_revision IS NULL)),
    CHECK (result_status <> 'complete' OR penalty IS NOT NULL)
) STRICT;

-- Resource IDs below belong to context_json, not to mutable live catalog rows.
CREATE TABLE schedule_plan_entries (
    plan_id INTEGER NOT NULL,
    entry_index INTEGER NOT NULL CHECK (entry_index >= 0),
    course_id INTEGER NOT NULL CHECK (course_id > 0),
    classroom_id INTEGER NOT NULL CHECK (classroom_id > 0),
    weekday INTEGER NOT NULL CHECK (weekday BETWEEN 1 AND 7),
    start_period INTEGER NOT NULL CHECK (start_period BETWEEN 1 AND 14),
    duration INTEGER NOT NULL CHECK (duration BETWEEN 1 AND 14),
    CHECK (start_period + duration - 1 <= 14),
    PRIMARY KEY (plan_id, entry_index),
    UNIQUE (plan_id, course_id, classroom_id, weekday, start_period),
    FOREIGN KEY (plan_id) REFERENCES schedule_plans(id) ON DELETE CASCADE
) STRICT;

CREATE INDEX idx_courses_teacher ON courses(teacher_id);
CREATE INDEX idx_courses_group ON courses(group_id);
CREATE INDEX idx_entries_course ON schedule_entries(course_id);
CREATE INDEX idx_entries_room_time ON schedule_entries(classroom_id, weekday, start_period);
CREATE INDEX idx_teacher_unavailability ON teacher_unavailability(teacher_id, weekday);
CREATE INDEX idx_room_unavailability ON classroom_unavailability(classroom_id, weekday);
CREATE INDEX idx_plans_lifecycle ON schedule_plans(lifecycle, created_at);

PRAGMA user_version = 1;
COMMIT;
