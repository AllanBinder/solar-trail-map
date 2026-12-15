# PlatformIO pre-build script: forces src/build_info.cpp to recompile on every
# build so the firmware's build time (Status screen, update page) is current.
import os

Import("env")  # noqa: F821 (provided by PlatformIO)

obj = os.path.join(env.subst("$BUILD_DIR"), "src", "build_info.cpp.o")  # noqa: F821
if os.path.exists(obj):
    os.remove(obj)
