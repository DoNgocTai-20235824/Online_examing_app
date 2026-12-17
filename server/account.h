/* Đăng ký, đăng nhập, đăng xuất */
#ifndef ACCOUNT_H
#define ACCOUNT_H

#include "session.h"

void handle_register(ClientSession *s, const char *payload);
void handle_login(ClientSession *s, const char *payload);
void handle_logout(ClientSession *s);

#endif
