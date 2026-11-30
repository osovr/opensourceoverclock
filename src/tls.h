#pragma once
#ifdef NFT_TLS_STUB
#include "../tests/remote/tls_stub.h"   // the test build only (tests/remote): the same calls without encryption, so the real server can run on Linux
#else
// Server-side TLS for the Remote Monitor HTTP server, using Windows' own TLS stack (SChannel/SSPI, secur32.dll +
// crypt32.dll + advapi32.dll's legacy CryptoAPI for the key pair) rather than any crypto OSOVR writes itself —
// this file never does its own encryption math, only drives the OS implementation. A self-signed certificate is
// generated once (RSA 2048, non-exportable, SHA-256, 2 years, renewed when it expires) and kept in the current user's own "MY" certificate store under a
// fixed subject name, so it survives across runs instead of changing (and re-triggering every browser's warning)
// every time OSOVR starts. Because the certificate isn't signed by a public authority, every browser still shows
// a one-time "not secure" / "proceed anyway" warning the first time it talks to a given PC, the same as any other
// self-hosted LAN device (a router's admin page, a NAS, a printer) — that one click is what this trades for not
// sending the dashboard key, the PIN and every command over plain HTTP. This only covers the TCP/HTTP side; the
// UDP discovery beacon (peerproto.h) stays as unencrypted broadcast metadata, because a discovery broadcast by
// definition has no shared secret yet to encrypt with (the same is true of mDNS, SSDP, and friends) — the one
// thing in it that matters, this PC's access key, is only ever included when the separate "trust" opt-in is on.
#include "win.h"
#include "util.h"

