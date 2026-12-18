-- Chạy lại nhiều lần không làm sai lệch dữ liệu
PRAGMA foreign_keys = ON;

-- password_hash: "<salt>$<SHA-256>" dạng hex
CREATE TABLE IF NOT EXISTS users (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    username      TEXT    NOT NULL UNIQUE,
    password_hash TEXT    NOT NULL,
    role          TEXT    NOT NULL DEFAULT 'student'
                          CHECK (role IN ('student', 'admin')),
    created_at    DATETIME DEFAULT CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS subjects (
    id   INTEGER PRIMARY KEY,
    name TEXT    NOT NULL UNIQUE
);

-- Lĩnh vực: phần nhỏ của một môn học
CREATE TABLE IF NOT EXISTS topics (
    code       TEXT    PRIMARY KEY,
    subject_id INTEGER NOT NULL REFERENCES subjects(id),
    name       TEXT    NOT NULL
);

-- topic: mã lĩnh vực trong bảng topics
CREATE TABLE IF NOT EXISTS questions (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    content    TEXT    NOT NULL,
    option_a   TEXT    NOT NULL,
    option_b   TEXT    NOT NULL,
    option_c   TEXT    NOT NULL,
    option_d   TEXT    NOT NULL,
    answer     CHAR(1) NOT NULL CHECK (answer IN ('A', 'B', 'C', 'D')),
    difficulty TEXT    NOT NULL DEFAULT 'easy'
                       CHECK (difficulty IN ('easy', 'medium', 'hard')),
    topic      TEXT
);

-- subject_id NULL: lấy câu hỏi ngẫu nhiên từ mọi môn
-- status: waiting -> running -> finished
CREATE TABLE IF NOT EXISTS rooms (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    name           TEXT    NOT NULL,
    creator_id     INTEGER NOT NULL REFERENCES users(id),
    num_questions  INTEGER NOT NULL DEFAULT 10,
    duration_sec   INTEGER NOT NULL DEFAULT 600,
    status         TEXT    NOT NULL DEFAULT 'waiting'
                           CHECK (status IN ('waiting', 'running', 'finished')),
    start_time     DATETIME,
    created_at     DATETIME DEFAULT CURRENT_TIMESTAMP,
    subject_id     INTEGER REFERENCES subjects(id)
);

CREATE TABLE IF NOT EXISTS results (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    user_id      INTEGER NOT NULL REFERENCES users(id),
    room_id      INTEGER REFERENCES rooms(id),
    score        INTEGER NOT NULL DEFAULT 0,
    total        INTEGER NOT NULL DEFAULT 0,
    submitted_at DATETIME DEFAULT CURRENT_TIMESTAMP
);

-- Mỗi người chỉ có một kết quả trong một phòng
CREATE UNIQUE INDEX IF NOT EXISTS idx_results_room_user ON results (room_id, user_id);
