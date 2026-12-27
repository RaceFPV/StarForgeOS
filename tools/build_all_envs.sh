#!/usr/bin/env bash
# Build every firmware environment (4.x: just esp32-s3-touch). The list is read
# from platformio.ini, so it cannot drift from the envs that exist.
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
