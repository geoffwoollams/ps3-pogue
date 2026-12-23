// Stands in for wolfSSL: there is no encryption, so nothing can be connected to (src/standins/CMakeLists.txt)
#pragma once

struct WOLFSSL;
struct WOLFSSL_CTX;
struct WOLFSSL_METHOD;

constexpr int WOLFSSL_SUCCESS = 1, SSL_SUCCESS = 1, SSL_VERIFY_NONE = 0, WOLFSSL_MAX_ERROR_SZ = 80;

inline int wolfSSL_Init() { return 0; } // the rest is never reached
inline int wolfSSL_Cleanup() { return WOLFSSL_SUCCESS; }
inline WOLFSSL_METHOD* wolfTLSv1_2_client_method() { return nullptr; }
inline WOLFSSL_CTX* wolfSSL_CTX_new(WOLFSSL_METHOD*) { return nullptr; }
inline void wolfSSL_CTX_free(WOLFSSL_CTX*) {}
inline void wolfSSL_CTX_set_verify(WOLFSSL_CTX*, int, void*) {}
inline WOLFSSL* wolfSSL_new(WOLFSSL_CTX*) { return nullptr; }
inline void wolfSSL_free(WOLFSSL*) {}
inline void wolfSSL_set_using_nonblock(WOLFSSL*, int) {}
inline int wolfSSL_set_fd(WOLFSSL*, int) { return 0; }
inline int wolfSSL_connect(WOLFSSL*) { return -1; }
inline WOLFSSL* wolfSSL_write_dup(WOLFSSL*) { return nullptr; }
inline int wolfSSL_read(WOLFSSL*, void*, int) { return -1; }
inline int wolfSSL_write(WOLFSSL*, const void*, int) { return -1; }
inline int wolfSSL_want_read(WOLFSSL*) { return 0; }
inline int wolfSSL_want_write(WOLFSSL*) { return 0; }
inline int wolfSSL_get_error(WOLFSSL*, int error) { return error; }
inline char* wolfSSL_ERR_error_string(unsigned long, char* out) { out[0] = 0; return out; }
