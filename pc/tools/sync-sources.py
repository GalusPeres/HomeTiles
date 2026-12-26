#!/usr/bin/env python3
"""Copies the sources a build needs into Docker's own volume, where compiling
costs a fraction of what it does through a folder of the host.

  tools/sync-sources.py <target>     inside a build image, from /work

Only files whose content changed are written, so only they are compiled
again: a file edited while the last build ran is older than its object, and a
checkout gives every file a new date. What is gone here is removed there."""

import filecmp
import os
import shutil
import sys

# HomeTiles is the folder above, mounted at hometiles: most of it is not for
# these builds (boards' tools, tests, documentation, other builds).
SOURCES = [
  "CMakeLists.txt", "platform", "tools",
  "third_party/arduino-esp32", "third_party/http_parser", "third_party/ArduinoJson/src",
  "third_party/lvgl/src", "third_party/lvgl/include", "third_party/lvgl/lvgl.h", "third_party/lvgl/lvgl_private.h", "third_party/lvgl/lv_version.h",
  "hometiles/HomeTiles.ino", "hometiles/lv_conf.h", "hometiles/lvgl_psram_alloc.h", "hometiles/lvgl_psram_alloc.cpp",
  "hometiles/version.txt", "hometiles/src", "hometiles/tools/build-firmware-local.ps1",
]


def files(source):
  if os.path.isfile(source):
    yield source
    return
  if not os.path.isdir(source):
    sys.exit(f"{source} is missing (tools/fetch-deps.sh)")
  for root, _, names in os.walk(source):
    for name in names:
      yield os.path.join(root, name)


target = sys.argv[1]
kept, changed = set(), 0
for source in SOURCES:
  for file in files(source):
    copy = os.path.normpath(os.path.join(target, file))
    kept.add(copy)
    if os.path.exists(copy) and filecmp.cmp(file, copy, shallow=False):
      continue
    os.makedirs(os.path.dirname(copy), exist_ok=True)
    shutil.copyfile(file, copy)
    changed += 1
for root, _, names in os.walk(target):
  for name in names:
    copy = os.path.normpath(os.path.join(root, name))
    if copy not in kept:
      os.remove(copy)
print(f"sources: {len(kept)} files, {changed} changed")
