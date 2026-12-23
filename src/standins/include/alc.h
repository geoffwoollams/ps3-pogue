// Stands in for OpenAL Soft, parts of which are under the Apache License: RPCS3 can do without it (WITHOUT_OPENAL),
// but for this header's name. Games hear no microphone.
#pragma once

struct ALCdevice;
using ALCenum = int;
inline const char* alcGetString(ALCdevice*, ALCenum) { return ""; }
