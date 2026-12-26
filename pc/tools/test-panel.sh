#!/bin/bash
# A throwaway panel for tests: empty settings, no pairing, Web Admin on
# http://localhost:8090 for this PC only. Runs the last build from Docker's
# volume.   tools/test-panel.sh [width] [height] [arm64|armhf] | tools/test-panel.sh stop
docker rm -f hometiles-linux-test >/dev/null 2>&1
[ "$1" = stop ] && exit 0
# armhf: exactly the processor of the first Raspberry Pis, so an instruction it
# does not know stops the program here too. Docker finds that image only
# without a platform.
case $3 in arm64) cpu="--platform linux/arm64" ;; armhf) cpu="-e QEMU_CPU=arm1176" ;; *) cpu= ;; esac
MSYS_NO_PATHCONV=1 docker run -d --rm --name hometiles-linux-test -v hometiles-linux-build:/build:ro -e HOMETILES_DATA=/tmp/data \
  $cpu -p 127.0.0.1:8090:80 hometiles-linux-run${3:+-$3} sh -c "while /build/${1:-1280}x${2:-800}${3:+-$3}/hometiles; do :; done" >/dev/null
for _ in $(seq 180); do curl -s -o /dev/null -m 2 http://localhost:8090/ && { echo "test panel ready"; exit 0; }; sleep 0.5; done
echo "test panel did not answer"; docker logs --tail 20 hometiles-linux-test; exit 1
