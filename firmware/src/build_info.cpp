// Build date and time of this firmware. scripts/build_stamp.py deletes this
// file's object before every build, so the stamp is always the time of the
// build (not of the last time this file happened to be recompiled).
#include "build_info.h"

const char *buildStamp() { return __DATE__ " " __TIME__; }
