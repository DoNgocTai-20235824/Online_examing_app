#!/bin/sh
# coverage.sh <thư mục .gcda> <ngưỡng %>: in độ phủ dòng lệnh từng file bằng gcov
find "$1" -name '*.gcno' | sort | while read -r f; do
    gcov -n "$f" 2>/dev/null
done | awk -v min="$2" '
    /^File /           { file = $2; gsub(/\x27/, "", file) }
    /^Lines executed:/ { if(file ~ /\.c$/){
                             split($0, a, /[:% ]+/); pct = a[3]; n = a[5]
                             printf "  %-26s %6.2f%%  (%d dong)\n", file, pct, n
                             hit += pct * n / 100; total += n }
                         file = "" }
    END { if(total == 0) exit 1
          pct = 100 * hit / total
          printf "  %-26s %6.2f%%  (%d dong)\n", "TONG CONG", pct, total
          if(pct <= min){ printf "FAIL: do phu phai lon hon %d%%\n", min; exit 1 } }'
