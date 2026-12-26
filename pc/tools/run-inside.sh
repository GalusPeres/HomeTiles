#!/bin/sh
# Inside the run container: noVNC's files on 6080, then HomeTiles. Code 0 is a
# wanted restart, like the chip's; anything else is a crash and stays visible.
busybox-extras httpd -p 6080 -h /usr/share/novnc
while :; do
  "$1" ; code=$?
  [ $code = 0 ] || { echo "[run] HomeTiles ended with code $code"; exit $code; }
  echo "[run] restart"
done