template <class F> static F tls_fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE tls_sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ---------------------------------------------------------------- SSPI / SChannel (schannel.h, sspi.h), legacy
// CryptoAPI (wincrypt.h). These structs have been part of Windows' stable public ABI since Windows XP/Vista and
// are frozen for compatibility; OSOVR never reads inside the opaque ones (cert/context handles), only passes
// them back to the same APIs, which is the only place their exact layout would matter.
typedef ULONG_PTR HCRYPTPROV, HCRYPTKEY, HCERTSTORE;
struct SecHandle { ULONG_PTR dwLower, dwUpper; };
typedef SecHandle CredHandle, CtxtHandle;
struct TimeStampW { DWORD LowPart; LONG HighPart; };
struct SecBuffer { ULONG cbBuffer, BufferType; void* pvBuffer; };
struct SecBufferDesc { ULONG ulVersion, cBuffers; SecBuffer* pBuffers; };
struct SCHANNEL_CRED {
    DWORD dwVersion; DWORD cCreds; void* paCred; HCERTSTORE hRootStore;
    DWORD cMappers; void* aphMappers; DWORD cSupportedAlgs; void* palgSupportedAlgs;
    DWORD grbitEnabledProtocols; DWORD dwMinimumCipherStrength; DWORD dwMaximumCipherStrength;
    DWORD dwSessionLifespan; DWORD dwFlags; DWORD dwCredFormat;
};
// SCH_CREDENTIALS (Windows 10 1809+ / Server 2019+): the credential type that can switch TLS 1.3 on.
struct TLS_PARAMETERS_ { DWORD cAlpnIds; void* rgstrAlpnIds; DWORD grbitDisabledProtocols; DWORD cDisabledCrypto; void* pDisabledCrypto; DWORD dwFlags; };
struct SCH_CREDENTIALS_ {
    DWORD dwVersion; DWORD dwCredFormat; DWORD cCreds; void* paCred; HCERTSTORE hRootStore; DWORD cMappers; void* aphMappers;
    DWORD dwSessionLifespan; DWORD dwFlags; DWORD cTlsParameters; TLS_PARAMETERS_* pTlsParameters;
};
struct SecPkgContext_StreamSizes { ULONG cbHeader, cbTrailer, cbMaximumMessage, cBuffers, cbBlockSize; };
struct CRYPT_ALGORITHM_IDENTIFIER { char* pszObjId; struct { ULONG cbData; u8* pbData; } Parameters; };
struct CERT_NAME_BLOB { ULONG cbData; u8* pbData; };
struct CRYPT_KEY_PROV_INFO {
    wchar_t* pwszContainerName; wchar_t* pwszProvName; DWORD dwProvType; DWORD dwFlags;
    DWORD cProvParam; void* rgProvParam; DWORD dwKeySpec;
};
enum {
    SCHANNEL_CRED_VERSION = 4, SCH_CRED_NO_DEFAULT_CREDS = 0x10, SCH_CRED_MANUAL_CRED_VALIDATION = 0x8,
    SP_PROT_TLS1_2_CLIENT = 0x800, SP_PROT_TLS1_3_CLIENT = 0x2000, SECPKG_CRED_OUTBOUND = 2,
    ISC_REQ_REPLAY_DETECT = 0x4, ISC_REQ_SEQUENCE_DETECT = 0x8, ISC_REQ_CONFIDENTIALITY = 0x10, ISC_REQ_ALLOCATE_MEMORY = 0x100,
    ISC_REQ_EXTENDED_ERROR = 0x4000, ISC_REQ_MANUAL_CRED_VALIDATION = 0x80000,
    SP_PROT_TLS1_2_SERVER = 0x400, SP_PROT_TLS1_3_SERVER = 0x1000, SCH_CREDENTIALS_VERSION_ = 5, SEC_I_RENEGOTIATE_ = 0x90321, SECPKG_CRED_INBOUND = 1,
    SECURITY_NATIVE_DREP = 0x10, ISC_REQ_STREAM = 0x8000,
    ASC_REQ_SEQUENCE_DETECT = 0x8, ASC_REQ_REPLAY_DETECT = 0x4, ASC_REQ_CONFIDENTIALITY = 0x10,
    ASC_REQ_EXTENDED_ERROR = 0x8000, ASC_REQ_ALLOCATE_MEMORY = 0x100, ASC_REQ_STREAM = 0x10000,
    SECBUFFER_VERSION = 0, SECBUFFER_EMPTY = 0, SECBUFFER_DATA = 1, SECBUFFER_TOKEN = 2,
    SECBUFFER_STREAM_TRAILER = 6, SECBUFFER_STREAM_HEADER = 7, SECBUFFER_EXTRA = 5, SECBUFFER_ALERT = 17,
    SECPKG_ATTR_STREAM_SIZES = 4, SECPKG_ATTR_REMOTE_CERT_CONTEXT = 0x53, SCH_USE_STRONG_CRYPTO = 0x00400000,
    CRYPT_NEWKEYSET = 0x8, CRYPT_EXPORTABLE = 0x1, PROV_RSA_AES = 24, AT_KEYEXCHANGE = 1,
    X509_ASN_ENCODING = 1, PKCS_7_ASN_ENCODING = 0x10000,
    CERT_SYSTEM_STORE_CURRENT_USER = 0x00010000, CERT_STORE_ADD_REPLACE_EXISTING = 3,
    CERT_FIND_SUBJECT_STR_W = (8 << 16) | 7,
    SEC_E_OK_ = 0, SEC_I_CONTINUE_NEEDED = 0x90312, SEC_E_INCOMPLETE_MESSAGE_ = 0x80090318,
    SEC_I_CONTEXT_EXPIRED = 0x9031D, SEC_E_INCOMPLETE_CREDENTIALS = 0x80090320,
};
static const unsigned long TLS_ISC_FLAGS = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM | ISC_REQ_EXTENDED_ERROR | ISC_REQ_MANUAL_CRED_VALIDATION;
typedef long SECURITY_STATUS;
typedef SECURITY_STATUS (WINAPI *AcquireCredentialsHandleW_t)(wchar_t*, wchar_t*, ULONG, void*, void*, void*, void*, CredHandle*, TimeStampW*);
typedef SECURITY_STATUS (WINAPI *AcceptSecurityContext_t)(CredHandle*, CtxtHandle*, SecBufferDesc*, ULONG, ULONG, CtxtHandle*, SecBufferDesc*, ULONG*, TimeStampW*);
typedef SECURITY_STATUS (WINAPI *InitializeSecurityContextW_t)(CredHandle*, CtxtHandle*, wchar_t*, ULONG, ULONG, ULONG, SecBufferDesc*, ULONG, CtxtHandle*, SecBufferDesc*, ULONG*, TimeStampW*);
typedef SECURITY_STATUS (WINAPI *DeleteSecurityContext_t)(CtxtHandle*);
typedef SECURITY_STATUS (WINAPI *FreeCredentialsHandle_t)(CredHandle*);
typedef SECURITY_STATUS (WINAPI *FreeContextBuffer_t)(void*);
typedef SECURITY_STATUS (WINAPI *QueryContextAttributesW_t)(CtxtHandle*, ULONG, void*);
typedef SECURITY_STATUS (WINAPI *EncryptMessage_t)(CtxtHandle*, ULONG, SecBufferDesc*, ULONG);
typedef SECURITY_STATUS (WINAPI *DecryptMessage_t)(CtxtHandle*, SecBufferDesc*, ULONG, ULONG*);
typedef LONG (WINAPI *NCryptOpenStorageProvider_t)(ULONG_PTR*, const wchar_t*, DWORD);
typedef LONG (WINAPI *NCryptOpenKey_t)(ULONG_PTR, ULONG_PTR*, const wchar_t*, DWORD, DWORD);
typedef LONG (WINAPI *NCryptCreatePersistedKey_t)(ULONG_PTR, ULONG_PTR*, const wchar_t*, const wchar_t*, DWORD, DWORD);
typedef LONG (WINAPI *NCryptFinalizeKey_t)(ULONG_PTR, DWORD);
typedef BOOL (WINAPI *CryptAcquireContextW_t)(HCRYPTPROV*, wchar_t*, wchar_t*, DWORD, DWORD);
typedef BOOL (WINAPI *CryptGenKey_t)(HCRYPTPROV, ULONG, DWORD, HCRYPTKEY*);
typedef BOOL (WINAPI *CryptReleaseContext_t)(HCRYPTPROV, DWORD);
typedef BOOL (WINAPI *CertStrToNameW_t)(DWORD, wchar_t*, DWORD, void*, u8*, DWORD*, const wchar_t**);
typedef void* (WINAPI *CertCreateSelfSignCertificate_t)(HCRYPTPROV, CERT_NAME_BLOB*, DWORD, CRYPT_KEY_PROV_INFO*, CRYPT_ALGORITHM_IDENTIFIER*, void*, void*, void*);
typedef HCERTSTORE (WINAPI *CertOpenStore_t)(const char*, DWORD, HCRYPTPROV, DWORD, const void*);
typedef void* (WINAPI *CertFindCertificateInStore_t)(HCERTSTORE, DWORD, DWORD, DWORD, const void*, const void*);
typedef void* (WINAPI *CertAddCertificateContextToStore_t)(HCERTSTORE, void*, DWORD, void**);
typedef BOOL (WINAPI *CertCloseStore_t)(HCERTSTORE, DWORD);
typedef BOOL (WINAPI *CertGetCertificateContextProperty_t)(const void*, DWORD, void*, DWORD*);
typedef BOOL (WINAPI *CertFreeCertificateContext_t)(const void*);
typedef BOOL (WINAPI *CertDeleteCertificateFromStore_t)(const void*);
typedef LONG (WINAPI *CertVerifyTimeValidity_t)(void*, const void*);
struct CERT_EXTENSION_ { char* pszObjId; DWORD fCritical; DWORD pad; ULONG cbData; ULONG pad2; u8* pbData; };   // 32 bytes on x64
struct CERT_EXTENSIONS_ { DWORD cExtension; DWORD pad; CERT_EXTENSION_* rgExtension; };

