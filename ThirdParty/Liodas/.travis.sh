#!/bin/bash
set -e

# This build script only builds mac or linux right now, for CI.
LIODAS_WD="projects/make"
if [ -n "$LIODAS_TARGET_MAC" ]; then
  LIODAS_WD="projects/make.mac"
fi

LIODAS_PY=${LIODAS_PY_BINARY:-python3}

echo "using working directory '$LIODAS_WD' ..."
echo "using python binary '$LIODAS_PY' ..."

make -C $LIODAS_WD config=debug_64bit-no-nan-tagging
$LIODAS_PY ./util/test.py --suffix=_d

make -C $LIODAS_WD config=debug_64bit
$LIODAS_PY ./util/test.py --suffix=_d

make -C $LIODAS_WD config=release_64bit-no-nan-tagging
$LIODAS_PY ./util/test.py

make -C $LIODAS_WD config=release_64bit
$LIODAS_PY ./util/test.py
