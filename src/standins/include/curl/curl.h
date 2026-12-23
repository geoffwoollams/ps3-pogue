// Stands in for curl: there is nothing to connect with (src/standins/CMakeLists.txt)
#pragma once
#include <cstddef>

struct CURL;
enum CURLcode { CURLE_OK, CURLE_FAILED_INIT = 2 };
enum CURLoption { CURLOPT_ERRORBUFFER, CURLOPT_POST, CURLOPT_POSTFIELDS, CURLOPT_POSTFIELDSIZE, CURLOPT_SSL_OPTIONS, CURLOPT_SSL_VERIFYHOST, CURLOPT_SSL_VERIFYPEER,
	CURLOPT_URL, CURLOPT_WRITEDATA, CURLOPT_WRITEFUNCTION };
constexpr long CURLSSLOPT_NATIVE_CA = 0;
constexpr std::size_t CURL_ERROR_SIZE = 256;

inline CURL* curl_easy_init() { return nullptr; }
template <typename T>
CURLcode curl_easy_setopt(CURL*, CURLoption, T) { return CURLE_FAILED_INIT; }
inline CURLcode curl_easy_perform(CURL*) { return CURLE_FAILED_INIT; }
inline void curl_easy_cleanup(CURL*) {}
inline const char* curl_easy_strerror(CURLcode) { return "ps3-pogue has no online play"; }
