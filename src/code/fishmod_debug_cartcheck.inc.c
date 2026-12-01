/*
 * The cart read back by the console (FISHMOD_CARTCHECK; the hw_cartcheck script, fishmod/docs/hw-suite.md): the whole
 * ROM read over the cart bus, as the game reads its files, again and again, a sum of each pass sent over USB
 * (FISHMOD-CART lines) and shown on screen. Every pass should give the same sum, and the sum the PC gets from the ROM
 * file (fishmod/tools/cartsum.py). A pass that differs is the console reading the cart wrong (its seating, its
 * contacts, the cart's memory): what crumples Link or hangs the RCP in a build that runs clean elsewhere.
 */
#ifdef FISHMOD_CARTCHECK
#ifndef FISHMOD_CARTCHECK_PASSES
#define FISHMOD_CARTCHECK_PASSES 30
#endif
#define CARTCHECK_CHUNK 0x40000 // read a frame (about 50 ms of the cart bus)
#define CARTCHECK_BYTES 0x2000000 // (the first 32 MB: every build's ROM is at least that)

static u32 sCartBuf[CARTCHECK_CHUNK / 4] __attribute__((aligned(16)));

/** A stretch of the ROM read straight off the cart bus (the PI's DMA, as the game's own loads are). */
static void CartCheck_Read(void* buf, u32 rom, u32 size) {
    extern OSPiHandle* gCartHandle;
    static OSMesgQueue sQueue;
    static OSMesg sMsg;
    static OSIoMesg sIo;
    static s32 sInit;
    OSMesg msg;

    if (!sInit) {
        sInit = true;
        osCreateMesgQueue(&sQueue, &sMsg, 1);
    }
    osInvalDCache(buf, size);
    sIo.hdr.pri = OS_MESG_PRI_NORMAL;
    sIo.hdr.retQueue = &sQueue;
    sIo.dramAddr = buf;
    sIo.devAddr = rom;
    sIo.size = size;
    osEPiStartDma(gCartHandle, &sIo, OS_READ);
    osRecvMesg(&sQueue, &msg, OS_MESG_BLOCK);
}

static void CartCheck_Frame(void) {
    static u32 sAt;
    static u32 sSum;
    static u32 sPass;
    static u32 sFirst;
    static u32 sBad;
    static s32 sOver;
    extern s32 gFishmodBenchDone;
    char line[96];
    u32 i;
    u32 sum = sSum;

    if (sOver) {
        return;
    }
    CartCheck_Read(sCartBuf, sAt, CARTCHECK_CHUNK);
    for (i = 0; i < CARTCHECK_CHUNK / 4; i++) {
        sum = ((sum << 1) | (sum >> 31)) ^ sCartBuf[i]; // (every bit of every word counts, and where it was)
    }
    sSum = sum;
    sAt += CARTCHECK_CHUNK;
    if (sAt < CARTCHECK_BYTES) {
        return;
    }
    if (sPass == 0) {
        sFirst = sum;
    } else if (sum != sFirst) {
        sBad++;
    }
    sPass++;
    sprintf(line, "FISHMOD-CART pass %u sum %08X %s\n", sPass, sum, (sum == sFirst) ? "same" : "DIFFERS");
    Sc64_UsbText(line);
    Fishmod_DebugPrintf(3, "CART pass %u/%u sum %08X", sPass, FISHMOD_CARTCHECK_PASSES, sum);
    Fishmod_DebugPrintf(4, "%u passes differ from the first (%08X)", sBad, sFirst);
    sAt = 0;
    sSum = 0;
    if (sPass >= FISHMOD_CARTCHECK_PASSES) {
        sprintf(line, "FISHMOD-CART done: %u passes, %u differ, first %08X\n", sPass, sBad, sFirst);
        Sc64_UsbText(line);
        sOver = true;
        gFishmodBenchDone = true; // (the frame log's last counts, then FISHMOD-DONE)
    }
}
#endif
