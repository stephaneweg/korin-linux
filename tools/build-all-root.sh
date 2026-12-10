#!/bin/bash
# Programmes, système et image à la suite (en root), journal dans $BUILD/build-all.log.
# Le noyau et Claude Code se construisent avant, sans root : tools/build-kernel.sh, tools/build-claudecode.sh.
. "$(dirname "$0")/common.sh"
need_root "$@"
log="$BUILD/build-all.log"
{
    bash "$REPO/tools/build-apps.sh" &&
    bash "$REPO/tools/build-ports.sh" &&
    bash "$REPO/tools/make-debs.sh" &&
    bash "$REPO/tools/build-rootfs.sh" &&
    bash "$REPO/tools/build-image.sh"
} > "$log" 2>&1
rc=$?
echo "rc=$rc"
grep -iE '^E:|error:|failed' "$log" | head -15
tail -12 "$log"
exit $rc
