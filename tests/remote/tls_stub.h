#pragma once
// Test stand-in for tls.h: same names and shapes, no encryption (the connection is plain TCP). Only tests/remote builds it.
// What it leaves out on purpose: the handshake, certificates and the PC-to-PC pull (tls_connect always fails).
#include "win.h"
#include "util.h"
enum { TLS_RAW_CAP = 20000, TLS_PLAIN_CAP = 20000 };
struct TlsConn { bool haveCtx, established, failed; u8 raw[TLS_RAW_CAP]; int rawN; u8 plain[TLS_PLAIN_CAP]; int plainN, plainPos; };
static void tls_conn_reset(TlsConn& t) { mem_zero(&t, sizeof t); }
static const char* tls_fingerprint() { return "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"; }
static bool tls_server_init() { return true; }
template <class R, class S> static int tls_accept_step(TlsConn& t, R, S) { t.established = true; return 1; }
template <class R> static int tls_pump_decrypt(TlsConn& t, R recv_raw, bool mayRecv = true) {
    if (!mayRecv) return 0;
    int got = recv_raw((char*)t.plain + t.plainN, TLS_PLAIN_CAP - t.plainN);
    if (got <= 0) return -1;
    t.plainN += got; return got;
}
template <class S> static void tls_write(TlsConn& t, const char* d, int n, S send_raw) { if (!t.failed) send_raw(d, n); }
static void tls_close(TlsConn&) {}
template <class R, class S> static bool tls_connect(TlsConn&, R, S, const char*) { return false; }
static void tls_fail_step(wchar_t* o, int cap) { if (cap > 0) o[0] = 0; }
