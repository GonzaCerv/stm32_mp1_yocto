FROM ubuntu:24.04

ARG USER_NAME=yocto
ARG USER_UID=1000
ARG USER_GID=1000

ENV DEBIAN_FRONTEND=noninteractive \
    LANG=en_US.UTF-8 \
    LANGUAGE=en_US:en \
    LC_ALL=en_US.UTF-8

# Dependencies from docs/hello_world.md "Prerequisites (Ubuntu)", plus locales
# and sudo (needed for the apparmor/userns workaround) and ca-certificates/git
# (fetching layers/submodules and BitBake's own network fetches).
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    gawk wget git diffstat unzip texinfo gcc build-essential \
    chrpath socat cpio python3 python3-pip python3-pexpect xz-utils debianutils \
    iputils-ping python3-git python3-jinja2 python3-subunit zstd liblz4-tool \
    file locales libacl1 libncurses5-dev pylint xterm \
    minicom picocom bmap-tools \
    sudo \
    && rm -rf /var/lib/apt/lists/*

RUN locale-gen en_US.UTF-8

# BitBake refuses to run as root, so build/run as an unprivileged user whose
# UID/GID match the host user (passed in from scripts/docker_run.py) so files
# written into the bind-mounted build/ and layers/ dirs stay owned by the host user.
# ubuntu:24.04 ships a default "ubuntu" user/group at 1000:1000, which collides
# with the common host UID/GID, so remove it first if present.
RUN if getent passwd ${USER_UID} >/dev/null; then userdel -r "$(getent passwd ${USER_UID} | cut -d: -f1)"; fi \
    && if getent group ${USER_GID} >/dev/null; then groupdel "$(getent group ${USER_GID} | cut -d: -f1)"; fi \
    && groupadd -g ${USER_GID} ${USER_NAME} \
    && useradd -m -u ${USER_UID} -g ${USER_GID} -s /bin/bash ${USER_NAME} \
    && echo "${USER_NAME} ALL=(ALL) NOPASSWD:ALL" >> /etc/sudoers.d/${USER_NAME}

COPY scripts/entrypoint.sh /usr/local/bin/entrypoint.sh
RUN chmod +x /usr/local/bin/entrypoint.sh

USER ${USER_NAME}

# The repo (including layers/ and build/) is bind-mounted at runtime at the
# same absolute path as on the host, and REPO_ROOT is set accordingly (see
# scripts/docker_run.py), so oe-init-build-env is sourced here rather than
# at image build time.
ENTRYPOINT ["/usr/local/bin/entrypoint.sh"]
CMD ["/bin/bash"]
