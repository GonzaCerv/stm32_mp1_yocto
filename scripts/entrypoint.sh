#!/bin/bash
# Container entrypoint: sources oe-init-build-env so bitbake is on PATH and
# the shell lands in build/, matching docs/hello_world.md's manual setup.
#
# REPO_ROOT is the path the repo is bind-mounted at (see scripts/docker_run.py) -
# it must match the host's absolute path since build/conf/bblayers.conf bakes
# in absolute paths generated on the host.
set -e

cd "${REPO_ROOT}/layers"
source poky/oe-init-build-env "${REPO_ROOT}/build"

exec "$@"
