require recipes-core/images/core-image-base.bb

# The filename's underscore would otherwise make bitbake derive PN="graphics"
# PV="demo" (it splits on "_"); pin them explicitly so `bitbake graphics_demo`
# resolves to this recipe.
PN = "graphics_demo"
PV = "1.0"

SUMMARY = "core-image-base plus the gfxdemo touchscreen vending machine UI demo app"

IMAGE_INSTALL:append = " gfxdemo"
