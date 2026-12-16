#!/bin/sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
project_dir=$(CDPATH= cd -- "$script_dir/.." && pwd)
port=${1:-9000}
timeout=${2:-90}

case "$port" in
    ''|*[!0-9]*) echo "Port must be an integer from 1 to 65535." >&2; exit 2 ;;
esac
case "$timeout" in
    ''|*[!0-9]*) echo "Timeout must be an integer from 1 to 86400 seconds." >&2; exit 2 ;;
esac
if [ "${#port}" -gt 5 ] || [ "${#timeout}" -gt 5 ]; then
    echo "Port or timeout is outside the supported range." >&2
    exit 2
fi
if [ "$port" -lt 1 ] || [ "$port" -gt 65535 ]; then
    echo "Port must be an integer from 1 to 65535." >&2
    exit 2
fi
if [ "$timeout" -lt 1 ] || [ "$timeout" -gt 86400 ]; then
    echo "Timeout must be an integer from 1 to 86400 seconds." >&2
    exit 2
fi

if [ ! -f "$project_dir/database/schema.sql" ] ||
   [ ! -f "$project_dir/database/seed.sql" ]; then
    echo "Run this script from a complete project checkout with database/schema.sql and database/seed.sql." >&2
    exit 1
fi

make -C "$project_dir" server_app
printf '\nServer demo is ready on port %s (idle client timeout: %s seconds).\n' \
    "$port" "$timeout"
printf 'Open three other terminals and run:\n'
printf '  cd "%s" && ./client_app 127.0.0.1 %s\n' "$project_dir" "$port"
printf 'To watch server logs, use:\n'
printf '  tail -f "%s/server.log"\n' "$project_dir"
printf 'Press Ctrl+C here for graceful shutdown.\n\n'
cd "$project_dir"
exec ./server_app "$port" "$timeout"
