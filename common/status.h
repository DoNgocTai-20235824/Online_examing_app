/* Mã trạng thái đứng đầu phản hồi của server */
#ifndef STATUS_H
#define STATUS_H

#define ST_OK               100
#define ST_BAD_REQUEST      200
#define ST_USER_EXISTS      201
#define ST_WRONG_LOGIN      202
#define ST_ALREADY_LOGGED   203  // Đang đăng nhập ở nơi khác
#define ST_NOT_LOGGED_IN    204
#define ST_NO_PERMISSION    205
#define ST_ROOM_NOT_FOUND   206
#define ST_ROOM_BAD_STATE   207  // Trạng thái phòng không cho phép, vd đã bắt đầu
#define ST_SUBMIT_REJECTED  208  // Đã nộp rồi hoặc đã hết giờ
#define ST_NOT_ENOUGH_QUESTIONS 209
#define ST_UNKNOWN_ERROR    999

#endif
