# Compares the output of tests/windows_time_test.cpp with the time zone
# database (tests/windows_time_test.sh).
import sys
from datetime import datetime, timezone
from zoneinfo import ZoneInfo

lines = wrong = back_wrong = 0
for line in open(sys.argv[1]):
    zone, t, *got = line.split()
    lines += 1
    t = int(t)
    d = datetime.fromtimestamp(t, timezone.utc).astimezone(ZoneInfo(zone))
    want = [d.year, d.month, d.day, d.hour, d.minute, d.second, (d.weekday() + 1) % 7,
            d.timetuple().tm_yday - 1, 1 if d.dst() else 0]
    if [int(x) for x in got[:9]] != want:
        wrong += 1
        if wrong <= 10:
            print("WRONG", zone, t, got[:9], want)
    # mktime() may pick the other one of an hour that comes twice.
    if got[9] != "1":
        later = datetime.fromtimestamp(t + 3600, timezone.utc).astimezone(ZoneInfo(zone))
        earlier = datetime.fromtimestamp(t - 3600, timezone.utc).astimezone(ZoneInfo(zone))
        twice = later.replace(tzinfo=None) - d.replace(tzinfo=None) != (later - d) or \
            d.replace(tzinfo=None) - earlier.replace(tzinfo=None) != (d - earlier)
        if not twice:
            back_wrong += 1
            if back_wrong <= 10:
                print("MKTIME", zone, t, got)
print(f"{lines} times, {wrong} wrong, {back_wrong} not given back by mktime")
sys.exit(1 if wrong or back_wrong else 0)
