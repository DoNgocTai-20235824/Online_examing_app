#ifndef EXAM_H
#define EXAM_H

#include "db/db_query.h"

/* "100|số câu|số giây[|mã phòng]\n" + mỗi câu "id|lĩnh vực|nội dung|A|B|C|D\n".
   Khi luyện tập, truyền room_id = 0 để bỏ trường mã phòng.
   @return 1 nếu vừa bộ đệm. */
int exam_format(const Question *questions, int count, int duration_sec, int room_id,
                char *out, size_t cap);

/* submitted dạng "AB-DC". @return Số câu đúng; -1 nếu bài làm sai định dạng */
int exam_grade(const char *correct, const char *submitted, int count);

#endif