static struct {
    AcquireCredentialsHandleW_t acquireCred; AcceptSecurityContext_t accept_; InitializeSecurityContextW_t initCtx; DeleteSecurityContext_t deleteCtx;
    FreeCredentialsHandle_t freeCred; FreeContextBuffer_t freeBuf; QueryContextAttributesW_t queryAttr;
    EncryptMessage_t encrypt_; DecryptMessage_t decrypt_;
    NCryptOpenStorageProvider_t ncOpenProv; NCryptOpenKey_t ncOpenKey; NCryptCreatePersistedKey_t ncCreateKey; NCryptFinalizeKey_t ncFinal;
    bool cng;   // the certificate is an ECDSA key in CNG (what TLS 1.3 needs); false = the older RSA key, TLS 1.2 only
    CryptAcquireContextW_t capiAcquire; CryptGenKey_t capiGenKey; CryptReleaseContext_t capiRelease;
    CertStrToNameW_t strToName; CertCreateSelfSignCertificate_t selfSign; CertOpenStore_t openStore;
    CertFindCertificateInStore_t findCert; CertAddCertificateContextToStore_t addCert; CertCloseStore_t closeStore;
    CertGetCertificateContextProperty_t certProp; CertFreeCertificateContext_t certFree; CertDeleteCertificateFromStore_t certDelete; CertVerifyTimeValidity_t certTime;
    char fp[72];   // this PC's certificate fingerprint (SHA-256, lowercase hex), for comparing with the one on screen
    int stage; long status; const char* missing; CredHandle serverCred; bool haveCred; CredHandle clientCred; bool haveClient; bool ok;
} T;

static bool tls_load_funcs() {
    HMODULE sec = tls_sysdll(L"secur32.dll"), crypt = tls_sysdll(L"crypt32.dll"), adv = tls_sysdll(L"advapi32.dll");
    T.acquireCred = tls_fn<AcquireCredentialsHandleW_t>(sec, "AcquireCredentialsHandleW");
    T.accept_ = tls_fn<AcceptSecurityContext_t>(sec, "AcceptSecurityContext");
    T.initCtx = tls_fn<InitializeSecurityContextW_t>(sec, "InitializeSecurityContextW");
    T.deleteCtx = tls_fn<DeleteSecurityContext_t>(sec, "DeleteSecurityContext");
    T.freeCred = tls_fn<FreeCredentialsHandle_t>(sec, "FreeCredentialsHandle");
    T.freeBuf = tls_fn<FreeContextBuffer_t>(sec, "FreeContextBuffer");
    T.queryAttr = tls_fn<QueryContextAttributesW_t>(sec, "QueryContextAttributesW");
    T.encrypt_ = tls_fn<EncryptMessage_t>(sec, "EncryptMessage");
    T.decrypt_ = tls_fn<DecryptMessage_t>(sec, "DecryptMessage");
    T.capiAcquire = tls_fn<CryptAcquireContextW_t>(adv, "CryptAcquireContextW");
    T.capiGenKey = tls_fn<CryptGenKey_t>(adv, "CryptGenKey");
    T.capiRelease = tls_fn<CryptReleaseContext_t>(adv, "CryptReleaseContext");
    T.strToName = tls_fn<CertStrToNameW_t>(crypt, "CertStrToNameW");
    T.selfSign = tls_fn<CertCreateSelfSignCertificate_t>(crypt, "CertCreateSelfSignCertificate");
    T.openStore = tls_fn<CertOpenStore_t>(crypt, "CertOpenStore");
    T.findCert = tls_fn<CertFindCertificateInStore_t>(crypt, "CertFindCertificateInStore");
    T.addCert = tls_fn<CertAddCertificateContextToStore_t>(crypt, "CertAddCertificateContextToStore");
    T.closeStore = tls_fn<CertCloseStore_t>(crypt, "CertCloseStore");
    T.certProp = tls_fn<CertGetCertificateContextProperty_t>(crypt, "CertGetCertificateContextProperty");
    T.certFree = tls_fn<CertFreeCertificateContext_t>(crypt, "CertFreeCertificateContext");
    T.certDelete = tls_fn<CertDeleteCertificateFromStore_t>(crypt, "CertDeleteCertificateFromStore");
    T.certTime = tls_fn<CertVerifyTimeValidity_t>(crypt, "CertVerifyTimeValidity");
    HMODULE nc = tls_sysdll(L"ncrypt.dll");   // optional: without it the RSA certificate and TLS 1.2 are used
    T.ncOpenProv = tls_fn<NCryptOpenStorageProvider_t>(nc, "NCryptOpenStorageProvider");
    T.ncOpenKey = tls_fn<NCryptOpenKey_t>(nc, "NCryptOpenKey");
    T.ncCreateKey = tls_fn<NCryptCreatePersistedKey_t>(nc, "NCryptCreatePersistedKey");
    T.ncFinal = tls_fn<NCryptFinalizeKey_t>(nc, "NCryptFinalizeKey");
    static const char* const nm[] = {"AcquireCredentialsHandleW", "AcceptSecurityContext", "InitializeSecurityContextW", "DeleteSecurityContext", "FreeCredentialsHandle", "FreeContextBuffer",
        "QueryContextAttributesW", "EncryptMessage", "DecryptMessage", "CryptAcquireContextW", "CryptGenKey", "CryptReleaseContext", "CertStrToNameW", "CertCreateSelfSignCertificate",
        "CertOpenStore", "CertFindCertificateInStore", "CertAddCertificateContextToStore", "CertCloseStore", "CertGetCertificateContextProperty", "CertFreeCertificateContext",
        "CertDeleteCertificateFromStore", "CertVerifyTimeValidity"};
    const void* have[] = {(void*)T.acquireCred, (void*)T.accept_, (void*)T.initCtx, (void*)T.deleteCtx, (void*)T.freeCred, (void*)T.freeBuf, (void*)T.queryAttr, (void*)T.encrypt_, (void*)T.decrypt_,
        (void*)T.capiAcquire, (void*)T.capiGenKey, (void*)T.capiRelease, (void*)T.strToName, (void*)T.selfSign, (void*)T.openStore, (void*)T.findCert, (void*)T.addCert, (void*)T.closeStore,
        (void*)T.certProp, (void*)T.certFree, (void*)T.certDelete, (void*)T.certTime};
    T.missing = 0;
    for (int i = 0; i < 22; i++) if (!have[i]) { T.missing = nm[i]; break; }
    return T.missing == 0;
}

