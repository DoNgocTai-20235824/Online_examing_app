#include "account.h"
#include "db/db_query.h"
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
    else if(session_login(s, user_id, username) != 0)
        reply_status(s, OP_LOGIN, ST_ALREADY_LOGGED, "Account is logged in elsewhere");
    else
        reply_status(s, OP_LOGIN, ST_OK, "Login OK");
}

void handle_logout(ClientSession *s){
    session_logout(s);
    reply_status(s, OP_LOGOUT, ST_OK, "Bye");
}
