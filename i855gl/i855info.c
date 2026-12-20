#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "../i855kmdod/i855_esc.h"
typedef LONG NTSTATUS;
typedef UINT D3DKMT_HANDLE;
typedef struct { HDC hDc; D3DKMT_HANDLE hAdapter; LUID AdapterLuid; UINT VidPnSourceId; } D3DKMT_OPENADAPTERFROMHDC;
typedef struct { D3DKMT_HANDLE hAdapter; } D3DKMT_CLOSEADAPTER;
typedef struct { D3DKMT_HANDLE hAdapter; D3DKMT_HANDLE hDevice; UINT Type; UINT Flags; VOID* pPrivateDriverData; UINT PrivateDriverDataSize; D3DKMT_HANDLE hContext; } D3DKMT_ESCAPE;
typedef NTSTATUS (APIENTRY *PFN_OA)(D3DKMT_OPENADAPTERFROMHDC*);
typedef NTSTATUS (APIENTRY *PFN_CA)(D3DKMT_CLOSEADAPTER*);
typedef NTSTATUS (APIENTRY *PFN_ES)(D3DKMT_ESCAPE*);
int main(int argc, char** argv) {
    HMODULE g = GetModuleHandleA("gdi32.dll");
    PFN_OA oa = (PFN_OA)GetProcAddress(g, "D3DKMTOpenAdapterFromHdc");
    PFN_CA ca = (PFN_CA)GetProcAddress(g, "D3DKMTCloseAdapter");
    PFN_ES es = (PFN_ES)GetProcAddress(g, "D3DKMTEscape");
    DISPLAY_DEVICEA dd;
    char devName[64] = "\\\\.\\DISPLAY1";
    ZeroMemory(&dd, sizeof(dd)); dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &dd, 0); ++i) {
        if ((dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && dd.DeviceName[0]) {
            lstrcpynA(devName, dd.DeviceName, sizeof(devName));
            break;
        }
    }
    HDC hdc = CreateDCA(devName, NULL, NULL, NULL);
    D3DKMT_OPENADAPTERFROMHDC o = { hdc, 0, {0,0}, 0 };
    if (oa(&o) != 0) { printf("OA FAIL (%s)\n", devName); return 1; }
    if (argc > 1 && strcmp(argv[1], "--reset") == 0) {
        I855_ESC_HDR r = { I855_ESC_MAGIC, I855_ESC_VERSION, I855_ESC_RESET_RING, 0 };
        D3DKMT_ESCAPE re = { o.hAdapter, 0, 0, 0, &r, sizeof(r), 0 };
        es(&re);
        printf("RESET status=%lu\n", r.Status);
        /* Test 1-batch MI_NOOP fence */
        unsigned char buf[sizeof(I855_ESC_EXEC) + 8] = {0};
        I855_ESC_EXEC* ex = (I855_ESC_EXEC*)buf;
        ex->Hdr.Magic = I855_ESC_MAGIC; ex->Hdr.Version = I855_ESC_VERSION;
        ex->Hdr.Op = I855_ESC_EXEC_RING; ex->NumDwords = 2; ex->Flags = I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE;
        D3DKMT_ESCAPE ee = { o.hAdapter, 0, 0, 0, buf, sizeof(buf), 0 };
        es(&ee);
        printf("NOOP_TEST status=%lu seq=%lu/%lu head=0x%08lX tail=0x%08lX instdone=0x%08lX eir=0x%08lX esr=0x%08lX\n",
               ex->Hdr.Status, ex->CompletedSeqno, ex->Seqno, ex->PrbHead, ex->PrbTail, ex->InstDone, ex->Eir, ex->Esr);
    }
    if (argc > 1 && strcmp(argv[1], "--dump") == 0) {
        I855_ESC_DUMP_RING_REQ dr = {0};
        dr.Hdr.Magic = I855_ESC_MAGIC; dr.Hdr.Version = I855_ESC_VERSION; dr.Hdr.Op = I855_ESC_DUMP_RING;
        D3DKMT_ESCAPE de = { o.hAdapter, 0, 0, 0, &dr, sizeof(dr), 0 };
        es(&de);
        printf("DUMP status=%lu HEAD=0x%08lX TAIL=0x%08lX INSTDONE=0x%08lX EIR=0x%08lX ESR=0x%08lX IPEIR=0x%08lX IPEHR=0x%08lX\n",
               dr.Hdr.Status, dr.PrbHead, dr.PrbTail, dr.InstDone, dr.Eir, dr.Esr, dr.Ipeir, dr.Ipehr);
        printf("RING_DUMP start=0x%05lX (HEAD=0x%05lX):\n", dr.StartByteOff, dr.PrbHead & 0x1FFFFu);
        for (int i = 0; i < 64; ++i) {
            unsigned long off = (dr.StartByteOff + (unsigned long)i * 4u) & 0x1FFFFu;
            printf("  %s0x%05lX: 0x%08lX%s",
                   (off == (dr.PrbHead & 0x1FFFFu)) ? ">>" : "  ",
                   off, dr.Dwords[i], ((i & 3) == 3) ? "\n" : "");
        }
    }
    I855_ESC_INFO info = {0};
    info.Hdr.Magic = I855_ESC_MAGIC; info.Hdr.Version = I855_ESC_VERSION; info.Hdr.Op = I855_ESC_GET_INFO;
    D3DKMT_ESCAPE e = { o.hAdapter, 0, 0, 0, &info, sizeof(info), 0 };
    es(&e);
    printf("RingReady=%lu OverlayReady=%lu HEAD=0x%08lX TAIL=0x%08lX INSTDONE=0x%08lX\n",
           info.RingReady, info.OverlayReady, info.PrbHead, info.PrbTail, info.InstDone);
    printf("EIR=0x%08lX ESR=0x%08lX IPEIR=0x%08lX IPEHR=0x%08lX DOVSTA=0x%08lX\n",
           info.Eir, info.Esr, info.Ipeir, info.Ipehr, info.Dovsta);
    printf("ActiveBOs=%lu FreeGtt=%lu/%lu Batches=%lu Seq=%lu/%lu VSync=%lu\n",
           info.ActiveBoCount, info.FreeDynGttPages, info.TotalDynGttPages,
           info.SubmittedBatches, info.CompletedSeqno, info.LastSeqno, info.VSyncIrqCount);
    D3DKMT_CLOSEADAPTER c = { o.hAdapter }; ca(&c); DeleteDC(hdc);
    return 0;
}
