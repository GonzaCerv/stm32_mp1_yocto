#!/bin/sh
### BEGIN INIT INFO
# Provides:          helloworld
# Required-Start:    $local_fs
# Required-Stop:
# Default-Start:     2 3 4 5
# Default-Stop:
# Short-Description: Print Hello World at boot
### END INIT INFO

case "$1" in
  start)
    /usr/bin/helloworld > /dev/console 2>&1
    ;;
  stop)
    ;;
  *)
    echo "Usage: $0 {start|stop}"
    exit 1
    ;;
esac

exit 0
