/* Định dạng đề và chấm bài, dùng chung cho luyện tập và phòng thi */
#ifndef EXAM_H
#define EXAM_H

#include "db/db_query.h"

/* "100|số câu|số giây\n" + mỗi câu "id|nội dung|A|B|C|D\n"; không chứa đáp án đúng.
   @return 1 nếu vừa bộ đệm. */
int exam_format(const Question *questions, int count, int duration_sec,
                char *out, size_t cap);

/* submitted dạng "AB-DC". @return Số câu đúng; -1 nếu bài làm sai định dạng */
int exam_grade(const char *correct, const char *submitted, int count);

#endif
