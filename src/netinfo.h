// Network adapters: every Wi-Fi, Ethernet, mobile, Bluetooth and virtual adapter Windows has, with its
// addresses, gateway and DNS servers, Wi-Fi link details, live traffic and error counters, the network it is
// on, its driver and the driver's advanced settings. Read on one background thread (net_win.cpp); decoding
// is in netparse.h.
#pragma once
#include "util.h"

enum { NA_MAX = 12, NIP_MAX = 10, NDNS_MAX = 4, NGW_MAX = 2, NADV_MAX = 48, NH_HIST = 60, NP_HIST = 20 };
enum { NS_STARTING, NS_OK, NS_FAILED };

struct NetIp {
    wchar_t addr[46]; u8 raw[16]; bool v6; int prefix, kind;   // kind: NK_* (netparse.h)
    int origin, suffix, dad;                 // IP_PREFIX_ORIGIN, IP_SUFFIX_ORIGIN, IP_DAD_STATE
    u32 validSec, prefSec;                   // lifetimes, 0xFFFFFFFF = forever
};
struct NetAdv { wchar_t name[40], value[40]; };   // one of the driver's advanced settings, as Device Manager shows it

struct NetAdapter {
    u64 luid; u32 ifIndex; u8 guid[16]; wchar_t guidStr[40];
    wchar_t alias[64], desc[96];             // "Wi-Fi", "Intel(R) Wi-Fi 6E AX211 160MHz"
    u32 ifType, medium, tunnelType;          // IF_TYPE_*, NDIS_PHYSICAL_MEDIUM, TUNNEL_TYPE
    bool hardware, connectorPresent, notAuthenticated, paused, lowPower;
    int oper, admin, media;                  // IF_OPER_STATUS, NET_IF_ADMIN_STATUS, NET_IF_MEDIA_CONNECT_STATE
    u8 mac[8], permMac[8]; int macLen, permMacLen;
    u32 mtu; u64 txSpeed, rxSpeed;           // link speed, bits per second
    // IP configuration
    bool dhcp, ipv4On, ipv6On;
    NetIp ip[NIP_MAX]; int ipN;
    wchar_t gw[NGW_MAX][46]; int gwN; u32 gw4; bool gw4Ok;   // gw4: the first IPv4 gateway, network byte order
    wchar_t dns[NDNS_MAX][46]; int dnsN;
    wchar_t dhcpServer[46], dnsSuffix[64];
    u32 ipv4Metric, ipv6Metric;
    // the network it's on (Network List Manager)
    bool nlmOk; wchar_t netName[64]; int category; u32 connectivity;   // category: 0 public, 1 private, 2 domain; NLM_CONNECTIVITY flags
    // traffic since the adapter started
    u64 inOctets, outOctets, inUcast, inNUcast, outUcast, outNUcast, inDiscards, inErrors, outDiscards, outErrors, inUnknown;
    bool rateOk; double rxBps, txBps;        // bytes per second
    float histR[NH_HIST], histT[NH_HIST]; int histN;   // oldest first
    u64 cntTick;                             // GetTickCount64 of the last counter read
    // round trip to the default gateway (IPv4)
    bool pingTried, pingOk; int pingMs, pingSent, pingLost;   // pingMs: the last reply
    short pingHist[NP_HIST]; int pingHistN;  // the last replies, oldest first, -1 = no reply
    // Wi-Fi (wlanapi)
    bool wifi, wlanConn, wlanDenied;         // wlanDenied: Windows withheld the connection details (location access off)
    wchar_t ssid[34], profile[64]; u8 bssid[6]; bool bssidOk;
    int phy, signal, rssi, auth, cipher; bool rssiOk, oneX;
    u32 rxKbps, txKbps; int channel; u32 freqKHz;
    // driver (registry: the adapter's class key) and its advanced settings
    bool drvTried, drvOk; wchar_t drvDesc[96], drvVersion[32], drvDate[16], drvProvider[48], deviceId[80];
    NetAdv adv[NADV_MAX]; int advN;
};

struct NetInfo {
    int state; u64 seq;
    int n; NetAdapter a[NA_MAX];
    int hidden;                              // adapters left out of the list (more than NA_MAX)
    bool wlanApi;                            // the Wi-Fi service answered
};

// UI thread. level 0: nothing needed; 1: adapters, traffic and Wi-Fi signal (the Sensors tab); 2: everything,
// including the gateway ping, the network's name and the driver (the Network tab). Starts the worker the first time.
void net_poll(int level);
// Copies the latest results into out when newer than out.seq. Returns true if it copied.
bool net_get(NetInfo& out);
void net_refresh();
void net_stop();
