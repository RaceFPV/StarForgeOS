#!/usr/bin/env bash
# Build every firmware environment. Ten boards; nuclearcounter is the canary
# for the SF_MULTIPILOT flag, esp32-c6 for the memory-constrained paths.
set -u
cd "$(dirname "$0")/.." || exit 1
mapfile -t ENVS < <(grep -oP '^\[env:\K[^\]]+' platformio.ini | grep -v '^native$')
fail=0
for e in "${ENVS[@]}"; do
  out=$(pio run -e "$e" 2>&1 | tail -40)
  if echo "$out" | grep -q "SUCCESS"; then
    printf "  %-22s OK\n" "$e"
  else
    printf "  %-22s FAIL\n" "$e"
    echo "$out" | grep -E "error:|Error|undefined reference" | head -6 | sed 's/^/      /'
    fail=1
  fi
done
echo "-----"
[ $fail -eq 0 ] && echo "all ${#ENVS[@]} environments built" || echo "FAILURES present"
exit $fail
