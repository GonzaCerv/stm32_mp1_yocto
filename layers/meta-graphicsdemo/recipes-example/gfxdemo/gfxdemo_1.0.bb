SUMMARY = "Touchscreen vending machine UI demo using DRM/KMS and evdev"
SECTION = "examples"
LICENSE = "MIT"
LIC_FILES_CHKSUM = "file://${COMMON_LICENSE_DIR}/MIT;md5=0835ade698e0bcf8506ecda2f7b4f302"

SRC_URI = "file://gfxdemo.c \
           file://gfxdemo.sh"

S = "${WORKDIR}"

DEPENDS = "libdrm"
RDEPENDS:${PN} = "libdrm"

inherit pkgconfig update-rc.d

INITSCRIPT_NAME = "gfxdemo.sh"
INITSCRIPT_PARAMS = "start 99 5 3 2 . stop 20 0 1 6 ."

do_compile() {
    ${CC} ${CFLAGS} ${LDFLAGS} gfxdemo.c -o gfxdemo $(pkg-config --cflags --libs libdrm)
}

do_install() {
    install -d ${D}${bindir}
    install -m 0755 gfxdemo ${D}${bindir}/gfxdemo

    install -d ${D}${sysconfdir}/init.d
    install -m 0755 ${WORKDIR}/gfxdemo.sh ${D}${sysconfdir}/init.d/gfxdemo.sh
}
