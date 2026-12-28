#!/bin/sh
# NextUI pak launcher: runs the PocketJS application full-screen until Menu.
cd "$(dirname "$0")" || exit 1
exec > log.txt 2>&1
echo "start $(date +%s)"
# The gamepad by name, not a fixed event number: node order can change between boots.
dev=$(awk '/^N: Name="TRIMUI Player1"/{f=1} f && /^H: Handlers=/{for(i=1;i<=NF;i++) if($i ~ /^event/){print "/dev/input/" $i; exit}}' /proc/bus/input/devices)
if [ -z "$dev" ]; then
    echo "gamepad 'TRIMUI Player1' not found in /proc/bus/input/devices"
    exit 1
fi
echo "input $dev"
export LD_LIBRARY_PATH=/usr/trimui/lib:$LD_LIBRARY_PATH
# Extra arguments (--cpu, --vsync) from args.txt, if present.
args=$(cat args.txt 2>/dev/null)
echo "args $args"
# The package's worker may fetch only the hosts in hosts.txt, one per line.
hosts=""
for host in $(cat hosts.txt 2>/dev/null); do hosts="$hosts --allow-host $host"; done
echo "hosts$hosts"
./pocket-trimui-brick --package app.pkb --fb /dev/fb0 --input "$dev" $args $hosts
status=$?
echo "end $(date +%s) exit=$status"
exit $status
