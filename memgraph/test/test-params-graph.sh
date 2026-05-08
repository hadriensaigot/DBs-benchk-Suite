#!/usr/bin/env bash
set -euo pipefail

CONF_DIR="/opt/homebrew/Cellar/neo4j/2025.12.1/libexec/conf"
CONF_FILE="${CONF_DIR}/neo4j.conf"

# ---- Desired values ----
HEAP_INITIAL="2G"
HEAP_MAX="2G"
PAGECACHE="4G"
# ------------------------

timestamp="$(date +%Y%m%d-%H%M%S)"
backup="${CONF_FILE}.bak.${timestamp}"

if [[ ! -f "$CONF_FILE" ]]; then
  echo "ERROR: Config file not found: $CONF_FILE" >&2
  exit 1
fi

echo "Backing up config:"
echo "  $CONF_FILE -> $backup"
cp -p "$CONF_FILE" "$backup"

# set_kv KEY VALUE
# - If KEY exists (even commented), replace the line.
# - Otherwise append KEY=VALUE.
set_kv() {
  local key="$1"
  local value="$2"

  if grep -Eq "^[[:space:]]*#?[[:space:]]*${key}[[:space:]]*=" "$CONF_FILE"; then
    sed -i '' -E "s|^[[:space:]]*#?[[:space:]]*(${key})[[:space:]]*=.*|\\1=${value}|" "$CONF_FILE"
  else
    echo "" >> "$CONF_FILE"
    echo "${key}=${value}" >> "$CONF_FILE"
  fi
}

# comment_out_key KEY
# - Comments out any active (non-commented) line setting KEY=...
comment_out_key() {
  local key="$1"
  # Only comment lines that are not already commented
  sed -i '' -E "s|^([[:space:]]*)(${key}[[:space:]]*=.*)|\\1# \\2|" "$CONF_FILE" || true
}

echo "Updating Neo4j memory settings (new server.memory.* keys)..."

# 1) Comment out deprecated dbms.memory.* keys if present
comment_out_key "dbms.memory.heap.initial_size"
comment_out_key "dbms.memory.heap.max_size"
comment_out_key "dbms.memory.pagecache.size"

# 2) Set the new keys (Neo4j 5.x/2025.x naming)
set_kv "server.memory.heap.initial_size" "$HEAP_INITIAL"
set_kv "server.memory.heap.max_size" "$HEAP_MAX"
set_kv "server.memory.pagecache.size" "$PAGECACHE"

echo
echo "Config changes:"
set +e
diff -u "$backup" "$CONF_FILE" || true
set -e

echo
echo "Restarting Neo4j in the background..."

restart_neo4j() {
  if command -v brew >/dev/null && brew services list | grep -q neo4j; then
    echo "Using: brew services restart neo4j"
    nohup brew services restart neo4j >/tmp/neo4j-restart.log 2>&1 &
  elif command -v neo4j >/dev/null; then
    echo "Using: neo4j restart"
    nohup neo4j restart >/tmp/neo4j-restart.log 2>&1 &
  else
    echo "ERROR: Could not find a Neo4j restart command" >&2
    exit 1
  fi
}

restart_neo4j

echo "Neo4j restart triggered."
echo "Logs: /tmp/neo4j-restart.log"
echo "Backup saved at: $backup"
