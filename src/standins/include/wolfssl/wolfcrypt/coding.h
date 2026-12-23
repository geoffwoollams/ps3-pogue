// Stands in for wolfSSL's Base64, which is only used for what is sent to RPCS3's online service
#pragma once

using byte = unsigned char;

template <typename In, typename Size, typename Length>
int Base64_Encode_NoNl(const In*, Size, byte*, Length*) { return -1; }
