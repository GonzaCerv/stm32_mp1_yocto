#!/bin/sh
### BEGIN INIT INFO
# Provides:          gfxdemo
# Required-Start:    $local_fs
# Required-Stop:
# Default-Start:     2 3 4 5
# Default-Stop:
# Short-Description: Start the full-screen graphics demo at boot
### END INIT INFO

PIDFILE=/var/run/gfxdemo.pid

case "$1" in
  start)
    /usr/bin/gfxdemo > /dev/null 2>&1 &
    echo $! > "$PIDFILE"
    ;;
  stop)
    [ -f "$PIDFILE" ] && kill "$(cat "$PIDFILE")" 2>/dev/null
    rm -f "$PIDFILE"
    ;;
  *)
    echo "Usage: $0 {start|stop}"
    exit 1
    ;;
esac

exit 0
