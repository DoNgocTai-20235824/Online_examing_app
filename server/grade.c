#include "grade.h"
#include <string.h>
#include <ctype.h>

int answers_valid(const char *submitted, int count){
    if(!submitted || count <= 0) return 0;
    if(strlen(submitted) != (size_t)count) return 0;
    for(int i = 0; i < count; i++){
        char c = (char)toupper((unsigned char)submitted[i]);
        if(c != ANSWER_BLANK && (c < 'A' || c > 'D')) return 0;
    }
    return 1;
}

int grade(const char *correct, const char *submitted, int count){
    if(!correct || !answers_valid(submitted, count)) return -1;

    int score = 0;
    for(int i = 0; i < count; i++){
        char c = (char)toupper((unsigned char)submitted[i]);
        if(c != ANSWER_BLANK && c == correct[i]) score++;
    }
    return score;
}
