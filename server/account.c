#include "account.h"
#include "db/db_query.h"
#include "logger.h"
#include "room.h"
#include "status.h"
#include <string.h>

/* Tách "username|password" tại dấu '|' đầu tiên (mật khẩu được phép chứa '|') */
static int split_credentials(const char *payload, char *username, const char **password){
    const char *sep = strchr(payload, '|');
    if(!sep || sep - payload > USERNAME_MAX_LEN) return 0;
    size_t len = (size_t)(sep - payload);
    memcpy(username, payload, len);
    username[len] = '\0';
    *password = sep + 1;
    return 1;
}

void handle_register(ClientSession *s, const char *payload){
    char username[USERNAME_MAX_LEN + 1];
    const char *password;
    if(!split_credentials(payload, username, &password) ||
       !valid_username(username) || !valid_password(password)){
        reply_status(s, OP_REGISTER, ST_BAD_REQUEST, "Invalid username or password");
        return;
    }
    switch(db_register_user(username, password)){
        case ST_OK:
            reply_status(s, OP_REGISTER, ST_OK, "Register OK"); break;
        case ST_USER_EXISTS:
            reply_status(s, OP_REGISTER, ST_USER_EXISTS, "Username already exists"); break;
        default:
            reply_status(s, OP_REGISTER, ST_UNKNOWN_ERROR, "Server error");
    }
}

void handle_login(ClientSession *s, const char *payload){
    if(s->is_authenticated){
        reply_status(s, OP_LOGIN, ST_ALREADY_LOGGED, "Logout first");
        return;
    }
    char username[USERNAME_MAX_LEN + 1];
    const char *password;
    if(!split_credentials(payload, username, &password)){
        reply_status(s, OP_LOGIN, ST_BAD_REQUEST, "Expected username|password");
        return;
    }

    int user_id = -1;
    int code = db_verify_login(username, password, &user_id);
    if(code == ST_WRONG_LOGIN)
        reply_status(s, OP_LOGIN, code, "Wrong username or password");
    else if(code != ST_OK)
        reply_status(s, OP_LOGIN, code, "Server error");
    else {
        if(session_login(s, user_id, username)){
            room_leave(s);          // Rời phòng chờ như khi mất kết nối, để vào lại được
            log_event("SESSION_REPLACED", -1, username, NULL);
        }
        reply_status(s, OP_LOGIN, ST_OK, "Login OK");
    }
}

void handle_logout(ClientSession *s){
    session_logout(s);
    reply_status(s, OP_LOGOUT, ST_OK, "Bye");
}

void handle_change_password(ClientSession *s, const char *payload){
    // Tách bằng '\n' vì mật khẩu không bao giờ chứa ký tự điều khiển
    char old_password[PASSWORD_MAX_LEN + 1];
    const char *sep = strchr(payload, '\n');
    if(!sep || sep - payload > PASSWORD_MAX_LEN || !valid_password(sep + 1)){
        reply_status(s, OP_CHANGE_PASSWORD, ST_BAD_REQUEST, "Invalid password");
        return;
    }
    size_t len = (size_t)(sep - payload);
    memcpy(old_password, payload, len);
    old_password[len] = '\0';

    int code = db_change_password(s->username, old_password, sep + 1);
    reply_status(s, OP_CHANGE_PASSWORD, code,
                 code == ST_OK ? "Password changed" :
                 code == ST_WRONG_LOGIN ? "Wrong current password" : "Server error");
}
