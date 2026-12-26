#!/bin/bash
# Starts a built panel in Docker. Every port is open to this PC only, unless
# HOMETILES_LAN=1: then port 80 (Web Admin, pairing with Home Assistant) is open
# to the local network. Picture and mouse never are, they have no password.
#   tools/run.sh [width] [height]      picture: http://localhost:6080/vnc_lite.html?port=5900&scale=true
#                                      Web Admin: http://localhost:8088
w=${1:-1280}; h=${2:-800}
here="$(cd "$(dirname "$0")/.." && (pwd -W 2>/dev/null || pwd))"
docker image inspect hometiles-linux-run >/dev/null 2>&1 || docker build -q -t hometiles-linux-run -f "$here/docker/Dockerfile.run" "$here/docker"
docker rm -f hometiles-linux >/dev/null 2>&1
lan=(); [ "$HOMETILES_LAN" = 1 ] && lan=(-p 80:80)
MSYS_NO_PATHCONV=1 docker run -d --name hometiles-linux --init --cap-add SYS_PTRACE \
  -v "$here:/work" -v hometiles-linux-data:/data -e HOMETILES_DATA=/data -e HOMETILES_VNC_LISTEN=0.0.0.0 \
  -p 127.0.0.1:5900:5900 -p 127.0.0.1:6080:6080 -p 127.0.0.1:8088:80 "${lan[@]}" \
  hometiles-linux-run sh /work/tools/run-inside.sh "/work/build/${w}x${h}/hometiles"
