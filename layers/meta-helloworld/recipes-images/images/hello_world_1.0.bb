require recipes-core/images/core-image-base.bb

# The filename's underscore would otherwise make bitbake derive PN="hello"
# PV="world" (it splits on "_"); pin them explicitly so `bitbake hello_world`
# resolves to this recipe.
PN = "hello_world"
PV = "1.0"

SUMMARY = "core-image-base plus the helloworld console demo app"

IMAGE_INSTALL:append = " helloworld"