// The certificate's SHA-256 (or, on a Windows without that property, SHA-1) as lowercase hex.
static bool tls_cert_fp(const void* cert, char* out, int cap) {
    u8 h[64]; DWORD n = sizeof h;
    if (!T.certProp(cert, 107 /* CERT_SHA256_HASH_PROP_ID */, h, &n)) { n = sizeof h; if (!T.certProp(cert, 3 /* CERT_SHA1_HASH_PROP_ID */, h, &n)) return false; }
    if ((int)n * 2 + 1 > cap) return false;
    for (DWORD i = 0; i < n; i++) { out[i * 2] = "0123456789abcdef"[h[i] >> 4]; out[i * 2 + 1] = "0123456789abcdef"[h[i] & 15]; }
    out[n * 2] = 0; return true;
}
static const char* tls_fingerprint() { return T.fp; }

// A CNG ECDSA P-256 key and certificate (CN=osovr-local-v3): TLS 1.3 can't sign with the older CryptoAPI RSA key.
// Returns the stored certificate or null (the caller then falls back to the RSA one and TLS 1.2).
static void* tls_make_cng_cert(HCERTSTORE store, wchar_t* container) {
    if (!T.ncOpenProv || !T.ncOpenKey || !T.ncCreateKey || !T.ncFinal) return 0;
    ULONG_PTR prov = 0, key = 0;
    static const wchar_t ksp[] = L"Microsoft Software Key Storage Provider";
    if (T.ncOpenProv(&prov, ksp, 0) != 0) return 0;
    if (T.ncOpenKey(prov, &key, container, 0, 0) != 0) {
        key = 0;   // not there yet: create it (not exportable, which is the default for this provider)
        if (T.ncCreateKey(prov, &key, L"ECDSA_P256", container, 0, 0) != 0 || T.ncFinal(key, 0) != 0) return 0;
    }
    u8 nameBuf[256]; DWORD nameLen = sizeof nameBuf; wchar_t subject[] = L"CN=osovr-local-v3";
    if (!T.strToName(X509_ASN_ENCODING, subject, 0, 0, nameBuf, &nameLen, 0)) return 0;
    CERT_NAME_BLOB nameBlob; nameBlob.cbData = nameLen; nameBlob.pbData = nameBuf;
    CRYPT_KEY_PROV_INFO pi; mem_zero(&pi, sizeof pi);
    pi.pwszContainerName = container; pi.pwszProvName = (wchar_t*)ksp; pi.dwProvType = 0; pi.dwKeySpec = 0;
    CRYPT_ALGORITHM_IDENTIFIER sigAlg; mem_zero(&sigAlg, sizeof sigAlg);
    char ecdsa256[] = "1.2.840.10045.4.3.2"; sigAlg.pszObjId = ecdsa256;
    static u8 bc[] = {0x30, 0x00};
    static u8 ku[] = {0x03, 0x02, 0x07, 0x80};   // digitalSignature
    static u8 eku[] = {0x30, 0x0A, 0x06, 0x08, 0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
    static char oBc[] = "2.5.29.19", oKu[] = "2.5.29.15", oEku[] = "2.5.29.37";
    CERT_EXTENSION_ ex[3]; mem_zero(ex, sizeof ex);
    ex[0].pszObjId = oBc; ex[0].fCritical = 1; ex[0].cbData = sizeof bc; ex[0].pbData = bc;
    ex[1].pszObjId = oKu; ex[1].fCritical = 1; ex[1].cbData = sizeof ku; ex[1].pbData = ku;
    ex[2].pszObjId = oEku; ex[2].fCritical = 0; ex[2].cbData = sizeof eku; ex[2].pbData = eku;
    CERT_EXTENSIONS_ exs; exs.cExtension = 3; exs.pad = 0; exs.rgExtension = ex;
    SYSTEMTIME endT; GetLocalTime(&endT); endT.wYear += 2; if (endT.wMonth == 2 && endT.wDay == 29) endT.wDay = 28;
    void* cert = T.selfSign((HCRYPTPROV)key, &nameBlob, 0, &pi, &sigAlg, 0, &endT, &exs);
    if (!cert) return 0;
    void* stored = 0; T.addCert(store, cert, CERT_STORE_ADD_REPLACE_EXISTING, &stored); if (stored) cert = stored;
    return cert;   // the key handle stays open for the life of the program, like the RSA path
}

// Finds OSOVR's self-signed certificate in the current user's own "MY" store, generating and persisting one under a
// fixed RSA key container the first time there isn't one yet (or when the stored one has expired). The key is not
// exportable, and the certificate says what it is for (a server, not a CA) and lasts two years. "v2" in the names is
// what makes an install made by an older version (exportable key, ten years) replace its certificate once.
// Returns an opaque CERT_CONTEXT* (never dereferenced here) or null on failure.
static void* tls_get_or_make_cert(bool fresh) {
    HCERTSTORE store = T.openStore((const char*)10 /* CERT_STORE_PROV_SYSTEM_W */, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER, L"MY");
    if (!store) return 0;
    // 1) the CNG (TLS 1.3 capable) certificate, 2) make one, 3) the older RSA one (TLS 1.2 only)
    void* found = T.findCert(store, X509_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, L"osovr-local-v3", 0);
    if (found && fresh) { T.certDelete(found); found = 0; }   // a retry after Windows refused the stored one: start over
    if (found) {
        void* info = *(void**)((u8*)found + 24);
        if (info && T.certTime(0, info) == 0) { T.closeStore(store, 0); T.cng = true; return found; }
        T.certDelete(found);
    }
    wchar_t cname[40]; { const wchar_t* b = L"osovr-tls-key-v3"; int k = 0; for (; b[k]; k++) cname[k] = b[k];
        if (fresh) { cname[k++] = L'r'; u32 t = (u32)GetTickCount64(); for (int i = 0; i < 6; i++) { cname[k++] = (wchar_t)(L'a' + (t & 15)); t >>= 4; } } cname[k] = 0; }
    { void* c = tls_make_cng_cert(store, cname); if (c) { T.closeStore(store, 0); T.cng = true; return c; } }
    found = T.findCert(store, X509_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, L"osovr-local-v2", 0);
    if (found && fresh) { T.certDelete(found); found = 0; }
    if (found) {
        void* info = *(void**)((u8*)found + 24);   // CERT_CONTEXT::pCertInfo (x64)
        if (info && T.certTime(0, info) == 0) { T.closeStore(store, 0); return found; }
        T.certDelete(found);   // expired: make a new one (this frees the context)
    }
    HCRYPTPROV prov = 0;
    wchar_t containerName[] = L"osovr-tls-key-v2";
    if (!T.capiAcquire(&prov, containerName, 0 /* default RSA provider */, PROV_RSA_AES, 0)) {
        if (!T.capiAcquire(&prov, containerName, 0, PROV_RSA_AES, CRYPT_NEWKEYSET)) { T.closeStore(store, 0); return 0; }
    }
    HCRYPTKEY key = 0;
    if (!T.capiGenKey(prov, AT_KEYEXCHANGE, (2048 << 16) /* not exportable */, &key)) { T.capiRelease(prov, 0); T.closeStore(store, 0); return 0; }
    u8 nameBuf[256]; DWORD nameLen = sizeof nameBuf;
    wchar_t subject[] = L"CN=osovr-local-v2";
    if (!T.strToName(X509_ASN_ENCODING, subject, 0, 0, nameBuf, &nameLen, 0)) { T.capiRelease(prov, 0); T.closeStore(store, 0); return 0; }
    CERT_NAME_BLOB nameBlob; nameBlob.cbData = nameLen; nameBlob.pbData = nameBuf;
    CRYPT_KEY_PROV_INFO provInfo; mem_zero(&provInfo, sizeof provInfo);
    provInfo.pwszContainerName = containerName; provInfo.pwszProvName = 0;
    provInfo.dwProvType = PROV_RSA_AES; provInfo.dwKeySpec = AT_KEYEXCHANGE;
    CRYPT_ALGORITHM_IDENTIFIER sigAlg; mem_zero(&sigAlg, sizeof sigAlg);
    char sha256rsa[] = "1.2.840.113549.1.1.11"; sigAlg.pszObjId = sha256rsa;
    // extensions: not a CA; key usage digitalSignature + keyEncipherment; extended key usage serverAuth
    static u8 bc[] = {0x30, 0x00};
    static u8 ku[] = {0x03, 0x02, 0x05, 0xA0};
    static u8 eku[] = {0x30, 0x0A, 0x06, 0x08, 0x2B, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
    static char oBc[] = "2.5.29.19", oKu[] = "2.5.29.15", oEku[] = "2.5.29.37";
    CERT_EXTENSION_ ex[3]; mem_zero(ex, sizeof ex);
    ex[0].pszObjId = oBc; ex[0].fCritical = 1; ex[0].cbData = sizeof bc; ex[0].pbData = bc;
    ex[1].pszObjId = oKu; ex[1].fCritical = 1; ex[1].cbData = sizeof ku; ex[1].pbData = ku;
    ex[2].pszObjId = oEku; ex[2].fCritical = 0; ex[2].cbData = sizeof eku; ex[2].pbData = eku;
    CERT_EXTENSIONS_ exs; exs.cExtension = 3; exs.pad = 0; exs.rgExtension = ex;
    SYSTEMTIME endT; GetLocalTime(&endT); endT.wYear += 2; if (endT.wMonth == 2 && endT.wDay == 29) endT.wDay = 28;
    void* cert = T.selfSign(prov, &nameBlob, 0, &provInfo, &sigAlg, 0, &endT, &exs);
    if (cert) { void* stored = 0; T.addCert(store, cert, CERT_STORE_ADD_REPLACE_EXISTING, &stored); if (stored) cert = stored; }
    T.closeStore(store, 0);
    return cert;   // hProv/hKey are intentionally left open: SChannel/CryptoAPI need the key container reachable
                   // for the lifetime of the credential, and the container itself persists under its fixed name.
}

// Called once, before the listening socket opens. On failure, remote monitoring does not start plaintext as a
// fallback — the whole point is that nothing goes out unencrypted, so a TLS setup failure is reported like any
// other startup failure instead.
static bool tls_server_try(bool fresh) {
    T.cng = false;
    void* cert = tls_get_or_make_cert(fresh);
    if (!cert) { T.stage = 2; return false; }
    SCHANNEL_CRED cred; mem_zero(&cred, sizeof cred);
    cred.dwVersion = SCHANNEL_CRED_VERSION; cred.cCreds = 1; cred.paCred = &cert;
    cred.grbitEnabledProtocols = SP_PROT_TLS1_2_SERVER;
    cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_USE_STRONG_CRYPTO;
    tls_cert_fp(cert, T.fp, sizeof T.fp);
    TimeStampW ts;
    SECURITY_STATUS r = -1;
    if (T.cng) {   // TLS 1.2 and 1.3 only (everything older switched off); a Windows without TLS 1.3 just speaks 1.2
        SCH_CREDENTIALS_ sc; TLS_PARAMETERS_ tp; mem_zero(&sc, sizeof sc); mem_zero(&tp, sizeof tp);
        tp.grbitDisabledProtocols = ~(DWORD)(SP_PROT_TLS1_2_SERVER | SP_PROT_TLS1_3_SERVER);
        sc.dwVersion = SCH_CREDENTIALS_VERSION_; sc.cCreds = 1; sc.paCred = &cert; sc.cTlsParameters = 1; sc.pTlsParameters = &tp;
        sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_USE_STRONG_CRYPTO;
        r = T.acquireCred(0, (wchar_t*)L"Schannel", SECPKG_CRED_INBOUND, 0, &sc, 0, 0, &T.serverCred, &ts);
    }
    if (r != SEC_E_OK_) r = T.acquireCred(0, (wchar_t*)L"Schannel", SECPKG_CRED_INBOUND, 0, &cred, 0, 0, &T.serverCred, &ts);
    T.status = (long)r; T.stage = 3;
    T.haveCred = r == SEC_E_OK_;
    return T.haveCred;
}
// Called once, before the listening socket opens. On failure, remote monitoring does not start plaintext as a
// fallback: the whole point is that nothing goes out unencrypted, so a TLS setup failure is reported like any
// other startup failure instead. If Windows refuses the stored certificate (its key was lost or reset), one new
// certificate is made and tried before giving up. tls_fail_step says where it stopped.
static bool tls_server_init() {
    if (T.haveCred) return true;
    T.stage = 0; T.status = 0;
    if (!tls_load_funcs()) { T.stage = 1; return false; }
    if (tls_server_try(false)) return true;
    return tls_server_try(true);
}
static void tls_fail_step(wchar_t* out, int cap) {
    WB w(out, cap);
    if (T.stage == 1) { w.s(L"a Windows security function is missing: "); if (T.missing) for (int i = 0; T.missing[i]; i++) w.c((wchar_t)T.missing[i]); }
    else if (T.stage == 2) w.s(L"couldn't make or open the certificate");
    else if (T.stage == 3) w.s(L"Windows refused the certificate (Schannel error 0x").hex((u32)T.status, 8).s(L")");
    else w.s(L"unknown step");
}

// ---------------------------------------------------------------- per-connection record layer
// Plain data, no constructor: this lives in a global array that's zero-initialized by the loader (this program
// has no CRT to run C++ static initializers), the same way the rest of this codebase avoids non-POD globals.
enum { TLS_RAW_CAP = 20000, TLS_PLAIN_CAP = 20000 };
struct TlsConn {
    CtxtHandle ctx; bool haveCtx, established, failed, client;
    u8 raw[TLS_RAW_CAP]; int rawN;
    u8 plain[TLS_PLAIN_CAP]; int plainN, plainPos;
    ULONG header, trailer, maxMsg;
};
static void tls_conn_reset(TlsConn& t) { mem_zero(&t, sizeof t); }

// One step of the handshake: reads whatever bytes are already on the socket, feeds them to AcceptSecurityContext,
// and writes out any token SChannel wants sent back. Returns 1 once the handshake is complete, 0 while it still
// needs more round trips, -1 on failure (caller drops the connection).
template <class RecvFn, class SendFn>
static int tls_accept_step(TlsConn& t, RecvFn recv_raw, SendFn send_raw) {
    if (t.failed) return -1;
    if (t.established) return 1;
    int got = recv_raw((char*)t.raw + t.rawN, TLS_RAW_CAP - t.rawN);
    if (got <= 0) { t.failed = true; return -1; }
    t.rawN += got;
    for (;;) {
        SecBuffer inBuf[2]; inBuf[0].BufferType = SECBUFFER_TOKEN; inBuf[0].pvBuffer = t.raw; inBuf[0].cbBuffer = (ULONG)t.rawN;
        inBuf[1].BufferType = SECBUFFER_EMPTY; inBuf[1].pvBuffer = 0; inBuf[1].cbBuffer = 0;
        SecBufferDesc inDesc{ SECBUFFER_VERSION, 2, inBuf };
        SecBuffer outBuf[1]; outBuf[0].BufferType = SECBUFFER_TOKEN; outBuf[0].pvBuffer = 0; outBuf[0].cbBuffer = 0;
        SecBufferDesc outDesc{ SECBUFFER_VERSION, 1, outBuf };
        ULONG ctxAttr = 0; TimeStampW ts;
        SECURITY_STATUS r = T.accept_(&T.serverCred, t.haveCtx ? &t.ctx : 0, &inDesc,
                                       ASC_REQ_SEQUENCE_DETECT | ASC_REQ_REPLAY_DETECT | ASC_REQ_CONFIDENTIALITY | ASC_REQ_EXTENDED_ERROR | ASC_REQ_ALLOCATE_MEMORY | ASC_REQ_STREAM,
                                       0, &t.ctx, &outDesc, &ctxAttr, &ts);
        t.haveCtx = true;
        if (outBuf[0].cbBuffer && outBuf[0].pvBuffer) { send_raw((const char*)outBuf[0].pvBuffer, (int)outBuf[0].cbBuffer); T.freeBuf(outBuf[0].pvBuffer); }
        if (r == (SECURITY_STATUS)SEC_E_INCOMPLETE_MESSAGE_) return 0;   // need more bytes from the socket first
        if (r != SEC_E_OK_ && r != SEC_I_CONTINUE_NEEDED) { t.failed = true; return -1; }
        // consume what SChannel used; keep any leftover (pipelined application data or the next handshake leg)
        int leftover = 0;
        for (int i = 0; i < 2; i++) if (inBuf[i].BufferType == SECBUFFER_EXTRA) leftover = (int)inBuf[i].cbBuffer;
        if (leftover > 0) mem_copy(t.raw, t.raw + (t.rawN - leftover), leftover);
        t.rawN = leftover;
        if (r == SEC_E_OK_) {
            SecPkgContext_StreamSizes sizes; mem_zero(&sizes, sizeof sizes);
            T.queryAttr(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
            t.header = sizes.cbHeader; t.trailer = sizes.cbTrailer; t.maxMsg = sizes.cbMaximumMessage;
            t.established = true;
            return 1;
        }
        if (t.rawN == 0) return 0;   // continue needed, nothing left to feed right now — wait for more bytes
    }
}

// Decrypts whatever ciphertext is already buffered and appends the plaintext; returns how much new plaintext
// landed in t.plain (0 if it needs more bytes from the socket, -1 on a fatal record error). It reads the socket at
// most once, and only when mayRecv says select() reported it readable: the sockets are blocking and one thread serves
// every connection, so a second read (half a record, or a spare connection that sent nothing after its handshake)
// would freeze the whole dashboard until that client sent more.
template <class RecvFn>
static int tls_pump_decrypt(TlsConn& t, RecvFn recv_raw, bool mayRecv = true) {
    int produced = 0;
    for (;;) {
        if (t.rawN > 0) {
            SecBuffer b[4]; b[0].BufferType = SECBUFFER_DATA; b[0].pvBuffer = t.raw; b[0].cbBuffer = (ULONG)t.rawN;
            b[1].BufferType = SECBUFFER_EMPTY; b[2].BufferType = SECBUFFER_EMPTY; b[3].BufferType = SECBUFFER_EMPTY;
            b[1].cbBuffer = b[2].cbBuffer = b[3].cbBuffer = 0; b[1].pvBuffer = b[2].pvBuffer = b[3].pvBuffer = 0;
            SecBufferDesc desc{ SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS r = T.decrypt_(&t.ctx, &desc, 0, 0);
            if (r == SEC_E_OK_) {
                int leftover = 0; const u8* extraPtr = 0;
                for (int i = 0; i < 4; i++) {
                    if (b[i].BufferType == SECBUFFER_DATA && b[i].pvBuffer && b[i].cbBuffer) {
                        int cap = TLS_PLAIN_CAP - t.plainN; int n = (int)b[i].cbBuffer; if (n > cap) n = cap;
                        if (n > 0) { mem_copy(t.plain + t.plainN, b[i].pvBuffer, n); t.plainN += n; produced += n; }
                    }
                    if (b[i].BufferType == SECBUFFER_EXTRA) { leftover = (int)b[i].cbBuffer; extraPtr = (const u8*)b[i].pvBuffer; }
                }
                if (leftover > 0 && extraPtr) { mem_copy(t.raw, extraPtr, leftover); t.rawN = leftover; continue; }   // another full record already buffered
                t.rawN = 0;
                if (produced > 0) break;
                continue;   // decrypted a record with no app data (e.g. a renegotiation alert) — try for more
            }
            // SEC_I_RENEGOTIATE: a TLS 1.3 server sends session tickets (and may send a key update) after the handshake; Schannel hands
            // them back this way. A client passes the message to InitializeSecurityContext to take it in and carries on with the bytes
            // that followed it. (Whatever that call answers is ignored: a ticket needs no reply, and if it did fail the next record fails
            // to decrypt and the connection is dropped, as before.) A server drops the connection, and the browser opens a new one.
            if (r == (SECURITY_STATUS)SEC_I_RENEGOTIATE_ && t.client) {
                int leftover = 0; const u8* extraPtr = 0; SecBuffer* msg = 0;
                for (int i = 0; i < 4; i++) {
                    if (b[i].BufferType == SECBUFFER_EXTRA) { leftover = (int)b[i].cbBuffer; extraPtr = (const u8*)b[i].pvBuffer; }
                    if (b[i].BufferType == SECBUFFER_DATA && b[i].pvBuffer && b[i].cbBuffer && !msg) msg = &b[i];
                }
                if (msg) {
                    SecBuffer ib[2]; ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = msg->pvBuffer; ib[0].cbBuffer = msg->cbBuffer;
                    ib[1].BufferType = SECBUFFER_EMPTY; ib[1].pvBuffer = 0; ib[1].cbBuffer = 0;
                    SecBufferDesc id{ SECBUFFER_VERSION, 2, ib };
                    SecBuffer ob; ob.BufferType = SECBUFFER_TOKEN; ob.pvBuffer = 0; ob.cbBuffer = 0;
                    SecBufferDesc od{ SECBUFFER_VERSION, 1, &ob };
                    ULONG attr = 0; TimeStampW ts;
                    T.initCtx(&T.clientCred, &t.ctx, (wchar_t*)L"osovr-local", TLS_ISC_FLAGS, 0, 0, &id, 0, 0, &od, &attr, &ts);
                    if (ob.pvBuffer) T.freeBuf(ob.pvBuffer);
                }
                if (leftover > 0 && extraPtr) { mem_copy(t.raw, extraPtr, leftover); t.rawN = leftover; continue; }
                t.rawN = 0;
                if (produced > 0) break;
                continue;
            }
            if (r == (SECURITY_STATUS)SEC_I_CONTEXT_EXPIRED) { t.failed = true; break; }
            if (r != (SECURITY_STATUS)SEC_E_INCOMPLETE_MESSAGE_) { t.failed = true; return -1; }
            // else: incomplete record, fall through and read more bytes below
        }
        if (produced > 0) break;   // hand back what's ready rather than blocking for more
        if (!mayRecv) break;       // the one read this call is allowed has been used: wait for select()
        mayRecv = false;
        if (t.rawN >= TLS_RAW_CAP) { t.failed = true; return -1; }   // a record bigger than TLS allows
        int got = recv_raw((char*)t.raw + t.rawN, TLS_RAW_CAP - t.rawN);
        if (got <= 0) return -1;
        t.rawN += got;
    }
    return produced;
}

// Encrypts and sends application data (chunked to the negotiated maximum record size).
template <class SendFn>
static void tls_write(TlsConn& t, const char* data, int n, SendFn send_raw) {
    if (t.failed || !t.established) return;
    u8 chunk[TLS_RAW_CAP];
    while (n > 0) {
        int take = (int)t.maxMsg; if (take <= 0 || take > TLS_RAW_CAP - (int)t.header - (int)t.trailer) take = TLS_RAW_CAP - (int)t.header - (int)t.trailer;
        if (take > n) take = n;
        mem_copy(chunk + t.header, data, take);
        SecBuffer b[3];
        b[0].BufferType = SECBUFFER_STREAM_HEADER; b[0].pvBuffer = chunk; b[0].cbBuffer = t.header;
        b[1].BufferType = SECBUFFER_DATA; b[1].pvBuffer = chunk + t.header; b[1].cbBuffer = (ULONG)take;
        b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = chunk + t.header + take; b[2].cbBuffer = t.trailer;
        SecBufferDesc desc{ SECBUFFER_VERSION, 3, b };
        if (T.encrypt_(&t.ctx, 0, &desc, 0) != SEC_E_OK_) { t.failed = true; return; }
        send_raw((const char*)chunk, (int)(b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer));
        data += take; n -= take;
    }
}
static void tls_close(TlsConn& t) { if (t.haveCtx) T.deleteCtx(&t.ctx); }

// ---------------------------------------------------------------- client side (one PC pulling a file from another)
// The other PC's certificate is the self-signed one OSOVR made for it, so there is no authority to check it against;
// like the phone's browser after its one-time "proceed anyway", this accepts it, and the other PC's access key (sent
// inside the encrypted connection) is what proves the request is allowed. Everything after the handshake reuses
// tls_pump_decrypt and tls_write above. Blocking sockets: this runs on its own thread, never the server's.
static bool tls_client_init() {
    if (T.haveClient) return true;
    if (!T.initCtx && !tls_load_funcs()) return false;
    SCHANNEL_CRED cred; mem_zero(&cred, sizeof cred);
    cred.dwVersion = SCHANNEL_CRED_VERSION;
    cred.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;
    cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_USE_STRONG_CRYPTO;
    TimeStampW ts;
    SECURITY_STATUS r = -1;
    {   // TLS 1.2 and 1.3 only, like the server side; a Windows without TLS 1.3 (no SCH_CREDENTIALS) falls through to the 1.2 credential below
        SCH_CREDENTIALS_ sc; TLS_PARAMETERS_ tp; mem_zero(&sc, sizeof sc); mem_zero(&tp, sizeof tp);
        tp.grbitDisabledProtocols = ~(DWORD)(SP_PROT_TLS1_2_CLIENT | SP_PROT_TLS1_3_CLIENT);
        sc.dwVersion = SCH_CREDENTIALS_VERSION_; sc.cTlsParameters = 1; sc.pTlsParameters = &tp;
        sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_USE_STRONG_CRYPTO;
        r = T.acquireCred(0, (wchar_t*)L"Schannel", SECPKG_CRED_OUTBOUND, 0, &sc, 0, 0, &T.clientCred, &ts);
    }
    if (r != SEC_E_OK_) r = T.acquireCred(0, (wchar_t*)L"Schannel", SECPKG_CRED_OUTBOUND, 0, &cred, 0, 0, &T.clientCred, &ts);
    T.haveClient = r == SEC_E_OK_;
    return T.haveClient;
}
// The whole handshake. Returns true once the connection is established.
template <class RecvFn, class SendFn>
static bool tls_connect(TlsConn& t, RecvFn recv_raw, SendFn send_raw, const char* expectFp) {
    if (!tls_client_init()) return false;
    const ULONG flags = TLS_ISC_FLAGS; t.client = true;
    wchar_t* target = (wchar_t*)L"osovr-local";
    {
        SecBuffer ob; ob.BufferType = SECBUFFER_TOKEN; ob.pvBuffer = 0; ob.cbBuffer = 0;
        SecBufferDesc od{ SECBUFFER_VERSION, 1, &ob };
        ULONG attr = 0; TimeStampW ts;
        SECURITY_STATUS r = T.initCtx(&T.clientCred, 0, target, flags, 0, 0, 0, 0, &t.ctx, &od, &attr, &ts);
        if (r != SEC_I_CONTINUE_NEEDED) return false;
        t.haveCtx = true;
        if (ob.pvBuffer && ob.cbBuffer) { send_raw((const char*)ob.pvBuffer, (int)ob.cbBuffer); T.freeBuf(ob.pvBuffer); }
    }
    bool needRead = true;
    for (int rounds = 0; rounds < 40; rounds++) {
        if (needRead) {
            if (t.rawN >= TLS_RAW_CAP) return false;
            int got = recv_raw((char*)t.raw + t.rawN, TLS_RAW_CAP - t.rawN);
            if (got <= 0) return false;
            t.rawN += got;
        }
        needRead = true;
        SecBuffer ib[2]; ib[0].BufferType = SECBUFFER_TOKEN; ib[0].pvBuffer = t.raw; ib[0].cbBuffer = (ULONG)t.rawN;
        ib[1].BufferType = SECBUFFER_EMPTY; ib[1].pvBuffer = 0; ib[1].cbBuffer = 0;
        SecBufferDesc id{ SECBUFFER_VERSION, 2, ib };
        SecBuffer ob; ob.BufferType = SECBUFFER_TOKEN; ob.pvBuffer = 0; ob.cbBuffer = 0;
        SecBufferDesc od{ SECBUFFER_VERSION, 1, &ob };
        ULONG attr = 0; TimeStampW ts;
        SECURITY_STATUS r = T.initCtx(&T.clientCred, &t.ctx, target, flags, 0, 0, &id, 0, 0, &od, &attr, &ts);
        if (ob.pvBuffer && ob.cbBuffer) { send_raw((const char*)ob.pvBuffer, (int)ob.cbBuffer); T.freeBuf(ob.pvBuffer); }
        if (r == (SECURITY_STATUS)SEC_E_INCOMPLETE_MESSAGE_) continue;   // the server's reply isn't all here yet
        if (r != SEC_E_OK_ && r != SEC_I_CONTINUE_NEEDED) return false;
        int leftover = 0;
        for (int i = 0; i < 2; i++) if (ib[i].BufferType == SECBUFFER_EXTRA) leftover = (int)ib[i].cbBuffer;
        if (leftover > 0) mem_copy(t.raw, t.raw + (t.rawN - leftover), leftover);
        t.rawN = leftover;
        if (r == SEC_E_OK_) {
            SecPkgContext_StreamSizes sizes; mem_zero(&sizes, sizeof sizes);
            T.queryAttr(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
            t.header = sizes.cbHeader; t.trailer = sizes.cbTrailer; t.maxMsg = sizes.cbMaximumMessage;
            t.established = true;
            // The certificate is self-signed, so there is no authority to ask. What was agreed when the two PCs were paired is
            // its fingerprint: the connection is only kept if the certificate the other side just showed has exactly that.
            const void* rc = 0;
            if (!expectFp || !expectFp[0] || T.queryAttr(&t.ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &rc) != SEC_E_OK_ || !rc) return false;
            char got[72]; bool same = tls_cert_fp(rc, got, sizeof got);
            T.certFree(rc);
            if (!same) return false;
            for (int i = 0; ; i++) { char a = got[i], b = expectFp[i]; if (b >= 'A' && b <= 'F') b += 32; if (a != b) return false; if (!a) break; }
            return true;
        }
        if (leftover > 0) needRead = false;   // the next leg of the handshake is already here
    }
    return false;
}
#endif   // NFT_TLS_STUB
