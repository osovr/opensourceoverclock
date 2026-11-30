// Storage drives: every internal and external disk Windows sees (NVMe, SATA, USB, SD), what each drive says
// about itself, its health and temperature, its partitions and volumes, and live read/write activity.
// All drive I/O runs on one background thread (storage_win.cpp); the decoding is in storparse.h.
#pragma once
#include "util.h"

enum { SD_MAX = 16, SV_MAX = 26, SP_MAX = 24, SA_MAX = 30, ST_SENS = 8, SH_HIST = 60 };
enum { SH_UNKNOWN, SH_GOOD, SH_CAUTION, SH_BAD };                    // health verdict
enum { SHS_NONE, SHS_NVME, SHS_SMART };                              // where the health readings came from
enum { SST_STARTING, SST_OK, SST_FAILED };

// One SMART attribute (ATA SMART READ DATA, 12 bytes per entry), with its threshold when that was readable.
struct StorAttr { u8 id, cur, worst, thresh; u16 flags; u8 raw[6]; };

struct StorPart {
    u32 number; u64 offset, length;
    bool gpt; u8 mbrType; u8 gptType[16];        // partition type: MBR byte or GPT type GUID (on-disk byte order)
    wchar_t name[37];                            // GPT partition name
    wchar_t letter;                              // drive letter of the volume on it, 0 if none
};

struct StorVol {
    wchar_t letter; wchar_t label[34]; wchar_t fs[16];
    bool readable;                               // file system info could be read (not locked or unformatted)
    u64 total, free; u32 serial;
    int disk[4]; u64 diskOff[4]; int diskN;      // the disks (and offsets) the volume lives on
    bool windows;                                // holds the Windows folder
};

struct StorDisk {
    int num;                                     // \\.\PhysicalDriveN
    u32 sig;                                     // identity hash: notices a different drive taking the number
    // identity: Windows' storage descriptor, replaced by the drive's own identify data when that was readable
    wchar_t model[64], vendor[24], serial[48], firmware[24];
    int bus;                                     // STORAGE_BUS_TYPE
    bool removableMedia, hotplug, external;
    int medium;                                  // medium product type (SD, CFast...), 0 not indicated
    u64 size; u32 logSector, physSector;
    int seekPenalty, trim, wcache;               // 1 yes, 0 no, -1 unknown
    int partStyle, partN, partTotal;             // 0 MBR, 1 GPT, 2 raw, -1 unknown
    StorPart part[SP_MAX];
    // interface
    int pcieGen, pcieWidth, pcieMaxGen, pcieMaxWidth;     // 0 unknown
    int sataCur, sataMax;                        // 1 = 1.5, 2 = 3.0, 3 = 6.0 Gb/s; 0 unknown
    u16 ataWord222, ataWord80;                   // transport and ATA standard versions (identify words)
    int rpm;                                     // 1 solid state, >1 spinning at that speed, 0 unknown
    int formFactor;                              // identify word 168 bits 0-3
    int ncq, smartOn;                            // 1 yes, 0 no, -1 unknown
    bool ataId;                                  // ATA identify data was read
    wchar_t usbBridge[16]; bool uas;             // USB: bridge chip VID:PID, UAS driver in use
    wchar_t innerModel[44], innerSerial[24];     // USB: the drive inside the enclosure, when it answered
    // NVMe controller
    bool nvmeId; u16 pciVid, pciSsvid; u32 nvmeVer, nsCount; int wcTempC, ccTempC; u64 nvmCap;
    // health, re-read every few seconds while shown
    bool asleep;                                 // a spun-down hard drive: not woken just to read it
    int healthSrc, health;                       // SHS_*, SH_*
    wchar_t healthWhy[200];
    bool tempOk; int tempC, tempWarnC, tempCritC; int sensN; int sensC[ST_SENS];
    int life; bool lifeEstimate; int lifeAttr;   // percent left (-1 unknown); estimated from SMART attribute lifeAttr
    i64 powerOnHours, powerCycles, unsafeShutdowns, mediaErrors, errLog;   // -1 unknown
    bool rwOk; u64 bytesRead, bytesWritten;      // lifetime host reads and writes (NVMe)
    u8 critWarn, spare, spareThresh, pctUsed; u32 warnTempMin, critTempMin;   // NVMe health log
    i64 realloc, pending, uncorrectable, crcErrors;   // SATA, -1 unknown
    int attrN; StorAttr attr[SA_MAX]; bool haveThresh, predictOk, predictFail;   // predictOk: Windows' failure prediction was read
    bool moreAsAdmin;                            // reading as administrator would add details
    // activity, sampled every second while shown
    bool perfOk; double rdBps, wrBps, rdIops, wrIops, activePct, respMs; u32 queue;
    float histR[SH_HIST], histW[SH_HIST]; int histN;   // read and write bytes/s, oldest first
};

struct StorInfo {
    int state;
    int diskN; StorDisk disk[SD_MAX];
    int volN; StorVol vol[SV_MAX];
    int emptySlots;                              // card reader slots and drives with no medium in them
    bool elevated;
    u64 seq;                                     // bumps on every publish
};

// UI thread. want: keep reading (starts the worker the first time). elevated: this process is an administrator.
void storage_poll(bool want, bool elevated);
// Copies the latest snapshot into out when it is newer than out.seq. Returns true if it copied.
bool storage_get(StorInfo& out);
// A device arrived or left (WM_DEVICECHANGE): look for added and removed drives right away.
void storage_rescan();
// Exit: stops the worker.
void storage_stop();
