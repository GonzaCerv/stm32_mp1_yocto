# The TA devkit static libs (libutils.a, libutee.a) embed TMPDIR in their
# debug info, which optee_os's upstream build doesn't strip. Silence the
# resulting buildpaths QA warning instead of fighting the vendor recipe.
INSANE_SKIP:${PN}-dev += "buildpaths"
