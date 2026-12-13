#!/bin/sh
#
#
export PROPPFREXX_TCP_PASSWORD='<API Password>'

./monitor-c --run-once --restart  # --silent-unless-restart
