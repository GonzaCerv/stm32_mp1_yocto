SUMMARY = "Simple helloworld application"
SECTION = "examples"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://helloworld.c \
           file://helloworld.sh"

S = "${WORKDIR}"

inherit update-rc.d

INITSCRIPT_NAME = "helloworld.sh"
INITSCRIPT_PARAMS = "start 99 5 3 2 . stop 20 0 1 6 ."

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} helloworld.c -o helloworld
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 helloworld ${D}${bindir}/helloworld

    install -d ${D}${sysconfdir}/init.d
    install -m 0755 ${WORKDIR}/helloworld.sh ${D}${sysconfdir}/init.d/helloworld.sh
}
