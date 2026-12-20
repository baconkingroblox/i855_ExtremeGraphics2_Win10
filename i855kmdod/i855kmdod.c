/*
 * i855kmdod.c — Custom Intel 855GM / 852GM WDDM 1.3 Kernel-Mode Display-Only Driver
 * Target: Toshiba Satellite SL10-117 (PCI\VEN_8086&DEV_3582&CC_0300) on Windows 10 1507 x86
 *
 * v1.2 Features:
 *   1. Native 1024x768x32 scanout on active BIOS Pipe B + Plane B (BAR0 @ 0xE8000000)
 *   2. PAT Write-Combining (MmWriteCombined) on BAR0 framebuffer
 *   3. Real Hardware VSync (Pipe B VBlank IRQ on GSI 16 + PIPEBDSL scanline counter)
 *   4. Multi-resolution support: 1024x768 (native), 800x600, and 640x480 (Stretched & Centered)
 *   5. Real LVDS panel power-off / power-on via Intel 855GM sequencer (PP_CONTROL / PP_STATUS / LVDS)
 *   6. Pipe B 64x64 ARGB hardware mouse cursor (CURBCNTR / CURBBASE / CURBPOS) with hotspot scaling
 *   7. 855GM Primary Ring Buffer 0 (PRB0), 96 MB Dynamic GTT Allocator, & DxgkDdiEscape 2D/3D GPU Engine
 *   8. Full SystemDisplayEnable / SystemDisplayWrite BSOD display support & clean POST handoff
 */

#define DXGKDDI_INTERFACE_VERSION DXGKDDI_INTERFACE_VERSION_WDDM1_3

#include <ntddk.h>
#include <windef.h>
#include <dispmprt.h>
#include "i855_esc.h"

#define I855_TAG '558I'

/* Intel 855GM (Gen 2) MMIO register offsets (BAR1, 512 KB) */
#define I855_REG_HIC            0x00070u  /* 855GM Host Interface Control (bit 31 = flush) */
#define I855_HIC_FLUSH_BIT      (1u << 31)
#define I855_REG_PGETBL_CTL     0x02020u  /* Page Table (GTT) Control */
#define I855_REG_PGETBL_ER      0x02024u  /* Page Table Error */
#define I855_REG_PRB0_TAIL      0x02030u  /* Primary Ring Buffer 0 Tail */
#define I855_REG_PRB0_HEAD      0x02034u  /* Primary Ring Buffer 0 Head */
#define I855_REG_PRB0_START     0x02038u  /* Primary Ring Buffer 0 GTT Start */
#define I855_REG_PRB0_CTL       0x0203Cu  /* Primary Ring Buffer 0 Control */
#define I855_REG_HWS_PGA        0x02080u  /* Hardware Status Page Physical Address */
#define I855_REG_IPEIR          0x02088u  /* Instruction Parser Error Identification */
#define I855_REG_IPEHR          0x0208Cu  /* Instruction Parser Error Header */
#define I855_REG_INSTDONE       0x02090u  /* Instruction Parser / Engine Idle Status */
#define I855_REG_HWSTAM         0x02098u  /* Hardware Status Mask */
#define I855_REG_MI_MODE        0x0209Cu  /* Memory Interface Mode (STOP_RING=bit8, MODE_IDLE=bit9) */
#define I855_REG_GEN2_IER       0x020A0u  /* Interrupt Enable Register */
#define I855_REG_GEN2_IIR       0x020A4u  /* Interrupt Identity Register (W1C) */
#define I855_REG_GEN2_IMR       0x020A8u  /* Interrupt Mask Register (1=masked) */
#define I855_REG_GEN2_ISR       0x020ACu  /* Interrupt Status Register */
#define I855_REG_EIR            0x020B0u  /* Error Identity Register */
#define I855_REG_EMR            0x020B4u  /* Error Mask Register */
#define I855_REG_ESR            0x020B8u  /* Error Status Register */
#define I855_REG_GTT_BASE       0x10000u  /* Gen 2 Write-Only GTT PTEs (32768 x 4B = 128KB) */
#define I855_REG_DOVSTA         0x30008u  /* Display Overlay Status (bit 17 = underrun) */

/* Dynamic GTT Aperture layout (0..32MB = BIOS stolen/FB untouched; 32..128MB = dynamic) */
#define I855_GTT_TOTAL_PAGES    32768u    /* 128 MB aperture */
#define I855_GTT_RING_PAGE      8192u     /* 0x02000000: 128 KB PRB0 ring (32 pages) */
#define I855_RING_PAGES         32u
#define I855_RING_SIZE          (I855_RING_PAGES * 4096u) /* 131072 bytes */
#define I855_RING_MASK          (I855_RING_SIZE - 1u)
#define I855_RING_HEAD_MASK     0x001FFFFCu
#define I855_GTT_HWS_PAGE       8240u     /* 0x02030000: 4 KB HWS mirror */
#define I855_GTT_SCRATCH_PAGE   8241u     /* 0x02031000: 4 KB dummy scratch */
#define I855_GTT_DYN_START      8256u     /* 0x02040000: start of dynamic BO pool */
#define I855_GTT_DYN_PAGES      (I855_GTT_TOTAL_PAGES - I855_GTT_DYN_START) /* 24512 pages = 95.75 MB */
#define I855_GTT_BITMAP_BYTES   ((I855_GTT_DYN_PAGES + 7u) / 8u)
#define I855_HWS_SEQNO_DWORD    0x20u     /* Byte offset 0x80 in HWS page */
#define I855_HWS_SCRATCH_DWORD  0x21u     /* Byte offset 0x84 in HWS page (Gen 2 flush breadcrumb) */

/* Gen 2 MI, Overlay & 2D BLT command packets */
#define I855_MI_NOOP                0x00000000u
#define I855_MI_WAIT_FOR_EVENT      (0x03u << 23)
#define I855_MI_WAIT_OVERLAY_FLIP   (1u << 16)
#define I855_MI_FLUSH_ALL           ((0x04u << 23) | 0x01u) /* Render + Map cache flush */
#define I855_MI_OVERLAY_FLIP        (0x11u << 23)
#define I855_MI_OVERLAY_CONTINUE    (0x0u << 21)
#define I855_MI_OVERLAY_ON          (0x1u << 21)
#define I855_MI_OVERLAY_OFF         (0x2u << 21)
#define I855_MI_STORE_DATA_INDEX    ((0x21u << 23) | 0x01u) /* Write 1 DWORD to HWS */
#define I855_XY_SRC_COPY_BLT_32     ((0x2u << 29) | (0x53u << 22) | (1u << 21) | (1u << 20) | 6u)
#define I855_BR13_8888_SRCCOPY      ((0x3u << 24) | (0xCCu << 16))

/* Intel 855GM Hardware Overlay register bits (from Linux i915 intel_overlay.c) */
#define I855_OFC_UPDATE             0x1u
#define I855_OCMD_ENABLE            (1u << 0)
#define I855_OCMD_BUFFER0           (0u << 2)
#define I855_OCMD_BUF_TYPE_FRAME    (0u << 5)
#define I855_OCMD_YUV_422_PACKED    (0x8u << 10)
#define I855_OCMD_YUV_420_PLANAR    (0xCu << 10)
#define I855_OCONF_PIPE_B           (1u << 18)
#define I855_DST_KEY_ENABLE         (1u << 31)
#define I855_OVL_N_HORIZ_Y_TAPS     5u
#define I855_OVL_N_VERT_Y_TAPS      3u
#define I855_OVL_N_HORIZ_UV_TAPS    3u
#define I855_OVL_N_VERT_UV_TAPS     3u
#define I855_OVL_N_PHASES           17u

typedef struct _I855_OVERLAY_REGS {
    ULONG  OBUF_0Y;
    ULONG  OBUF_1Y;
    ULONG  OBUF_0U;
    ULONG  OBUF_0V;
    ULONG  OBUF_1U;
    ULONG  OBUF_1V;
    ULONG  OSTRIDE;
    ULONG  YRGB_VPH;
    ULONG  UV_VPH;
    ULONG  HORZ_PH;
    ULONG  INIT_PHS;
    ULONG  DWINPOS;
    ULONG  DWINSZ;
    ULONG  SWIDTH;
    ULONG  SWIDTHSW;
    ULONG  SHEIGHT;
    ULONG  YRGBSCALE;
    ULONG  UVSCALE;
    ULONG  OCLRC0;
    ULONG  OCLRC1;
    ULONG  DCLRKV;
    ULONG  DCLRKM;
    ULONG  SCLRKVH;
    ULONG  SCLRKVL;
    ULONG  SCLRKEN;
    ULONG  OCONFIG;
    ULONG  OCMD;
    ULONG  RESERVED1;
    ULONG  OSTART_0Y;
    ULONG  OSTART_1Y;
    ULONG  OSTART_0U;
    ULONG  OSTART_0V;
    ULONG  OSTART_1U;
    ULONG  OSTART_1V;
    ULONG  OTILEOFF_0Y;
    ULONG  OTILEOFF_1Y;
    ULONG  OTILEOFF_0U;
    ULONG  OTILEOFF_0V;
    ULONG  OTILEOFF_1U;
    ULONG  OTILEOFF_1V;
    ULONG  FASTHSCALE;
    ULONG  UVSCALEV;
    ULONG  RESERVEDC[(0x200u - 0xA8u) / 4u];
    USHORT Y_VCOEFS[I855_OVL_N_VERT_Y_TAPS * I855_OVL_N_PHASES];
    USHORT RESERVEDD[0x100u / 2u - I855_OVL_N_VERT_Y_TAPS * I855_OVL_N_PHASES];
    USHORT Y_HCOEFS[I855_OVL_N_HORIZ_Y_TAPS * I855_OVL_N_PHASES];
    USHORT RESERVEDE[0x200u / 2u - I855_OVL_N_HORIZ_Y_TAPS * I855_OVL_N_PHASES];
    USHORT UV_VCOEFS[I855_OVL_N_VERT_UV_TAPS * I855_OVL_N_PHASES];
    USHORT RESERVEDF[0x100u / 2u - I855_OVL_N_VERT_UV_TAPS * I855_OVL_N_PHASES];
    USHORT UV_HCOEFS[I855_OVL_N_HORIZ_UV_TAPS * I855_OVL_N_PHASES];
    USHORT RESERVEDG[0x100u / 2u - I855_OVL_N_HORIZ_UV_TAPS * I855_OVL_N_PHASES];
} I855_OVERLAY_REGS, *PI855_OVERLAY_REGS;

#define I855_REG_DPLL_B         0x06018u
#define I855_REG_FPB0           0x06048u
#define I855_REG_FPB1           0x0604Cu
#define I855_REG_HTOTAL_B       0x61000u
#define I855_REG_HBLANK_B       0x61004u
#define I855_REG_HSYNC_B        0x61008u
#define I855_REG_VTOTAL_B       0x6100Cu
#define I855_REG_VBLANK_B       0x61010u
#define I855_REG_VSYNC_B        0x61014u
#define I855_REG_PIPEBSRC       0x6101Cu
#define I855_REG_LVDS           0x61180u
#define I855_REG_PP_STATUS      0x61200u
#define I855_REG_PP_CONTROL     0x61204u

#define I855_REG_PIPEBDSL       0x71000u  /* Pipe B Display Scan Line counter */
#define I855_REG_PIPEBCONF      0x71008u
#define I855_REG_PIPEBSTAT      0x71024u  /* Pipe B Status / VBlank enable & W1C */
#define I855_REG_DSPBCNTR       0x71180u
#define I855_REG_DSPBBASE       0x71184u
#define I855_REG_DSPBSTRIDE     0x71188u
#define I855_REG_DSPBSIZE       0x71190u

/* Pipe B hardware cursor registers (Intel Gen 2 dual-pipe i830/i855 = i9xx layout) */
#define I855_REG_CURBCNTR       0x700C0u
#define I855_REG_CURBBASE       0x700C4u
#define I855_REG_CURBPOS        0x700C8u

/* Bit definitions */
#define I855_IRQ_PIPE_B_VBLANK          (1u << 5)   /* I915_DISPLAY_PIPE_B_VBLANK_INTERRUPT */
#define PIPE_VBLANK_INTERRUPT_STATUS    (1u << 1)   /* W1C in PIPEBSTAT low 16 bits */
#define PIPE_VBLANK_INTERRUPT_ENABLE    (1u << 17)  /* Enable in PIPEBSTAT high 16 bits */
#define PIPEDSL_LINE_MASK               0x00001FFFu

#define LVDS_PORT_EN            (1u << 31)
#define PP_STATUS_ON            (1u << 31)
#define PP_CONTROL_POWER_ON     (1u << 0)
#define PP_CONTROL_UNLOCK       0xABCD0000u

#define MCURSOR_MODE_DISABLE    0x00000000u
#define MCURSOR_MODE_64_ARGB_AX 0x00000027u  /* 64x64 32-bit ARGB (bit 5 | 0x7) */
#define MCURSOR_PIPE_B          (1u << 28)
#define CURSOR_POS_SIGN         0x8000u

#define CURSOR_WIDTH            64u
#define CURSOR_HEIGHT           64u
#define CURSOR_BUF_BYTES        (CURSOR_WIDTH * CURSOR_HEIGHT * 4u) /* 16384 bytes = 4 pages */

/* Native LVDS panel timing constants (verified from live 855GM Pipe B registers) */
#define I855_MAX_NATIVE_WIDTH   1024u
#define I855_MAX_NATIVE_HEIGHT  768u
#define I855_PANEL_VSYNC_HZ     60u
#define I855_PANEL_HSYNC_HZ     48363u
#define I855_PANEL_PIXEL_RATE   65000000u

/* Internal IOCTL used by dispmprt.lib to fetch DxgkInitializeDisplayOnlyDriver from dxgkrnl.sys */
#define IOCTL_DXGK_GET_KMDOD_INIT 0x230043u

/* NTSTATUS codes */
#ifndef STATUS_IMAGE_ALREADY_LOADED
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xC000010EL)
#endif
#ifndef STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN
#define STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN ((NTSTATUS)0xC01E0323L)
#endif
#ifndef STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET
#define STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET ((NTSTATUS)0xC01E0314L)
#endif
#ifndef STATUS_GRAPHICS_DATASET_IS_EMPTY
#define STATUS_GRAPHICS_DATASET_IS_EMPTY ((NTSTATUS)0xC01E0339L)
#endif
#ifndef STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA
#define STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA ((NTSTATUS)0x001D0002L)
#endif

typedef NTSTATUS (APIENTRY *PFN_DXGK_INITIALIZE_DOD)(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath,
    _In_ PKMDDOD_INITIALIZATION_DATA KmdDodInitializationData
    );

typedef struct _I855_MODE_DESC {
    ULONG Width;
    ULONG Height;
} I855_MODE_DESC;

static const I855_MODE_DESC g_I855SourceModes[] = {
    { 1024u, 768u },
    {  800u, 600u },
    {  640u, 480u },
};
#define I855_NUM_SOURCE_MODES (sizeof(g_I855SourceModes) / sizeof(g_I855SourceModes[0]))

typedef enum _I855_SCALE_MODE {
    I855ScaleIdentity = 0,
    I855ScaleCentered = 1,
    I855ScaleStretched = 2,
} I855_SCALE_MODE;

typedef struct _I855_BO {
    BOOLEAN             InUse;
    BOOLEAN             IsContiguous;
    ULONG               OwnerPid;
    ULONG               Size;
    ULONG               NumPages;
    ULONG               GttStartPage;
    ULONG               GttOffset;
    PMDL                Mdl;
    PUCHAR              KernelVa;
    PHYSICAL_ADDRESS    PhysAddr;
} I855_BO, *PI855_BO;

typedef struct _I855_ADAPTER {
    PDEVICE_OBJECT              PhysicalDeviceObject;
    HANDLE                      DeviceHandle;
    DXGKRNL_INTERFACE           DxgkInterface;
    DXGK_START_INFO             StartInfo;
    DXGK_DISPLAY_INFORMATION    PostDisplayInfo;

    /* PCI BAR0 (Framebuffer aperture) & BAR1 (MMIO) */
    PHYSICAL_ADDRESS            Bar0Phys;
    ULONG                       Bar0Len;
    PHYSICAL_ADDRESS            Bar1Phys;
    ULONG                       Bar1Len;

    PUCHAR                      MmioBase;
    PUCHAR                      FbBase;
    PHYSICAL_ADDRESS            FbPhys;
    ULONG                       FbSize;
    BOOLEAN                     FbWriteCombined;

    /* Native hardware scanout geometry (BIOS Pipe B + Plane B, fixed) */
    ULONG                       NativeWidth;
    ULONG                       NativeHeight;
    ULONG                       NativePitch;
    ULONG                       NativeHTotal;
    ULONG                       NativeVTotal;
    D3DDDIFORMAT                ColorFormat;

    /* Active logical source mode & scaling into native framebuffer */
    ULONG                       SourceWidth;
    ULONG                       SourceHeight;
    I855_SCALE_MODE             ScaleMode;
    ULONG                       CenterOffsetX;
    ULONG                       CenterOffsetY;
    USHORT                      ScaleMapX[I855_MAX_NATIVE_WIDTH];
    USHORT                      ScaleMapY[I855_MAX_NATIVE_HEIGHT];
    ULONG                       ScaleLineBuf[I855_MAX_NATIVE_WIDTH];

    /* Saved initial display/LVDS registers */
    ULONG                       SavedLvds;
    ULONG                       SavedDspbCntr;
    ULONG                       SavedDspbBase;
    ULONG                       SavedDspbStride;
    ULONG                       SavedDspbSize;
    ULONG                       SavedDpllB;
    ULONG                       SavedFpb0;
    ULONG                       SavedFpb1;
    ULONG                       SavedHTotalReg;
    ULONG                       SavedHBlankReg;
    ULONG                       SavedHSyncReg;
    ULONG                       SavedVTotalReg;
    ULONG                       SavedVBlankReg;
    ULONG                       SavedVSyncReg;
    ULONG                       SavedPipeBConf;
    ULONG                       SavedPpControl;
    ULONG                       CurrentRefreshHz;
    BOOLEAN                     RefreshOcSupported;

    /* State tracking */
    BOOLEAN                     Started;
    BOOLEAN                     SourceVisible;
    BOOLEAN                     PanelPoweredOn;
    DEVICE_POWER_STATE          AdapterPowerState;
    DEVICE_POWER_STATE          MonitorPowerState;

    /* Hardware VSync interrupt state (Pipe B VBlank on GSI 16) */
    BOOLEAN                     VSyncRequested;
    BOOLEAN                     VSyncHwEnabled;
    volatile ULONG              VSyncIrqCount;

    /* Hardware cursor (Pipe B) */
    PULONG                      CursorCpuVa;
    PHYSICAL_ADDRESS            CursorPhys;
    BOOLEAN                     CursorHasShape;
    BOOLEAN                     CursorVisible;
    INT                         CursorX;
    INT                         CursorY;
    INT                         CursorXHot;
    INT                         CursorYHot;
    KSPIN_LOCK                  CursorLock;

    /* 855GM GPU Ring Buffer (PRB0), HWS, Scratch & Dynamic GTT BO Manager */
    BOOLEAN                     RingReady;
    PULONG                      RingCpuVa;
    PULONG                      RingGttVa;
    PHYSICAL_ADDRESS            RingPhys;
    ULONG                       RingTail;
    PULONG                      HwsCpuVa;
    PHYSICAL_ADDRESS            HwsPhys;
    PUCHAR                      ScratchCpuVa;
    PHYSICAL_ADDRESS            ScratchPhys;
    ULONG                       LastSeqno;
    ULONG                       SubmittedBatches;
    ULONG                       HwMoveBlts;
    ULONG                       BaselineEsr;
    ULONG                       FreeDynGttPages;
    ULONG                       ActiveBoCount;
    UCHAR                       GttBitmap[I855_GTT_BITMAP_BYTES];
    I855_BO                     Bos[I855_MAX_BOS];
    /* 855GM Hardware YUV Video Overlay (Pipe B) */
    PI855_OVERLAY_REGS          OverlayRegsVa;
    PHYSICAL_ADDRESS            OverlayRegsPhys;
    BOOLEAN                     OverlayReady;
    BOOLEAN                     OverlayActive;
    ULONG                       OverlayOwnerPid;
    ULONG                       OverlayBoHandle;
    ULONG                       OverlayOldXScale;
    ULONG                       OverlayOldYScale;

    FAST_MUTEX                  GpuLock;

    FAST_MUTEX                  StateLock;
} I855_ADAPTER, *PI855_ADAPTER;

typedef struct _I855_VSYNC_SYNC_CTX {
    PI855_ADAPTER Adapter;
    BOOLEAN       Enable;
    BOOLEAN       UpdateRequested;
} I855_VSYNC_SYNC_CTX;

/* =========================================================================
 * MMIO & Low-Level 855GM Hardware Helpers
 * ========================================================================= */

static __forceinline ULONG
I855ReadReg(_In_ PI855_ADAPTER Adapter, _In_ ULONG Offset)
{
    if (!Adapter->MmioBase || Offset + 4u > Adapter->Bar1Len) {
        return 0;
    }
    return READ_REGISTER_ULONG((PULONG)(Adapter->MmioBase + Offset));
}

static __forceinline VOID
I855WriteReg(_In_ PI855_ADAPTER Adapter, _In_ ULONG Offset, _In_ ULONG Value)
{
    if (!Adapter->MmioBase || Offset + 4u > Adapter->Bar1Len) {
        return;
    }
    WRITE_REGISTER_ULONG((PULONG)(Adapter->MmioBase + Offset), Value);
}

static VOID
I855ChipsetFlush(_In_ PI855_ADAPTER Adapter)
{
    ULONG i;
    if (!Adapter->MmioBase) {
        return;
    }
    I855WriteReg(Adapter, I855_REG_HIC, I855ReadReg(Adapter, I855_REG_HIC) | I855_HIC_FLUSH_BIT);
    for (i = 0; i < 200u; ++i) {
        if ((I855ReadReg(Adapter, I855_REG_HIC) & I855_HIC_FLUSH_BIT) == 0u) {
            break;
        }
        KeStallExecutionProcessor(5);
    }
}

static VOID
I855SleepMs(_In_ ULONG Milliseconds)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) {
        LARGE_INTEGER interval;
        interval.QuadPart = -(LONGLONG)(Milliseconds * 10000u);
        KeDelayExecutionThread(KernelMode, FALSE, &interval);
    } else {
        ULONG i;
        for (i = 0; i < Milliseconds; ++i) {
            KeStallExecutionProcessor(1000);
        }
    }
}

/* Synchronized at DIRQL via DxgkCbSynchronizeExecution (or directly before IRQ connect) */
static BOOLEAN APIENTRY
I855ProgramVSyncHwSync(_In_ PVOID Context)
{
    I855_VSYNC_SYNC_CTX* ctx = (I855_VSYNC_SYNC_CTX*)Context;
    PI855_ADAPTER adapter = ctx->Adapter;
    ULONG pipeStat;

    if (!adapter || !adapter->MmioBase) {
        return FALSE;
    }

    if (ctx->UpdateRequested) {
        adapter->VSyncRequested = ctx->Enable ? TRUE : FALSE;
    }

    if (ctx->Enable && adapter->PanelPoweredOn) {
        /* 1. Enable Pipe B VBlank in PIPEBSTAT and clear stale status */
        pipeStat = I855ReadReg(adapter, I855_REG_PIPEBSTAT);
        pipeStat = (pipeStat & 0xFFFF0000u) | PIPE_VBLANK_INTERRUPT_ENABLE | PIPE_VBLANK_INTERRUPT_STATUS;
        I855WriteReg(adapter, I855_REG_PIPEBSTAT, pipeStat);
        (VOID)I855ReadReg(adapter, I855_REG_PIPEBSTAT);

        /* 2. Clear any stale Pipe B VBlank bit in GEN2_IIR */
        I855WriteReg(adapter, I855_REG_GEN2_IIR, I855_IRQ_PIPE_B_VBLANK);

        /* 3. Unmask & enable ONLY Pipe B VBlank in GEN2_IMR / GEN2_IER */
        I855WriteReg(adapter, I855_REG_GEN2_IMR, ~I855_IRQ_PIPE_B_VBLANK);
        I855WriteReg(adapter, I855_REG_GEN2_IER, I855_IRQ_PIPE_B_VBLANK);
        (VOID)I855ReadReg(adapter, I855_REG_GEN2_IER);

        adapter->VSyncHwEnabled = TRUE;
    } else {
        /* 1. Mask & disable all 855GM interrupts */
        I855WriteReg(adapter, I855_REG_GEN2_IER, 0u);
        I855WriteReg(adapter, I855_REG_GEN2_IMR, 0xFFFFFFFFu);

        /* 2. Disable Pipe B VBlank enable bit in PIPEBSTAT & clear pending status */
        pipeStat = I855ReadReg(adapter, I855_REG_PIPEBSTAT);
        pipeStat = ((pipeStat & 0xFFFF0000u) & ~PIPE_VBLANK_INTERRUPT_ENABLE) | PIPE_VBLANK_INTERRUPT_STATUS;
        I855WriteReg(adapter, I855_REG_PIPEBSTAT, pipeStat);

        /* 3. Clear any pending IIR bits + posting read */
        I855WriteReg(adapter, I855_REG_GEN2_IIR, 0xFFFFFFFFu);
        (VOID)I855ReadReg(adapter, I855_REG_GEN2_IIR);

        adapter->VSyncHwEnabled = FALSE;
    }

    return TRUE;
}

static VOID
I855SetVSyncHwEx(_In_ PI855_ADAPTER Adapter, _In_ BOOLEAN Enable, _In_ BOOLEAN UpdateRequested)
{
    I855_VSYNC_SYNC_CTX ctx;
    BOOLEAN syncRet = FALSE;

    if (!Adapter->MmioBase) {
        if (UpdateRequested) {
            Adapter->VSyncRequested = Enable ? TRUE : FALSE;
        }
        return;
    }

    ctx.Adapter         = Adapter;
    ctx.Enable          = Enable;
    ctx.UpdateRequested = UpdateRequested;

    if (Adapter->Started &&
        Adapter->DxgkInterface.DxgkCbSynchronizeExecution &&
        KeGetCurrentIrql() <= DISPATCH_LEVEL) {
        (VOID)Adapter->DxgkInterface.DxgkCbSynchronizeExecution(
                  Adapter->DeviceHandle,
                  I855ProgramVSyncHwSync,
                  &ctx,
                  0,
                  &syncRet);
    } else {
        (VOID)I855ProgramVSyncHwSync(&ctx);
    }
}

static VOID
I855SetVSyncHw(_In_ PI855_ADAPTER Adapter, _In_ BOOLEAN Enable)
{
    I855SetVSyncHwEx(Adapter, Enable, FALSE);
}

static VOID
I855UpdateScaleTablesLocked(_In_ PI855_ADAPTER Adapter)
{
    ULONG i;

    if (Adapter->SourceWidth == 0 || Adapter->SourceHeight == 0) {
        Adapter->SourceWidth  = Adapter->NativeWidth;
        Adapter->SourceHeight = Adapter->NativeHeight;
    }

    if (Adapter->SourceWidth == Adapter->NativeWidth &&
        Adapter->SourceHeight == Adapter->NativeHeight) {
        Adapter->ScaleMode = I855ScaleIdentity;
        Adapter->CenterOffsetX = 0;
        Adapter->CenterOffsetY = 0;
        return;
    }

    if (Adapter->ScaleMode == I855ScaleCentered) {
        Adapter->CenterOffsetX = (Adapter->NativeWidth > Adapter->SourceWidth)
            ? ((Adapter->NativeWidth - Adapter->SourceWidth) / 2u) : 0u;
        Adapter->CenterOffsetY = (Adapter->NativeHeight > Adapter->SourceHeight)
            ? ((Adapter->NativeHeight - Adapter->SourceHeight) / 2u) : 0u;
        return;
    }

    /* Stretched / AspectRatioCenteredMax (all modes are 4:3 -> full 1024x768) */
    Adapter->ScaleMode = I855ScaleStretched;
    Adapter->CenterOffsetX = 0;
    Adapter->CenterOffsetY = 0;

    for (i = 0; i < Adapter->NativeWidth && i < I855_MAX_NATIVE_WIDTH; ++i) {
        ULONG sx = (i * Adapter->SourceWidth) / Adapter->NativeWidth;
        if (sx >= Adapter->SourceWidth) sx = Adapter->SourceWidth - 1u;
        Adapter->ScaleMapX[i] = (USHORT)sx;
    }
    for (i = 0; i < Adapter->NativeHeight && i < I855_MAX_NATIVE_HEIGHT; ++i) {
        ULONG sy = (i * Adapter->SourceHeight) / Adapter->NativeHeight;
        if (sy >= Adapter->SourceHeight) sy = Adapter->SourceHeight - 1u;
        Adapter->ScaleMapY[i] = (USHORT)sy;
    }
}

static VOID
I855HwCursorApplyLocked(_In_ PI855_ADAPTER Adapter)
{
    INT hwX, hwY;

    if (!Adapter->MmioBase) {
        return;
    }

    if (!Adapter->PanelPoweredOn || !Adapter->SourceVisible ||
        !Adapter->CursorVisible || !Adapter->CursorHasShape || !Adapter->CursorCpuVa) {
        I855WriteReg(Adapter, I855_REG_CURBCNTR, MCURSOR_MODE_DISABLE);
        I855WriteReg(Adapter, I855_REG_CURBBASE, 0u);
        (VOID)I855ReadReg(Adapter, I855_REG_CURBBASE);
        return;
    }

    /* Map source-mode cursor coordinates to native 1024x768 Pipe B space, preserving hotspot */
    if (Adapter->ScaleMode == I855ScaleCentered) {
        hwX = Adapter->CursorX + (INT)Adapter->CenterOffsetX;
        hwY = Adapter->CursorY + (INT)Adapter->CenterOffsetY;
    } else if (Adapter->ScaleMode == I855ScaleStretched &&
               Adapter->SourceWidth > 0 && Adapter->SourceHeight > 0) {
        INT hotSrcX = Adapter->CursorX + Adapter->CursorXHot;
        INT hotSrcY = Adapter->CursorY + Adapter->CursorYHot;
        INT hotDstX = (hotSrcX * (INT)Adapter->NativeWidth)  / (INT)Adapter->SourceWidth;
        INT hotDstY = (hotSrcY * (INT)Adapter->NativeHeight) / (INT)Adapter->SourceHeight;
        hwX = hotDstX - Adapter->CursorXHot;
        hwY = hotDstY - Adapter->CursorYHot;
    } else {
        hwX = Adapter->CursorX;
        hwY = Adapter->CursorY;
    }

    {
        ULONG xReg = (hwX < 0) ? (CURSOR_POS_SIGN | (ULONG)(-hwX)) : (ULONG)hwX;
        ULONG yReg = (hwY < 0) ? (CURSOR_POS_SIGN | (ULONG)(-hwY)) : (ULONG)hwY;
        ULONG pos  = ((yReg & 0xFFFFu) << 16) | (xReg & 0xFFFFu);
        ULONG cntr = MCURSOR_PIPE_B | MCURSOR_MODE_64_ARGB_AX;

        I855WriteReg(Adapter, I855_REG_CURBPOS, pos);
        I855WriteReg(Adapter, I855_REG_CURBCNTR, cntr);
        /* Writing CURBBASE arms both CURBCNTR and CURBPOS atomically on 855GM */
        I855WriteReg(Adapter, I855_REG_CURBBASE, Adapter->CursorPhys.LowPart);
        (VOID)I855ReadReg(Adapter, I855_REG_CURBBASE);
    }
}

static VOID
I855HwCursorUpdate(_In_ PI855_ADAPTER Adapter)
{
    KIRQL oldIrql;
    KeAcquireSpinLock(&Adapter->CursorLock, &oldIrql);
    I855HwCursorApplyLocked(Adapter);
    KeReleaseSpinLock(&Adapter->CursorLock, oldIrql);
}

static VOID
I855OverlayOffLocked(_In_ PI855_ADAPTER Adapter);

static VOID
I855SetPanelPower(_In_ PI855_ADAPTER Adapter, _In_ BOOLEAN PowerOn)
{
    ULONG ppCtrl, ppStat, lvds, waitMs;

    if (!Adapter->MmioBase) {
        Adapter->PanelPoweredOn = PowerOn;
        return;
    }

    if (!PowerOn) {
        if (!Adapter->PanelPoweredOn) {
            return;
        }
        /* Shut down hardware video overlay before gating Pipe B / LVDS */
        if (Adapter->OverlayActive) {
            ExAcquireFastMutex(&Adapter->GpuLock);
            I855OverlayOffLocked(Adapter);
            ExReleaseFastMutex(&Adapter->GpuLock);
        }
        /* Disable VSync IRQ cleanly before shutting down panel */
        I855SetVSyncHw(Adapter, FALSE);

        Adapter->PanelPoweredOn = FALSE;
        I855HwCursorUpdate(Adapter);

        /* Step 1: Clear PP_CONTROL.POWER_TARGET_ON so 855GM sequencer powers off backlight & VDD */
        ppCtrl = I855ReadReg(Adapter, I855_REG_PP_CONTROL);
        if (ppCtrl & PP_CONTROL_POWER_ON) {
            I855WriteReg(Adapter, I855_REG_PP_CONTROL,
                         PP_CONTROL_UNLOCK | ((ppCtrl & 0x0000FFFFu) & ~PP_CONTROL_POWER_ON));
            (VOID)I855ReadReg(Adapter, I855_REG_PP_CONTROL);
        }

        /* Step 2: Wait for PP_STATUS.PP_ON (bit 31) to drop (up to 1000 ms) */
        for (waitMs = 0; waitMs < 1000; waitMs += 10) {
            ppStat = I855ReadReg(Adapter, I855_REG_PP_STATUS);
            if ((ppStat & PP_STATUS_ON) == 0) {
                break;
            }
            I855SleepMs(10);
        }

        /* Step 3: Gate off LVDS port transmitter (keep Pipe B / DPLL B alive for instant resume) */
        lvds = I855ReadReg(Adapter, I855_REG_LVDS);
        if (lvds & LVDS_PORT_EN) {
            I855WriteReg(Adapter, I855_REG_LVDS, lvds & ~LVDS_PORT_EN);
            (VOID)I855ReadReg(Adapter, I855_REG_LVDS);
        }

        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
                   "i855kmdod: LVDS OFF done (PP_STATUS=0x%08X, LVDS=0x%08X, wait=%ums)\n",
                   I855ReadReg(Adapter, I855_REG_PP_STATUS),
                   I855ReadReg(Adapter, I855_REG_LVDS),
                   waitMs);
    } else {
        /* Step 1: Enable LVDS port output */
        lvds = (Adapter->SavedLvds != 0) ? (Adapter->SavedLvds | LVDS_PORT_EN)
                                         : (I855ReadReg(Adapter, I855_REG_LVDS) | LVDS_PORT_EN);
        I855WriteReg(Adapter, I855_REG_LVDS, lvds);
        (VOID)I855ReadReg(Adapter, I855_REG_LVDS);

        /* Step 2: Set PP_CONTROL.POWER_TARGET_ON */
        ppCtrl = I855ReadReg(Adapter, I855_REG_PP_CONTROL);
        I855WriteReg(Adapter, I855_REG_PP_CONTROL,
                     PP_CONTROL_UNLOCK | (ppCtrl & 0x0000FFFFu) | PP_CONTROL_POWER_ON);
        (VOID)I855ReadReg(Adapter, I855_REG_PP_CONTROL);

        /* Step 3: Wait for PP_STATUS.PP_ON (bit 31) to assert (up to 1000 ms) */
        for (waitMs = 0; waitMs < 1000; waitMs += 10) {
            ppStat = I855ReadReg(Adapter, I855_REG_PP_STATUS);
            if ((ppStat & PP_STATUS_ON) != 0) {
                break;
            }
            I855SleepMs(10);
        }

        /* Step 4: Ensure Plane B scanout matches native framebuffer */
        if (Adapter->SavedDspbCntr != 0) {
            I855WriteReg(Adapter, I855_REG_DSPBSTRIDE, Adapter->SavedDspbStride);
            I855WriteReg(Adapter, I855_REG_DSPBCNTR, Adapter->SavedDspbCntr);
            I855WriteReg(Adapter, I855_REG_DSPBBASE, Adapter->SavedDspbBase);
            (VOID)I855ReadReg(Adapter, I855_REG_DSPBBASE);
        }

        Adapter->PanelPoweredOn = TRUE;
        I855HwCursorUpdate(Adapter);

        /* Restore VSync IRQ if OS still expects it enabled */
        if (Adapter->VSyncRequested) {
            I855SetVSyncHw(Adapter, TRUE);
        }

        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
                   "i855kmdod: LVDS ON done (PP_STATUS=0x%08X, LVDS=0x%08X, wait=%ums)\n",
                   I855ReadReg(Adapter, I855_REG_PP_STATUS),
                   I855ReadReg(Adapter, I855_REG_LVDS),
                   waitMs);
    }
}

static VOID
I855SetRefreshRateLocked(_In_ PI855_ADAPTER Adapter, _In_ ULONG TargetHz)
{
    ULONG fpb0, fpb1, htot, hblk, hsync, vtot, vblk, vsync;
    ULONG waitMs;
    BOOLEAN hadVSync;

    if (!Adapter->MmioBase || !Adapter->RefreshOcSupported) {
        return;
    }
    if (TargetHz >= 95u) {
        TargetHz = 100u;
    } else if (TargetHz >= 80u) {
        TargetHz = 85u;
    } else {
        TargetHz = 60u;
    }
    if (TargetHz == Adapter->CurrentRefreshHz) {
        return;
    }

    if (TargetHz == 100u) {
        fpb0 = fpb1 = 0x00031107u; /* 100.451 Hz @ 1248x790 (99.05 MHz DCLK) */
        htot = hblk = 0x04DF03FFu;
        hsync = 0x04770417u;
        vtot = vblk = 0x031502FFu;
        vsync = 0x03080302u;
    } else if (TargetHz == 85u) {
        fpb0 = fpb1 = 0x00030E06u; /* 84.997 Hz @ 1248x790 (83.81 MHz DCLK) */
        htot = hblk = 0x04DF03FFu;
        hsync = 0x04770417u;
        vtot = vblk = 0x031502FFu;
        vsync = 0x03080302u;
    } else {
        fpb0  = Adapter->SavedFpb0;
        fpb1  = Adapter->SavedFpb1;
        htot  = Adapter->SavedHTotalReg;
        hblk  = Adapter->SavedHBlankReg;
        hsync = Adapter->SavedHSyncReg;
        vtot  = Adapter->SavedVTotalReg;
        vblk  = Adapter->SavedVBlankReg;
        vsync = Adapter->SavedVSyncReg;
    }

    hadVSync = (Adapter->VSyncHwEnabled || Adapter->VSyncRequested);
    I855SetVSyncHw(Adapter, FALSE);

    if (Adapter->OverlayActive) {
        ExAcquireFastMutex(&Adapter->GpuLock);
        I855OverlayOffLocked(Adapter);
        ExReleaseFastMutex(&Adapter->GpuLock);
    }

    /* 1. Unlock panel sequencer regs & power off panel cleanly */
    I855WriteReg(Adapter, I855_REG_PP_CONTROL, PP_CONTROL_UNLOCK);
    (VOID)I855ReadReg(Adapter, I855_REG_PP_CONTROL);
    for (waitMs = 0; waitMs < 1000u; waitMs += 10u) {
        if ((I855ReadReg(Adapter, I855_REG_PP_STATUS) & PP_STATUS_ON) == 0) {
            break;
        }
        I855SleepMs(10);
    }

    /* 2. Gate off LVDS transmitter */
    I855WriteReg(Adapter, I855_REG_LVDS, Adapter->SavedLvds & ~LVDS_PORT_EN);
    (VOID)I855ReadReg(Adapter, I855_REG_LVDS);

    /* 3. Disable Plane B -> Pipe B -> DPLL B */
    I855WriteReg(Adapter, I855_REG_DSPBCNTR, Adapter->SavedDspbCntr & ~0x80000000u);
    I855WriteReg(Adapter, I855_REG_DSPBBASE, Adapter->SavedDspbBase);
    (VOID)I855ReadReg(Adapter, I855_REG_DSPBCNTR);
    I855SleepMs(20);

    I855WriteReg(Adapter, I855_REG_PIPEBCONF, Adapter->SavedPipeBConf & ~0x80000000u);
    (VOID)I855ReadReg(Adapter, I855_REG_PIPEBCONF);
    I855SleepMs(20);

    I855WriteReg(Adapter, I855_REG_DPLL_B, Adapter->SavedDpllB & ~0x80000000u);
    (VOID)I855ReadReg(Adapter, I855_REG_DPLL_B);
    KeStallExecutionProcessor(1000);

    /* 4. Program FPB0/FPB1 and re-enable DPLL B (double-write per Gen 2 erratum) */
    I855WriteReg(Adapter, I855_REG_FPB0, fpb0);
    I855WriteReg(Adapter, I855_REG_FPB1, fpb1);
    (VOID)I855ReadReg(Adapter, I855_REG_FPB0);

    I855WriteReg(Adapter, I855_REG_DPLL_B, Adapter->SavedDpllB);
    (VOID)I855ReadReg(Adapter, I855_REG_DPLL_B);
    KeStallExecutionProcessor(150);
    I855WriteReg(Adapter, I855_REG_DPLL_B, Adapter->SavedDpllB);
    (VOID)I855ReadReg(Adapter, I855_REG_DPLL_B);
    KeStallExecutionProcessor(2000);

    /* 5. Program Pipe B timings and re-enable Pipe B & Plane B */
    I855WriteReg(Adapter, I855_REG_HTOTAL_B, htot);
    I855WriteReg(Adapter, I855_REG_HBLANK_B, hblk);
    I855WriteReg(Adapter, I855_REG_HSYNC_B,  hsync);
    I855WriteReg(Adapter, I855_REG_VTOTAL_B, vtot);
    I855WriteReg(Adapter, I855_REG_VBLANK_B, vblk);
    I855WriteReg(Adapter, I855_REG_VSYNC_B,  vsync);
    (VOID)I855ReadReg(Adapter, I855_REG_VTOTAL_B);

    I855WriteReg(Adapter, I855_REG_PIPEBCONF, Adapter->SavedPipeBConf);
    (VOID)I855ReadReg(Adapter, I855_REG_PIPEBCONF);
    KeStallExecutionProcessor(2000);

    I855WriteReg(Adapter, I855_REG_DSPBSTRIDE, Adapter->SavedDspbStride);
    I855WriteReg(Adapter, I855_REG_DSPBSIZE,   Adapter->SavedDspbSize);
    I855WriteReg(Adapter, I855_REG_DSPBCNTR,   Adapter->SavedDspbCntr);
    I855WriteReg(Adapter, I855_REG_DSPBBASE,   Adapter->SavedDspbBase);
    (VOID)I855ReadReg(Adapter, I855_REG_DSPBCNTR);

    /* 6. Re-enable LVDS port & panel power, then restore BIOS PP_CONTROL lock */
    I855WriteReg(Adapter, I855_REG_LVDS, Adapter->SavedLvds | LVDS_PORT_EN);
    (VOID)I855ReadReg(Adapter, I855_REG_LVDS);
    I855WriteReg(Adapter, I855_REG_PP_CONTROL, PP_CONTROL_UNLOCK | PP_CONTROL_POWER_ON);
    (VOID)I855ReadReg(Adapter, I855_REG_PP_CONTROL);
    for (waitMs = 0; waitMs < 1000u; waitMs += 10u) {
        if ((I855ReadReg(Adapter, I855_REG_PP_STATUS) & PP_STATUS_ON) != 0) {
            break;
        }
        I855SleepMs(10);
    }
    I855WriteReg(Adapter, I855_REG_PP_CONTROL, Adapter->SavedPpControl);
    (VOID)I855ReadReg(Adapter, I855_REG_PP_CONTROL);

    Adapter->PanelPoweredOn   = TRUE;
    Adapter->CurrentRefreshHz = TargetHz;
    Adapter->NativeHTotal     = ((htot >> 16) & 0xFFFFu) + 1u;
    Adapter->NativeVTotal     = ((vtot >> 16) & 0xFFFFu) + 1u;
    I855HwCursorUpdate(Adapter);
    if (hadVSync) {
        I855SetVSyncHw(Adapter, TRUE);
    }

    DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
               "i855kmdod: SetRefreshRate %uHz (FPB0=0x%08X total=%ux%u)\n",
               TargetHz, I855ReadReg(Adapter, I855_REG_FPB0),
               Adapter->NativeHTotal, Adapter->NativeVTotal);
}

static VOID
I855BlackOutScreen(_In_ PI855_ADAPTER Adapter)
{
    if (Adapter->FbBase && Adapter->FbSize > 0) {
        RtlZeroMemory(Adapter->FbBase, Adapter->NativeHeight * Adapter->NativePitch);
    }
}

/* =========================================================================
 * Resource Discovery & Framebuffer Mapping
 * ========================================================================= */

static VOID
I855ParseTranslatedResources(
    _In_ PI855_ADAPTER Adapter,
    _In_opt_ PCM_RESOURCE_LIST ResList
    )
{
    ULONG i, j;
    if (!ResList) {
        return;
    }

    for (i = 0; i < ResList->Count; ++i) {
        PCM_PARTIAL_RESOURCE_LIST partial = &ResList->List[i].PartialResourceList;
        for (j = 0; j < partial->Count; ++j) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR desc = &partial->PartialDescriptors[j];
            if (desc->Type == CmResourceTypeMemory) {
                ULONG len = desc->u.Memory.Length;
                /* 855GM BAR0 = 128 MB aperture (>= 16 MB), BAR1 = 512 KB MMIO */
                if (len >= 0x01000000u && Adapter->Bar0Len == 0) {
                    Adapter->Bar0Phys = desc->u.Memory.Start;
                    Adapter->Bar0Len  = len;
                } else if (len >= 0x00040000u && len <= 0x00100000u && Adapter->Bar1Len == 0) {
                    Adapter->Bar1Phys = desc->u.Memory.Start;
                    Adapter->Bar1Len  = len;
                }
            }
        }
    }
}

static NTSTATUS
I855MapFrameBuffer(_In_ PI855_ADAPTER Adapter)
{
    ULONG needed;
    if (Adapter->FbBase) {
        return STATUS_SUCCESS;
    }

    needed = Adapter->NativePitch * Adapter->NativeHeight;
    needed = (needed + 0xFFFu) & ~0xFFFu;
    if (needed == 0) {
        return STATUS_INVALID_PARAMETER;
    }

    /* Try PAT Write-Combining first */
    Adapter->FbBase = (PUCHAR)MmMapIoSpace(Adapter->FbPhys, needed, MmWriteCombined);
    if (Adapter->FbBase) {
        Adapter->FbWriteCombined = TRUE;
        Adapter->FbSize = needed;
        return STATUS_SUCCESS;
    }

    Adapter->FbBase = (PUCHAR)MmMapIoSpace(Adapter->FbPhys, needed, MmNonCached);
    if (Adapter->FbBase) {
        Adapter->FbWriteCombined = FALSE;
        Adapter->FbSize = needed;
        return STATUS_SUCCESS;
    }

    return STATUS_INSUFFICIENT_RESOURCES;
}

/* =========================================================================
 * 855GM Dynamic GTT Aperture, PRB0 Ring Buffer & GPU BO Manager
 * ========================================================================= */

static __forceinline VOID
I855GttWritePte(_In_ PI855_ADAPTER Adapter, _In_ ULONG GttPage, _In_ ULONG PhysAddr)
{
    if (Adapter->MmioBase && GttPage < I855_GTT_TOTAL_PAGES) {
        I855WriteReg(Adapter, I855_REG_GTT_BASE + (GttPage * 4u), (PhysAddr & 0xFFFFF000u) | 1u);
    }
}

static __forceinline VOID
I855GttFlushWrites(_In_ PI855_ADAPTER Adapter)
{
    if (Adapter->MmioBase) {
        (VOID)I855ReadReg(Adapter, I855_REG_PGETBL_CTL);
    }
}

static BOOLEAN
I855GttBitmapTest(_In_ PI855_ADAPTER Adapter, _In_ ULONG Bit)
{
    return (Adapter->GttBitmap[Bit >> 3] & (1u << (Bit & 7u))) != 0;
}

static VOID
I855GttBitmapSet(_In_ PI855_ADAPTER Adapter, _In_ ULONG Bit)
{
    Adapter->GttBitmap[Bit >> 3] |= (UCHAR)(1u << (Bit & 7u));
}

static VOID
I855GttBitmapClear(_In_ PI855_ADAPTER Adapter, _In_ ULONG Bit)
{
    Adapter->GttBitmap[Bit >> 3] &= (UCHAR)~(1u << (Bit & 7u));
}

static BOOLEAN
I855GttAllocRangeLocked(_In_ PI855_ADAPTER Adapter, _In_ ULONG NumPages, _Out_ PULONG OutStartPage)
{
    ULONG run = 0, runStart = 0, i;

    *OutStartPage = 0;
    if (NumPages == 0 || NumPages > Adapter->FreeDynGttPages) {
        return FALSE;
    }

    for (i = 0; i < I855_GTT_DYN_PAGES; ++i) {
        if (!I855GttBitmapTest(Adapter, i)) {
            if (run == 0) {
                runStart = i;
            }
            run++;
            if (run == NumPages) {
                ULONG j;
                for (j = 0; j < NumPages; ++j) {
                    I855GttBitmapSet(Adapter, runStart + j);
                }
                Adapter->FreeDynGttPages -= NumPages;
                *OutStartPage = I855_GTT_DYN_START + runStart;
                return TRUE;
            }
        } else {
            run = 0;
        }
    }
    return FALSE;
}

static VOID
I855GttFreeRangeLocked(_In_ PI855_ADAPTER Adapter, _In_ ULONG StartPage, _In_ ULONG NumPages)
{
    ULONG i, rel;
    ULONG scratchPhys = Adapter->ScratchPhys.LowPart;

    if (StartPage < I855_GTT_DYN_START || StartPage + NumPages > I855_GTT_TOTAL_PAGES) {
        return;
    }
    rel = StartPage - I855_GTT_DYN_START;
    for (i = 0; i < NumPages; ++i) {
        if (scratchPhys != 0) {
            I855GttWritePte(Adapter, StartPage + i, scratchPhys);
        }
        if (I855GttBitmapTest(Adapter, rel + i)) {
            I855GttBitmapClear(Adapter, rel + i);
            Adapter->FreeDynGttPages++;
        }
    }
    I855GttFlushWrites(Adapter);
}

static ULONG
I855GpuWaitSeqnoLocked(_In_ PI855_ADAPTER Adapter, _In_ ULONG TargetSeqno, _In_ ULONG TimeoutMs)
{
    ULONG elapsedMs = 0, spin;
    volatile ULONG* hwsSeq = Adapter->HwsCpuVa ? (volatile ULONG*)&Adapter->HwsCpuVa[I855_HWS_SEQNO_DWORD] : NULL;

    if (!Adapter->RingReady || !hwsSeq) {
        return I855_ESC_ERR_NO_RING;
    }

    /* Fast sub-millisecond poll first (~2 ms max) for 60 FPS low latency */
    for (spin = 0; spin < 400; ++spin) {
        if ((LONG)(*hwsSeq - TargetSeqno) >= 0) {
            return I855_ESC_OK;
        }
        KeStallExecutionProcessor(5);
    }

    /* Sleep-poll up to TimeoutMs */
    while (elapsedMs < TimeoutMs) {
        if ((LONG)(*hwsSeq - TargetSeqno) >= 0) {
            return I855_ESC_OK;
        }
        if (Adapter->MmioBase && (I855ReadReg(Adapter, I855_REG_ESR) & ~Adapter->BaselineEsr) != 0u) {
            return I855_ESC_ERR_TIMEOUT;
        }
        I855SleepMs(1);
        elapsedMs++;
    }

    if ((LONG)(*hwsSeq - TargetSeqno) >= 0) {
        return I855_ESC_OK;
    }
    return I855_ESC_ERR_TIMEOUT;
}

static ULONG
I855GpuWaitRingSpaceLocked(_In_ PI855_ADAPTER Adapter, _In_ ULONG NeededBytes)
{
    ULONG spin, waitMs = 0;
    for (spin = 0; spin < 200u; ++spin) {
        ULONG head = I855ReadReg(Adapter, I855_REG_PRB0_HEAD) & I855_RING_HEAD_MASK;
        ULONG freeBytes = (head - Adapter->RingTail - 1u) & I855_RING_MASK;
        if (freeBytes >= NeededBytes) {
            return I855_ESC_OK;
        }
        KeStallExecutionProcessor(10);
    }
    while (waitMs < 3000u) {
        ULONG head = I855ReadReg(Adapter, I855_REG_PRB0_HEAD) & I855_RING_HEAD_MASK;
        ULONG freeBytes = (head - Adapter->RingTail - 1u) & I855_RING_MASK;
        if (freeBytes >= NeededBytes) {
            return I855_ESC_OK;
        }
        if (Adapter->MmioBase && (I855ReadReg(Adapter, I855_REG_ESR) & ~Adapter->BaselineEsr) != 0u) {
            return I855_ESC_ERR_TIMEOUT;
        }
        I855SleepMs(1);
        waitMs++;
    }
    return I855_ESC_ERR_TIMEOUT;
}

static __forceinline VOID
I855RingEmit(_In_ PI855_ADAPTER Adapter, _In_ ULONG Dword)
{
    PULONG ringVa = Adapter->RingGttVa ? Adapter->RingGttVa : Adapter->RingCpuVa;
    ringVa[Adapter->RingTail >> 2] = Dword;
    Adapter->RingTail = (Adapter->RingTail + 4u) & I855_RING_MASK;
}

static ULONG
I855GpuSubmitLocked(
    _In_ PI855_ADAPTER Adapter,
    _In_reads_(NumDwords) const ULONG* Dwords,
    _In_ ULONG NumDwords,
    _In_ ULONG Flags,
    _Out_opt_ PULONG OutSeqno
    );

static BOOLEAN
I855ResetGpuRingLocked(_In_ PI855_ADAPTER Adapter)
{
    ULONG i, ctl, probeSeq = 0u;
    ULONG noopCmd = I855_MI_NOOP;
    PULONG ringVa;

    if (!Adapter->MmioBase || !Adapter->RingCpuVa) {
        return FALSE;
    }

    /* 1. Stop ring via MI_MODE STOP_RING and wait for MODE_IDLE */
    I855WriteReg(Adapter, I855_REG_MI_MODE, (1u << 24) | (1u << 8));
    (VOID)I855ReadReg(Adapter, I855_REG_MI_MODE);
    for (i = 0; i < 100u; ++i) {
        if (I855ReadReg(Adapter, I855_REG_MI_MODE) & (1u << 9)) {
            break;
        }
        KeStallExecutionProcessor(50);
    }

    /* 2. Empty ring before disabling (matches Linux stop_ring) */
    I855WriteReg(Adapter, I855_REG_PRB0_HEAD,
                 I855ReadReg(Adapter, I855_REG_PRB0_TAIL) & I855_RING_HEAD_MASK);
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_HEAD);

    /* 3. Disable ring */
    I855WriteReg(Adapter, I855_REG_PRB0_CTL, 0u);
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_CTL);

    /* 4. Reset ring registers */
    I855WriteReg(Adapter, I855_REG_PRB0_HEAD, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_TAIL, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_START, 0u);

    /* 5. Clear latched error state (W1C) and record any sticky read-only silicon ESR bits */
    I855WriteReg(Adapter, I855_REG_EIR, 0xFFFFFFFFu);
    I855WriteReg(Adapter, I855_REG_PGETBL_ER, 0xFFFFFFFFu);
    I855WriteReg(Adapter, I855_REG_ESR, 0xFFFFFFFFu);
    Adapter->BaselineEsr = I855ReadReg(Adapter, I855_REG_ESR);

    /* 6. Clear STOP_RING */
    I855WriteReg(Adapter, I855_REG_MI_MODE, (1u << 24));
    (VOID)I855ReadReg(Adapter, I855_REG_MI_MODE);

    /* 7. Zero ring buffer & reset HWS breadcrumbs */
    ringVa = Adapter->RingGttVa ? Adapter->RingGttVa : Adapter->RingCpuVa;
    RtlZeroMemory(ringVa, I855_RING_SIZE);
    if (Adapter->HwsCpuVa) {
        Adapter->HwsCpuVa[I855_HWS_SEQNO_DWORD] = 0u;
        Adapter->HwsCpuVa[I855_HWS_SCRATCH_DWORD] = 0u;
    }
    Adapter->RingTail = 0u;
    Adapter->LastSeqno = 0u;
    KeMemoryBarrier();
    I855ChipsetFlush(Adapter);

    /* 8. Re-program HWS_PGA & PRB0 and re-enable (matches Linux xcs_resume) */
    I855WriteReg(Adapter, I855_REG_HWS_PGA, Adapter->HwsPhys.LowPart & 0xFFFFF000u);
    I855WriteReg(Adapter, I855_REG_PRB0_START, I855_GTT_RING_PAGE * 4096u);
    for (i = 0; i < 500u; ++i) {
        I855WriteReg(Adapter, I855_REG_PRB0_HEAD, 0u);
        if ((I855ReadReg(Adapter, I855_REG_PRB0_HEAD) & I855_RING_HEAD_MASK) == 0u) {
            break;
        }
        KeStallExecutionProcessor(50);
    }
    I855WriteReg(Adapter, I855_REG_PRB0_TAIL, 0u);
    ctl = ((I855_RING_SIZE - 4096u) & 0x001FF000u) | 1u;
    I855WriteReg(Adapter, I855_REG_PRB0_CTL, ctl);
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_CTL);

    /* 9. Prove PRB0 is alive with a 1-dword MI_NOOP breadcrumb probe */
    Adapter->RingReady = TRUE;
    if (I855GpuSubmitLocked(Adapter, &noopCmd, 1u, I855_EXEC_FLUSH, &probeSeq) == I855_ESC_OK &&
        I855GpuWaitSeqnoLocked(Adapter, probeSeq, 250u) == I855_ESC_OK) {
        Adapter->RingReady = TRUE;
        return TRUE;
    }
    Adapter->RingReady = FALSE;
    return FALSE;
}

static ULONG
I855GpuSubmitLocked(
    _In_ PI855_ADAPTER Adapter,
    _In_reads_(NumDwords) const ULONG* Dwords,
    _In_ ULONG NumDwords,
    _In_ ULONG Flags,
    _Out_opt_ PULONG OutSeqno
    )
{
    ULONG i, extraDwords, cmdBytes, padBytes, totalBytes, seqno, err, lastIdx;

    if (!Adapter->RingReady || !Adapter->RingCpuVa || !Adapter->HwsCpuVa) {
        return I855_ESC_ERR_NO_RING;
    }
    if (Adapter->MmioBase && (I855ReadReg(Adapter, I855_REG_ESR) & ~Adapter->BaselineEsr) != 0u) {
        return I855_ESC_ERR_TIMEOUT;
    }
    if (NumDwords > I855_MAX_EXEC_DWORDS) {
        return I855_ESC_ERR_BAD_PARAM;
    }

    /* Short-circuit empty idle sync when hardware has already retired LastSeqno */
    if (NumDwords == 0 &&
        *(volatile ULONG*)&Adapter->HwsCpuVa[I855_HWS_SEQNO_DWORD] == Adapter->LastSeqno) {
        if (OutSeqno) {
            *OutSeqno = Adapter->LastSeqno;
        }
        return I855_ESC_OK;
    }

    /* Overhead: optional MI_FLUSH (1) + 4x scratch store (12) + 2x seqno store (6) + QWORD pad (1) */
    extraDwords = ((Flags & I855_EXEC_FLUSH) ? 1u : 0u) + 19u;
    cmdBytes = (NumDwords + extraDwords) * 4u;
    if ((cmdBytes & 7u) != 0) {
        cmdBytes += 4u;
    }

    /* Gen 2 ring-wrap erratum workaround (mirrors Linux i915 intel_ring_begin):
     * never split a command or inline _3DPRIMITIVE across the end of PRB0;
     * pad tail to 0x00000 with MI_NOOP whenever a batch would near I855_RING_SIZE. */
    padBytes = 0u;
    if (Adapter->RingTail > 0u &&
        (Adapter->RingTail + cmdBytes) > (I855_RING_SIZE - 128u)) {
        padBytes = I855_RING_SIZE - Adapter->RingTail;
    }

    totalBytes = padBytes + cmdBytes + 512u;
    if (totalBytes >= I855_RING_SIZE) {
        return I855_ESC_ERR_BAD_PARAM;
    }

    err = I855GpuWaitRingSpaceLocked(Adapter, totalBytes);
    if (err != I855_ESC_OK) {
        return err;
    }

    for (i = 0; i < (padBytes >> 2); ++i) {
        I855RingEmit(Adapter, I855_MI_NOOP);
    }

    for (i = 0; i < NumDwords; ++i) {
        I855RingEmit(Adapter, Dwords[i]);
    }

    if (Flags & I855_EXEC_FLUSH) {
        I855RingEmit(Adapter, I855_MI_FLUSH_ALL);
    }

    seqno = ++Adapter->LastSeqno;
    if (seqno == 0) {
        seqno = ++Adapter->LastSeqno;
    }

    /* Gen 2 breadcrumb (mirrors Linux gen2_emit_breadcrumb): flush posted writes via
     * 4x HWS scratch stores followed by 2x HWS seqno stores. */
    for (i = 0; i < 4u; ++i) {
        I855RingEmit(Adapter, I855_MI_STORE_DATA_INDEX);
        I855RingEmit(Adapter, I855_HWS_SCRATCH_DWORD << 2);
        I855RingEmit(Adapter, seqno);
    }
    for (i = 0; i < 2u; ++i) {
        I855RingEmit(Adapter, I855_MI_STORE_DATA_INDEX);
        I855RingEmit(Adapter, I855_HWS_SEQNO_DWORD << 2);
        I855RingEmit(Adapter, seqno);
    }

    /* Ensure PRB0_TAIL is 8-byte (QWORD) aligned */
    if ((Adapter->RingTail & 4u) != 0) {
        I855RingEmit(Adapter, I855_MI_NOOP);
    }

    /* Prefetch-window poison guard: fill 64 bytes (2 Gen 2 cachelines) past PRB0_TAIL
     * with MI_NOOP without advancing PRB0_TAIL, then flush chipset write buffers. */
    {
        PULONG ringVa = Adapter->RingGttVa ? Adapter->RingGttVa : Adapter->RingCpuVa;
        for (i = 0; i < 16u; ++i) {
            ULONG off = (Adapter->RingTail + (i * 4u)) & I855_RING_MASK;
            ringVa[off >> 2] = I855_MI_NOOP;
        }
        KeMemoryBarrier();
        lastIdx = ((Adapter->RingTail + 60u) & I855_RING_MASK) >> 2;
        (VOID)(*(volatile ULONG*)&ringVa[lastIdx]);
    }
    I855ChipsetFlush(Adapter);
    I855WriteReg(Adapter, I855_REG_PRB0_TAIL, Adapter->RingTail);
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_TAIL);

    Adapter->SubmittedBatches++;
    if (OutSeqno) {
        *OutSeqno = seqno;
    }

    if (Flags & I855_EXEC_WAIT_IDLE) {
        return I855GpuWaitSeqnoLocked(Adapter, seqno, 3000u);
    }
    return I855_ESC_OK;
}

/* =========================================================================
 * Intel 855GM Hardware YUV Video Overlay Engine (Pipe B, Gen 2)
 * ========================================================================= */

static const USHORT g_I855OvlYHorizCoeffs[I855_OVL_N_PHASES][I855_OVL_N_HORIZ_Y_TAPS] = {
    { 0x3000u, 0xB4A0u, 0x1930u, 0x1920u, 0xB4A0u },
    { 0x3000u, 0xB500u, 0x19D0u, 0x1880u, 0xB440u },
    { 0x3000u, 0xB540u, 0x1A88u, 0x2F80u, 0xB3E0u },
    { 0x3000u, 0xB580u, 0x1B30u, 0x2E20u, 0xB380u },
    { 0x3000u, 0xB5C0u, 0x1BD8u, 0x2CC0u, 0xB320u },
    { 0x3020u, 0xB5E0u, 0x1C60u, 0x2B80u, 0xB2C0u },
    { 0x3020u, 0xB5E0u, 0x1CF8u, 0x2A20u, 0xB260u },
    { 0x3020u, 0xB5E0u, 0x1D80u, 0x28E0u, 0xB200u },
    { 0x3020u, 0xB5C0u, 0x1E08u, 0x3F40u, 0xB1C0u },
    { 0x3020u, 0xB580u, 0x1E78u, 0x3CE0u, 0xB160u },
    { 0x3040u, 0xB520u, 0x1ED8u, 0x3AA0u, 0xB120u },
    { 0x3040u, 0xB4A0u, 0x1F30u, 0x3880u, 0xB0E0u },
    { 0x3040u, 0xB400u, 0x1F78u, 0x3680u, 0xB0A0u },
    { 0x3020u, 0xB340u, 0x1FB8u, 0x34A0u, 0xB060u },
    { 0x3020u, 0xB240u, 0x1FE0u, 0x32E0u, 0xB040u },
    { 0x3020u, 0xB140u, 0x1FF8u, 0x3160u, 0xB020u },
    { 0xB000u, 0x3000u, 0x0800u, 0x3000u, 0xB000u },
};

static const USHORT g_I855OvlUvHorizCoeffs[I855_OVL_N_PHASES][I855_OVL_N_HORIZ_UV_TAPS] = {
    { 0x3000u, 0x1800u, 0x1800u },
    { 0xB000u, 0x18D0u, 0x2E60u },
    { 0xB000u, 0x1990u, 0x2CE0u },
    { 0xB020u, 0x1A68u, 0x2B40u },
    { 0xB040u, 0x1B20u, 0x29E0u },
    { 0xB060u, 0x1BD8u, 0x2880u },
    { 0xB080u, 0x1C88u, 0x3E60u },
    { 0xB0A0u, 0x1D28u, 0x3C00u },
    { 0xB0C0u, 0x1DB8u, 0x39E0u },
    { 0xB0E0u, 0x1E40u, 0x37E0u },
    { 0xB100u, 0x1EB8u, 0x3620u },
    { 0xB100u, 0x1F18u, 0x34A0u },
    { 0xB100u, 0x1F68u, 0x3360u },
    { 0xB0E0u, 0x1FA8u, 0x3240u },
    { 0xB0C0u, 0x1FE0u, 0x3140u },
    { 0xB060u, 0x1FF0u, 0x30A0u },
    { 0x3000u, 0x0800u, 0x3000u },
};

static ULONG
I855OvlCalcSwidthSw(_In_ ULONG Offset, _In_ ULONG WidthBytes)
{
    ULONG sw = ((Offset & 31u) + WidthBytes + 31u) & ~31u;
    if (sw < 32u) {
        return 0u;
    }
    return (sw - 32u) >> 3;
}

static VOID
I855OverlayLoadFilterCoeffs(_In_ PI855_OVERLAY_REGS Regs)
{
    RtlCopyMemory(Regs->Y_HCOEFS, g_I855OvlYHorizCoeffs, sizeof(g_I855OvlYHorizCoeffs));
    RtlCopyMemory(Regs->UV_HCOEFS, g_I855OvlUvHorizCoeffs, sizeof(g_I855OvlUvHorizCoeffs));
}

static VOID
I855OverlayOffLocked(_In_ PI855_ADAPTER Adapter)
{
    ULONG cmd[6];
    ULONG flipAddr;

    if (!Adapter->OverlayActive || !Adapter->OverlayRegsVa) {
        Adapter->OverlayActive = FALSE;
        Adapter->OverlayOwnerPid = 0u;
        Adapter->OverlayBoHandle = 0u;
        return;
    }

    Adapter->OverlayRegsVa->OCMD = 0u;
    flipAddr = Adapter->OverlayRegsPhys.LowPart | I855_OFC_UPDATE;

    if (Adapter->RingReady) {
        cmd[0] = I855_MI_OVERLAY_FLIP | I855_MI_OVERLAY_CONTINUE;
        cmd[1] = flipAddr;
        cmd[2] = I855_MI_WAIT_FOR_EVENT | I855_MI_WAIT_OVERLAY_FLIP;
        cmd[3] = I855_MI_OVERLAY_FLIP | I855_MI_OVERLAY_OFF;
        cmd[4] = flipAddr;
        cmd[5] = I855_MI_WAIT_FOR_EVENT | I855_MI_WAIT_OVERLAY_FLIP;
        (VOID)I855GpuSubmitLocked(Adapter, cmd, 6u, I855_EXEC_WAIT_IDLE, NULL);
    }

    Adapter->OverlayActive    = FALSE;
    Adapter->OverlayOwnerPid  = 0u;
    Adapter->OverlayBoHandle  = 0u;
    Adapter->OverlayOldXScale = 0u;
    Adapter->OverlayOldYScale = 0u;
}

static ULONG
I855OverlayPutLocked(_In_ PI855_ADAPTER Adapter, _Inout_ I855_ESC_OVERLAY* Req, _In_ ULONG CallerPid)
{
    PI855_OVERLAY_REGS regs = Adapter->OverlayRegsVa;
    PI855_BO bo;
    ULONG uvHScale, uvVScale, tmpWidth, swidth, swidthsw, sheight, ostride;
    ULONG xscale, yscale, xscaleUV, yscaleUV, ocmd, err;
    ULONG dstX, dstY, dstW, dstH;
    ULONG srcScrW = Adapter->SourceWidth ? Adapter->SourceWidth : Adapter->NativeWidth;
    ULONG srcScrH = Adapter->SourceHeight ? Adapter->SourceHeight : Adapter->NativeHeight;
    I855_SCALE_MODE scaleMode = Adapter->ScaleMode;
    BOOLEAN scaleChanged = FALSE;
    ULONG cmd[4];

    if (!Adapter->RingReady || !Adapter->OverlayReady || !regs) {
        return I855_ESC_ERR_NO_RING;
    }
    if (!Adapter->PanelPoweredOn || !Adapter->SourceVisible) {
        return I855_ESC_ERR_POWER_OFF;
    }
    if (Req->BoHandle == 0u || Req->BoHandle > I855_MAX_BOS ||
        Req->Format > I855_OVL_FMT_I420 ||
        Req->SrcWidth < 20u || Req->SrcHeight < 12u ||
        Req->SrcWidth > 2048u || Req->SrcHeight > 2046u ||
        (Req->SrcWidth & 1u) != 0u || (Req->SrcHeight & 1u) != 0u ||
        Req->DstWidth < 2u || Req->DstHeight < 2u ||
        Req->DstX >= srcScrW || Req->DstY >= srcScrH ||
        Req->DstX + Req->DstWidth > srcScrW ||
        Req->DstY + Req->DstHeight > srcScrH) {
        return I855_ESC_ERR_BAD_PARAM;
    }

    dstX = Req->DstX;
    dstY = Req->DstY;
    dstW = Req->DstWidth;
    dstH = Req->DstHeight;
    if (scaleMode == I855ScaleCentered) {
        dstX += Adapter->CenterOffsetX;
        dstY += Adapter->CenterOffsetY;
    } else if (scaleMode == I855ScaleStretched &&
               (srcScrW != Adapter->NativeWidth || srcScrH != Adapter->NativeHeight)) {
        ULONG dstR = (((Req->DstX + Req->DstWidth) * Adapter->NativeWidth) + srcScrW - 1u) / srcScrW;
        ULONG dstB = (((Req->DstY + Req->DstHeight) * Adapter->NativeHeight) + srcScrH - 1u) / srcScrH;
        dstX = (Req->DstX * Adapter->NativeWidth) / srcScrW;
        dstY = (Req->DstY * Adapter->NativeHeight) / srcScrH;
        if (dstR > Adapter->NativeWidth)  dstR = Adapter->NativeWidth;
        if (dstB > Adapter->NativeHeight) dstB = Adapter->NativeHeight;
        dstW = (dstR > dstX) ? (dstR - dstX) : 0u;
        dstH = (dstB > dstY) ? (dstB - dstY) : 0u;
    }

    if (dstW < 2u || dstH < 2u ||
        dstX >= Adapter->NativeWidth || dstY >= Adapter->NativeHeight ||
        dstX + dstW > Adapter->NativeWidth ||
        dstY + dstH > Adapter->NativeHeight) {
        return I855_ESC_ERR_BAD_PARAM;
    }
    /* Hardware downscale limit is 8.0x */
    if ((Req->SrcWidth / dstW) > 7u || (Req->SrcHeight / dstH) > 7u) {
        return I855_ESC_ERR_BAD_PARAM;
    }
    /* Gen 2 855GM overlay stride must be a multiple of 64 bytes */
    if (Req->StrideY == 0u || (Req->StrideY & 63u) != 0u || Req->StrideY > 8192u) {
        return I855_ESC_ERR_BAD_PARAM;
    }

    bo = &Adapter->Bos[Req->BoHandle - 1u];
    if (!bo->InUse) {
        return I855_ESC_ERR_BAD_HANDLE;
    }

    if (Req->Format == I855_OVL_FMT_YUY2) {
        uvHScale = 2u;
        uvVScale = 1u;
        tmpWidth = Req->SrcWidth * 2u;
        if (Req->StrideY < tmpWidth || (Req->OffsetY & 3u) != 0u ||
            Req->OffsetY + Req->StrideY * Req->SrcHeight > bo->Size) {
            return I855_ESC_ERR_BAD_PARAM;
        }
    } else {
        uvHScale = 2u;
        uvVScale = 2u;
        tmpWidth = Req->SrcWidth;
        if (Req->StrideY < Req->SrcWidth || Req->StrideY > 4096u ||
            Req->StrideUV == 0u || (Req->StrideUV & 63u) != 0u ||
            Req->StrideUV < (Req->SrcWidth / 2u) || Req->StrideUV > 2048u ||
            Req->OffsetY + Req->StrideY * Req->SrcHeight > bo->Size ||
            Req->OffsetU + Req->StrideUV * (Req->SrcHeight / 2u) > bo->Size ||
            Req->OffsetV + Req->StrideUV * (Req->SrcHeight / 2u) > bo->Size) {
            return I855_ESC_ERR_BAD_PARAM;
        }
    }

    /* Turn overlay engine on if currently inactive (Pipe B, OCMD=0 first) */
    if (!Adapter->OverlayActive) {
        regs->OCMD    = 0u;
        regs->OCONFIG = I855_OCONF_PIPE_B;
        regs->OCLRC0  = (75u << 18) | ((ULONG)(UCHAR)(-19));
        regs->OCLRC1  = 146u;
        I855OverlayLoadFilterCoeffs(regs);

        cmd[0] = I855_MI_OVERLAY_FLIP | I855_MI_OVERLAY_ON;
        cmd[1] = Adapter->OverlayRegsPhys.LowPart | I855_OFC_UPDATE;
        cmd[2] = I855_MI_WAIT_FOR_EVENT | I855_MI_WAIT_OVERLAY_FLIP;
        cmd[3] = I855_MI_NOOP;
        err = I855GpuSubmitLocked(Adapter, cmd, 4u, I855_EXEC_WAIT_IDLE, NULL);
        if (err != I855_ESC_OK) {
            return err;
        }
        Adapter->OverlayActive    = TRUE;
        Adapter->OverlayOldXScale = 0u;
        Adapter->OverlayOldYScale = 0u;
    }

    regs->DWINPOS = ((dstY & 0xFFFFu) << 16) | (dstX & 0xFFFFu);
    regs->DWINSZ  = ((dstH & 0xFFFFu) << 16) | (dstW & 0xFFFFu);

    swidth   = Req->SrcWidth;
    swidthsw = I855OvlCalcSwidthSw(Req->OffsetY, tmpWidth);
    sheight  = Req->SrcHeight;
    regs->OBUF_0Y = bo->GttOffset + Req->OffsetY;
    ostride  = Req->StrideY;

    if (Req->Format == I855_OVL_FMT_I420) {
        ULONG uvW = Req->SrcWidth / 2u;
        ULONG uvH = Req->SrcHeight / 2u;
        ULONG swU = I855OvlCalcSwidthSw(Req->OffsetU, uvW);
        ULONG swV = I855OvlCalcSwidthSw(Req->OffsetV, uvW);
        swidth   |= (uvW << 16);
        sheight  |= (uvH << 16);
        swidthsw |= (((swU > swV) ? swU : swV) << 16);
        regs->OBUF_0U = bo->GttOffset + Req->OffsetU;
        regs->OBUF_0V = bo->GttOffset + Req->OffsetV;
        ostride  |= (Req->StrideUV << 16);
    } else {
        regs->OBUF_0U = 0u;
        regs->OBUF_0V = 0u;
    }

    regs->SWIDTH   = swidth;
    regs->SWIDTHSW = swidthsw;
    regs->SHEIGHT  = sheight;
    regs->OSTRIDE  = ostride;

    /* 12-bit fixed-point scaling ratios (exact match to Linux intel_overlay.c) */
    xscale = ((Req->SrcWidth - 1u) << 12) / dstW;
    yscale = ((Req->SrcHeight - 1u) << 12) / dstH;
    xscaleUV = xscale / uvHScale;
    yscaleUV = yscale / uvVScale;
    xscale   = xscaleUV * uvHScale;
    yscale   = yscaleUV * uvVScale;

    if (xscale != Adapter->OverlayOldXScale || yscale != Adapter->OverlayOldYScale) {
        scaleChanged = TRUE;
        Adapter->OverlayOldXScale = xscale;
        Adapter->OverlayOldYScale = yscale;
    }

    regs->YRGBSCALE = ((yscale & 0xFFFu) << 20) | ((xscale >> 12) << 16) | ((xscale & 0xFFFu) << 3);
    regs->UVSCALE   = ((yscaleUV & 0xFFFu) << 20) | ((xscaleUV >> 12) << 16) | ((xscaleUV & 0xFFFu) << 3);
    regs->UVSCALEV  = ((yscale >> 12) << 16) | (yscaleUV >> 12);

    if (scaleChanged) {
        I855OverlayLoadFilterCoeffs(regs);
    }

    if (Req->Flags & I855_OVL_FLAG_COLORKEY) {
        regs->DCLRKV = Req->ColorKey & 0x00FFFFFFu;
        regs->DCLRKM = I855_DST_KEY_ENABLE;
    } else {
        regs->DCLRKV = 0u;
        regs->DCLRKM = 0u;
    }

    ocmd = I855_OCMD_ENABLE | I855_OCMD_BUF_TYPE_FRAME | I855_OCMD_BUFFER0;
    ocmd |= (Req->Format == I855_OVL_FMT_I420) ? I855_OCMD_YUV_420_PLANAR : I855_OCMD_YUV_422_PACKED;
    regs->OCMD = ocmd;

    /* Posting read from uncached overlay page before MI_OVERLAY_FLIP */
    (VOID)(*(volatile ULONG*)&regs->OCMD);

    cmd[0] = I855_MI_OVERLAY_FLIP | I855_MI_OVERLAY_CONTINUE;
    cmd[1] = Adapter->OverlayRegsPhys.LowPart | (scaleChanged ? I855_OFC_UPDATE : 0u);
    cmd[2] = I855_MI_WAIT_FOR_EVENT | I855_MI_WAIT_OVERLAY_FLIP;
    cmd[3] = I855_MI_NOOP;
    err = I855GpuSubmitLocked(Adapter, cmd, 4u, I855_EXEC_WAIT_IDLE, NULL);

    Adapter->OverlayOwnerPid = CallerPid;
    Adapter->OverlayBoHandle = Req->BoHandle;
    Req->Dovsta = Adapter->MmioBase ? I855ReadReg(Adapter, I855_REG_DOVSTA) : 0u;
    return err;
}

static VOID
I855BoDestroyLocked(_In_ PI855_ADAPTER Adapter, _In_ PI855_BO Bo)
{
    if (!Bo->InUse) {
        return;
    }
    I855GttFreeRangeLocked(Adapter, Bo->GttStartPage, Bo->NumPages);
    if (Bo->IsContiguous) {
        if (Bo->KernelVa) {
            MmFreeContiguousMemorySpecifyCache(Bo->KernelVa, Bo->Size,
                                                (Bo->PhysAddr.HighPart == 1) ? MmNonCached : MmWriteCombined);
        }
    } else {
        if (Bo->KernelVa && Bo->Mdl) {
            MmUnmapLockedPages(Bo->KernelVa, Bo->Mdl);
        }
        if (Bo->Mdl) {
            MmFreePagesFromMdl(Bo->Mdl);
            IoFreeMdl(Bo->Mdl);
        }
    }
    RtlZeroMemory(Bo, sizeof(*Bo));
    if (Adapter->ActiveBoCount > 0) {
        Adapter->ActiveBoCount--;
    }
}

static VOID
I855GpuInit(_In_ PI855_ADAPTER Adapter)
{
    PHYSICAL_ADDRESS lowAddr, highAddr, boundaryAddr;
    ULONG i, pgetbl, ctl;

    if (!Adapter->MmioBase || Adapter->Bar1Len < 0x30000u) {
        return;
    }

    pgetbl = I855ReadReg(Adapter, I855_REG_PGETBL_CTL);
    if ((pgetbl & 1u) == 0) {
        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_WARNING_LEVEL,
                   "i855kmdod: PGETBL_CTL=0x%08X not enabled; skipping PRB0 init\n", pgetbl);
        return;
    }

    lowAddr.QuadPart      = 0;
    highAddr.QuadPart     = 0xFFFFFFFFULL;
    boundaryAddr.QuadPart = 0;

    Adapter->RingCpuVa = (PULONG)MmAllocateContiguousMemorySpecifyCache(
                             I855_RING_SIZE, lowAddr, highAddr, boundaryAddr, MmNonCached);
    Adapter->HwsCpuVa = (PULONG)MmAllocateContiguousMemorySpecifyCache(
                            4096u, lowAddr, highAddr, boundaryAddr, MmNonCached);
    Adapter->ScratchCpuVa = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(
                                4096u, lowAddr, highAddr, boundaryAddr, MmNonCached);

    if (!Adapter->RingCpuVa || !Adapter->HwsCpuVa || !Adapter->ScratchCpuVa) {
        goto fail;
    }

    RtlZeroMemory(Adapter->RingCpuVa, I855_RING_SIZE);
    RtlZeroMemory(Adapter->HwsCpuVa, 4096u);
    RtlZeroMemory(Adapter->ScratchCpuVa, 4096u);

    Adapter->RingPhys    = MmGetPhysicalAddress(Adapter->RingCpuVa);
    Adapter->HwsPhys     = MmGetPhysicalAddress(Adapter->HwsCpuVa);
    Adapter->ScratchPhys = MmGetPhysicalAddress(Adapter->ScratchCpuVa);

    /* Stop PRB0 cleanly via MI_MODE STOP_RING before touching GTT / ring registers */
    I855WriteReg(Adapter, I855_REG_MI_MODE, (1u << 24) | (1u << 8)); /* _MASKED_BIT_ENABLE(STOP_RING) */
    (VOID)I855ReadReg(Adapter, I855_REG_MI_MODE);
    for (i = 0; i < 100u; ++i) {
        if (I855ReadReg(Adapter, I855_REG_MI_MODE) & (1u << 9)) break;
        KeStallExecutionProcessor(50);
    }
    I855WriteReg(Adapter, I855_REG_PRB0_CTL, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_HEAD, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_TAIL, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_START, 0u);
    I855WriteReg(Adapter, I855_REG_MI_MODE, (1u << 24)); /* _MASKED_BIT_DISABLE(STOP_RING) */
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_CTL);

    /* Map 128 KB PRB0 ring into GTT[8192..8223] (0x02000000) */
    for (i = 0; i < I855_RING_PAGES; ++i) {
        I855GttWritePte(Adapter, I855_GTT_RING_PAGE + i, Adapter->RingPhys.LowPart + (i * 4096u));
    }
    /* Map ALL gap + dynamic GTT pages [8224..32767] to zeroed Scratch page (safe MI_NOOP guard) */
    for (i = I855_GTT_RING_PAGE + I855_RING_PAGES; i < I855_GTT_TOTAL_PAGES; ++i) {
        I855GttWritePte(Adapter, i, Adapter->ScratchPhys.LowPart);
    }
    /* Map HWS & Scratch pages into their dedicated GTT slots */
    I855GttWritePte(Adapter, I855_GTT_HWS_PAGE, Adapter->HwsPhys.LowPart);
    I855GttWritePte(Adapter, I855_GTT_SCRATCH_PAGE, Adapter->ScratchPhys.LowPart);
    I855GttFlushWrites(Adapter);

    /* Map PRB0 through BAR0 GTT aperture (matches Linux i915 i915_vma_pin_iomap) */
    if (Adapter->Bar0Phys.QuadPart != 0 &&
        (I855_GTT_RING_PAGE * 4096u + I855_RING_SIZE) <= Adapter->Bar0Len) {
        PHYSICAL_ADDRESS ringGttPhys;
        ringGttPhys.QuadPart = Adapter->Bar0Phys.QuadPart + (ULONGLONG)(I855_GTT_RING_PAGE * 4096u);
        Adapter->RingGttVa = (PULONG)MmMapIoSpace(ringGttPhys, I855_RING_SIZE, MmWriteCombined);
        if (!Adapter->RingGttVa) {
            Adapter->RingGttVa = (PULONG)MmMapIoSpace(ringGttPhys, I855_RING_SIZE, MmNonCached);
        }
        if (Adapter->RingGttVa) {
            RtlZeroMemory(Adapter->RingGttVa, I855_RING_SIZE);
            KeMemoryBarrier();
        }
    }
    I855ChipsetFlush(Adapter);

    /* Program Hardware Status Page physical address (HWS_PGA) & clear errors */
    I855WriteReg(Adapter, I855_REG_HWS_PGA, Adapter->HwsPhys.LowPart & 0xFFFFF000u);
    I855WriteReg(Adapter, I855_REG_HWSTAM, 0xFFFFFFFFu);
    I855WriteReg(Adapter, I855_REG_EIR, 0xFFFFFFFFu);
    I855WriteReg(Adapter, I855_REG_PGETBL_ER, 0xFFFFFFFFu);
    I855WriteReg(Adapter, I855_REG_ESR, 0xFFFFFFFFu);
    Adapter->BaselineEsr = I855ReadReg(Adapter, I855_REG_ESR);

    /* Start PRB0 at GTT offset 0x02000000, size 128 KB */
    Adapter->RingTail = 0u;
    Adapter->LastSeqno = 0u;
    Adapter->SubmittedBatches = 0u;
    Adapter->FreeDynGttPages = I855_GTT_DYN_PAGES;
    RtlZeroMemory(Adapter->GttBitmap, sizeof(Adapter->GttBitmap));

    I855WriteReg(Adapter, I855_REG_PRB0_START, I855_GTT_RING_PAGE * 4096u);
    I855WriteReg(Adapter, I855_REG_PRB0_HEAD, 0u);
    I855WriteReg(Adapter, I855_REG_PRB0_TAIL, 0u);
    ctl = ((I855_RING_SIZE - 4096u) & 0x001FF000u) | 1u;
    I855WriteReg(Adapter, I855_REG_PRB0_CTL, ctl);
    (VOID)I855ReadReg(Adapter, I855_REG_PRB0_CTL);

    Adapter->RingReady = TRUE;
    {
        ULONG noopCmd = I855_MI_NOOP;
        ULONG probeSeq = 0u;
        if (I855GpuSubmitLocked(Adapter, &noopCmd, 1u, I855_EXEC_FLUSH, &probeSeq) != I855_ESC_OK ||
            I855GpuWaitSeqnoLocked(Adapter, probeSeq, 250u) != I855_ESC_OK) {
            Adapter->RingReady = FALSE;
        }
    }

    /* Allocate 4 KB non-cached contiguous register page for 855GM Hardware YUV Overlay */
    Adapter->OverlayRegsVa = (PI855_OVERLAY_REGS)MmAllocateContiguousMemorySpecifyCache(
                                 4096u, lowAddr, highAddr, boundaryAddr, MmNonCached);
    if (Adapter->OverlayRegsVa) {
        RtlZeroMemory(Adapter->OverlayRegsVa, 4096u);
        Adapter->OverlayRegsPhys = MmGetPhysicalAddress(Adapter->OverlayRegsVa);
        Adapter->OverlayRegsVa->OCLRC0 = (75u << 18) | ((ULONG)(UCHAR)(-19));
        Adapter->OverlayRegsVa->OCLRC1 = 146u;
        I855OverlayLoadFilterCoeffs(Adapter->OverlayRegsVa);
        Adapter->OverlayReady = TRUE;
    }

    DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
               "i855kmdod v1.3: PRB0 ready (GTT=0x%08X Phys=0x%08X HWS=0x%08X OVL=%u Phys=0x%08X DynPages=%u)\n",
               I855_GTT_RING_PAGE * 4096u, Adapter->RingPhys.LowPart,
               Adapter->HwsPhys.LowPart, Adapter->OverlayReady ? 1u : 0u,
               Adapter->OverlayRegsPhys.LowPart, Adapter->FreeDynGttPages);
    return;

fail:
    if (Adapter->RingGttVa) {
        MmUnmapIoSpace(Adapter->RingGttVa, I855_RING_SIZE);
        Adapter->RingGttVa = NULL;
    }
    if (Adapter->RingCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->RingCpuVa, I855_RING_SIZE, MmNonCached);
        Adapter->RingCpuVa = NULL;
    }
    if (Adapter->HwsCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->HwsCpuVa, 4096u, MmNonCached);
        Adapter->HwsCpuVa = NULL;
    }
    if (Adapter->ScratchCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->ScratchCpuVa, 4096u, MmNonCached);
        Adapter->ScratchCpuVa = NULL;
    }
}

static VOID
I855GpuShutdown(_In_ PI855_ADAPTER Adapter)
{
    ULONG i;

    ExAcquireFastMutex(&Adapter->GpuLock);

    if (Adapter->OverlayActive) {
        I855OverlayOffLocked(Adapter);
    }
    Adapter->OverlayReady = FALSE;

    if (Adapter->RingReady && Adapter->MmioBase) {
        if (Adapter->LastSeqno != 0) {
            (VOID)I855GpuWaitSeqnoLocked(Adapter, Adapter->LastSeqno, 250u);
        }
        I855WriteReg(Adapter, I855_REG_PRB0_CTL, 0u);
        I855WriteReg(Adapter, I855_REG_PRB0_HEAD, 0u);
        I855WriteReg(Adapter, I855_REG_PRB0_TAIL, 0u);
        I855WriteReg(Adapter, I855_REG_PRB0_START, 0u);
        (VOID)I855ReadReg(Adapter, I855_REG_PRB0_CTL);
    }
    Adapter->RingReady = FALSE;

    for (i = 0; i < I855_MAX_BOS; ++i) {
        if (Adapter->Bos[i].InUse) {
            I855BoDestroyLocked(Adapter, &Adapter->Bos[i]);
        }
    }

    if (Adapter->RingGttVa) {
        MmUnmapIoSpace(Adapter->RingGttVa, I855_RING_SIZE);
        Adapter->RingGttVa = NULL;
    }
    if (Adapter->RingCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->RingCpuVa, I855_RING_SIZE, MmNonCached);
        Adapter->RingCpuVa = NULL;
    }
    if (Adapter->HwsCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->HwsCpuVa, 4096u, MmNonCached);
        Adapter->HwsCpuVa = NULL;
    }
    if (Adapter->ScratchCpuVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->ScratchCpuVa, 4096u, MmNonCached);
        Adapter->ScratchCpuVa = NULL;
    }
    if (Adapter->OverlayRegsVa) {
        MmFreeContiguousMemorySpecifyCache(Adapter->OverlayRegsVa, 4096u, MmNonCached);
        Adapter->OverlayRegsVa = NULL;
    }

    ExReleaseFastMutex(&Adapter->GpuLock);
}

static VOID
I855UnmapHardware(_In_ PI855_ADAPTER Adapter)
{
    I855GpuShutdown(Adapter);

    if (Adapter->MmioBase) {
        I855SetVSyncHw(Adapter, FALSE);
    }

    if (Adapter->CursorCpuVa) {
        if (Adapter->MmioBase) {
            I855WriteReg(Adapter, I855_REG_CURBCNTR, MCURSOR_MODE_DISABLE);
            I855WriteReg(Adapter, I855_REG_CURBBASE, 0u);
        }
        MmFreeContiguousMemorySpecifyCache(Adapter->CursorCpuVa, CURSOR_BUF_BYTES, MmNonCached);
        Adapter->CursorCpuVa = NULL;
        Adapter->CursorPhys.QuadPart = 0;
        Adapter->CursorHasShape = FALSE;
        Adapter->CursorVisible = FALSE;
    }

    if (Adapter->FbBase) {
        MmUnmapIoSpace(Adapter->FbBase, Adapter->FbSize);
        Adapter->FbBase = NULL;
        Adapter->FbSize = 0;
    }

    if (Adapter->MmioBase) {
        MmUnmapIoSpace(Adapter->MmioBase, Adapter->Bar1Len);
        Adapter->MmioBase = NULL;
    }
}

/* =========================================================================
 * PnP & Lifecycle DDIs
 * ========================================================================= */

static NTSTATUS APIENTRY
I855AddDevice(
    _In_ PDEVICE_OBJECT PhysicalDeviceObject,
    _Outptr_ PVOID* MiniportDeviceContext
    )
{
    PI855_ADAPTER adapter;

    if (!PhysicalDeviceObject || !MiniportDeviceContext) {
        return STATUS_INVALID_PARAMETER;
    }

    adapter = (PI855_ADAPTER)ExAllocatePoolWithTag(NonPagedPool, sizeof(I855_ADAPTER), I855_TAG);
    if (!adapter) {
        return STATUS_NO_MEMORY;
    }

    RtlZeroMemory(adapter, sizeof(I855_ADAPTER));
    adapter->PhysicalDeviceObject = PhysicalDeviceObject;
    adapter->AdapterPowerState = PowerDeviceD0;
    adapter->MonitorPowerState = PowerDeviceD0;
    adapter->PanelPoweredOn = TRUE;
    adapter->SourceVisible = TRUE;
    ExInitializeFastMutex(&adapter->StateLock);
    ExInitializeFastMutex(&adapter->GpuLock);
    KeInitializeSpinLock(&adapter->CursorLock);

    *MiniportDeviceContext = adapter;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855RemoveDevice(_In_ PVOID MiniportDeviceContext)
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    if (adapter) {
        I855UnmapHardware(adapter);
        ExFreePoolWithTag(adapter, I855_TAG);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855StartDevice(
    _In_ PVOID MiniportDeviceContext,
    _In_ PDXGK_START_INFO DxgkStartInfo,
    _In_ PDXGKRNL_INTERFACE DxgkInterface,
    _Out_ PULONG NumberOfVideoPresentSources,
    _Out_ PULONG NumberOfChildren
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    DXGK_DEVICE_INFO devInfo;
    NTSTATUS status;
    ULONG pipeSrc, dspbBase, dspbStride, htot, vtot;
    PHYSICAL_ADDRESS lowAddr, highAddr, boundaryAddr;

    if (!adapter || !DxgkStartInfo || !DxgkInterface ||
        !NumberOfVideoPresentSources || !NumberOfChildren) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlCopyMemory(&adapter->StartInfo, DxgkStartInfo, sizeof(DXGK_START_INFO));
    RtlCopyMemory(&adapter->DxgkInterface, DxgkInterface, sizeof(DXGKRNL_INTERFACE));
    adapter->DeviceHandle = DxgkInterface->DeviceHandle;

    RtlZeroMemory(&devInfo, sizeof(devInfo));
    status = adapter->DxgkInterface.DxgkCbGetDeviceInformation(adapter->DeviceHandle, &devInfo);
    if (NT_SUCCESS(status)) {
        I855ParseTranslatedResources(adapter, devInfo.TranslatedResourceList);
    }

    RtlZeroMemory(&adapter->PostDisplayInfo, sizeof(adapter->PostDisplayInfo));
    status = adapter->DxgkInterface.DxgkCbAcquirePostDisplayOwnership(
                 adapter->DeviceHandle,
                 &adapter->PostDisplayInfo);
    if (!NT_SUCCESS(status)) {
        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_WARNING_LEVEL,
                   "i855kmdod: AcquirePostDisplayOwnership returned 0x%08X\n", status);
    }

    if (adapter->Bar1Phys.QuadPart != 0 && adapter->Bar1Len != 0) {
        adapter->MmioBase = (PUCHAR)MmMapIoSpace(adapter->Bar1Phys, adapter->Bar1Len, MmNonCached);
    }

    /* Immediately quiesce & mask all 855GM interrupts before dxgkrnl enables VSync */
    if (adapter->MmioBase) {
        I855SetVSyncHw(adapter, FALSE);

        adapter->SavedLvds       = I855ReadReg(adapter, I855_REG_LVDS);
        adapter->SavedDspbCntr   = I855ReadReg(adapter, I855_REG_DSPBCNTR);
        adapter->SavedDspbBase   = I855ReadReg(adapter, I855_REG_DSPBBASE);
        adapter->SavedDspbStride = I855ReadReg(adapter, I855_REG_DSPBSTRIDE);
        adapter->SavedDspbSize   = I855ReadReg(adapter, I855_REG_DSPBSIZE);
        adapter->SavedDpllB      = I855ReadReg(adapter, I855_REG_DPLL_B);
        adapter->SavedFpb0       = I855ReadReg(adapter, I855_REG_FPB0);
        adapter->SavedFpb1       = I855ReadReg(adapter, I855_REG_FPB1);
        adapter->SavedHTotalReg  = I855ReadReg(adapter, I855_REG_HTOTAL_B);
        adapter->SavedHBlankReg  = I855ReadReg(adapter, I855_REG_HBLANK_B);
        adapter->SavedHSyncReg   = I855ReadReg(adapter, I855_REG_HSYNC_B);
        adapter->SavedVTotalReg  = I855ReadReg(adapter, I855_REG_VTOTAL_B);
        adapter->SavedVBlankReg  = I855ReadReg(adapter, I855_REG_VBLANK_B);
        adapter->SavedVSyncReg   = I855ReadReg(adapter, I855_REG_VSYNC_B);
        adapter->SavedPipeBConf  = I855ReadReg(adapter, I855_REG_PIPEBCONF);
        adapter->SavedPpControl  = I855ReadReg(adapter, I855_REG_PP_CONTROL);
        pipeSrc                  = I855ReadReg(adapter, I855_REG_PIPEBSRC);
        htot                     = adapter->SavedHTotalReg;
        vtot                     = adapter->SavedVTotalReg;

        dspbBase   = adapter->SavedDspbBase;
        dspbStride = adapter->SavedDspbStride;

        if (pipeSrc != 0 && dspbStride >= 1024u) {
            adapter->NativeWidth  = ((pipeSrc >> 16) & 0xFFFFu) + 1u;
            adapter->NativeHeight = (pipeSrc & 0xFFFFu) + 1u;
            adapter->NativePitch  = dspbStride;
        }
        adapter->NativeHTotal = (htot != 0) ? (((htot >> 16) & 0xFFFFu) + 1u) : 1344u;
        adapter->NativeVTotal = (vtot != 0) ? (((vtot >> 16) & 0xFFFFu) + 1u) : 806u;
    } else {
        dspbBase = 0;
        adapter->NativeHTotal = 1344u;
        adapter->NativeVTotal = 806u;
    }

    if (adapter->NativeWidth == 0 || adapter->NativeHeight == 0 || adapter->NativePitch == 0) {
        if (adapter->PostDisplayInfo.Width != 0 && adapter->PostDisplayInfo.Height != 0) {
            adapter->NativeWidth  = adapter->PostDisplayInfo.Width;
            adapter->NativeHeight = adapter->PostDisplayInfo.Height;
            adapter->NativePitch  = adapter->PostDisplayInfo.Pitch;
        } else {
            adapter->NativeWidth  = 1024u;
            adapter->NativeHeight = 768u;
            adapter->NativePitch  = 1024u * 4u;
        }
    }
    if (adapter->NativeWidth > I855_MAX_NATIVE_WIDTH) {
        adapter->NativeWidth = I855_MAX_NATIVE_WIDTH;
    }
    if (adapter->NativeHeight > I855_MAX_NATIVE_HEIGHT) {
        adapter->NativeHeight = I855_MAX_NATIVE_HEIGHT;
    }

    adapter->ColorFormat  = D3DDDIFMT_A8R8G8B8;
    adapter->SourceWidth  = adapter->NativeWidth;
    adapter->SourceHeight = adapter->NativeHeight;
    adapter->ScaleMode    = I855ScaleIdentity;
    adapter->CurrentRefreshHz = 60u;
    adapter->RefreshOcSupported = (adapter->SavedDpllB == 0x90016000u &&
                                   adapter->SavedFpb0 == 0x00061207u &&
                                   adapter->NativeWidth == 1024u &&
                                   adapter->NativeHeight == 768u) ? TRUE : FALSE;

    if (adapter->PostDisplayInfo.PhysicAddress.QuadPart != 0) {
        adapter->FbPhys = adapter->PostDisplayInfo.PhysicAddress;
    } else if (adapter->Bar0Phys.QuadPart != 0) {
        adapter->FbPhys.QuadPart = adapter->Bar0Phys.QuadPart + (LONGLONG)dspbBase;
    } else {
        I855UnmapHardware(adapter);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    adapter->PostDisplayInfo.Width         = adapter->NativeWidth;
    adapter->PostDisplayInfo.Height        = adapter->NativeHeight;
    adapter->PostDisplayInfo.Pitch         = adapter->NativePitch;
    adapter->PostDisplayInfo.ColorFormat   = adapter->ColorFormat;
    adapter->PostDisplayInfo.PhysicAddress = adapter->FbPhys;
    adapter->PostDisplayInfo.TargetId      = 0;

    status = I855MapFrameBuffer(adapter);
    if (!NT_SUCCESS(status)) {
        I855UnmapHardware(adapter);
        return status;
    }

    /* Allocate 16 KB (4 KB aligned, < 4 GB, uncached) physically contiguous cursor buffer */
    lowAddr.QuadPart      = 0;
    highAddr.QuadPart     = 0xFFFFFFFFULL;
    boundaryAddr.QuadPart = 0;
    adapter->CursorCpuVa = (PULONG)MmAllocateContiguousMemorySpecifyCache(
                               CURSOR_BUF_BYTES,
                               lowAddr,
                               highAddr,
                               boundaryAddr,
                               MmNonCached);
    if (adapter->CursorCpuVa) {
        RtlZeroMemory(adapter->CursorCpuVa, CURSOR_BUF_BYTES);
        adapter->CursorPhys = MmGetPhysicalAddress(adapter->CursorCpuVa);
    }

    if (adapter->MmioBase) {
        I855WriteReg(adapter, I855_REG_CURBCNTR, MCURSOR_MODE_DISABLE);
        I855WriteReg(adapter, I855_REG_CURBBASE, 0u);
        if ((I855ReadReg(adapter, I855_REG_PP_STATUS) & PP_STATUS_ON) == 0) {
            I855SetPanelPower(adapter, TRUE);
        }
        I855GpuInit(adapter);
    }

    adapter->Started = TRUE;
    *NumberOfVideoPresentSources = 1;
    *NumberOfChildren = 1;

    DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
               "i855kmdod v1.2: Started %ux%u (total %ux%u) FB=0x%08X (WC=%u) MMIO=0x%08X CUR=0x%08X RING=%u\n",
               adapter->NativeWidth, adapter->NativeHeight,
               adapter->NativeHTotal, adapter->NativeVTotal,
               adapter->FbPhys.LowPart, adapter->FbWriteCombined ? 1u : 0u,
               adapter->Bar1Phys.LowPart, adapter->CursorPhys.LowPart,
               adapter->RingReady ? 1u : 0u);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855StopDevice(_In_ PVOID MiniportDeviceContext)
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    if (adapter) {
        adapter->VSyncRequested = FALSE;
        I855SetVSyncHw(adapter, FALSE);
        adapter->Started = FALSE;
        I855UnmapHardware(adapter);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855StopDeviceAndReleasePostDisplayOwnership(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);

    if (!adapter || !DisplayInfo) {
        return STATUS_INVALID_PARAMETER;
    }

    ExAcquireFastMutex(&adapter->StateLock);
    adapter->VSyncRequested = FALSE;
    I855SetVSyncHw(adapter, FALSE);
    if (adapter->CurrentRefreshHz != 60u) {
        I855SetRefreshRateLocked(adapter, 60u);
    }
    if (!adapter->PanelPoweredOn) {
        I855SetPanelPower(adapter, TRUE);
    }
    adapter->CursorVisible = FALSE;
    I855HwCursorUpdate(adapter);
    I855BlackOutScreen(adapter);
    RtlCopyMemory(DisplayInfo, &adapter->PostDisplayInfo, sizeof(DXGK_DISPLAY_INFORMATION));
    ExReleaseFastMutex(&adapter->StateLock);

    return I855StopDevice(MiniportDeviceContext);
}

static NTSTATUS APIENTRY
I855ResetDevice(_In_ PVOID MiniportDeviceContext)
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    return STATUS_SUCCESS;
}

static VOID APIENTRY
I855Unload(VOID)
{
}

static NTSTATUS APIENTRY
I855DispatchIoRequest(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG VidPnSourceId,
    _In_ PVIDEO_REQUEST_PACKET VideoRequestPacket
    )
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(VidPnSourceId);
    UNREFERENCED_PARAMETER(VideoRequestPacket);
    return STATUS_NOT_IMPLEMENTED;
}

/* =========================================================================
 * Hardware VSync Interrupt, DPC, ControlInterrupt & GetScanLine DDIs
 * ========================================================================= */

static BOOLEAN APIENTRY
I855InterruptRoutine(_In_ PVOID MiniportDeviceContext, _In_ ULONG MessageNumber)
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    ULONG iir, pipeStat;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA notifyData;
    UNREFERENCED_PARAMETER(MessageNumber);

    if (!adapter || !adapter->MmioBase) {
        return FALSE;
    }

    iir = I855ReadReg(adapter, I855_REG_GEN2_IIR);
    if ((iir & I855_IRQ_PIPE_B_VBLANK) == 0) {
        return FALSE;
    }

    /* Acknowledge Pipe B VBlank in PIPEBSTAT (preserving upper enable bits) */
    pipeStat = I855ReadReg(adapter, I855_REG_PIPEBSTAT);
    I855WriteReg(adapter, I855_REG_PIPEBSTAT,
                 (pipeStat & 0xFFFF0000u) | PIPE_VBLANK_INTERRUPT_STATUS);

    /* Acknowledge Pipe B VBlank in GEN2_IIR + posting read for level-triggered PCI IRQ */
    I855WriteReg(adapter, I855_REG_GEN2_IIR, I855_IRQ_PIPE_B_VBLANK);
    (VOID)I855ReadReg(adapter, I855_REG_GEN2_IIR);

    adapter->VSyncIrqCount++;

    if (adapter->VSyncHwEnabled) {
        RtlZeroMemory(&notifyData, sizeof(notifyData));
        notifyData.InterruptType = DXGK_INTERRUPT_DISPLAYONLY_VSYNC;
        notifyData.DisplayOnlyVsync.VidPnTargetId = 0;

        adapter->DxgkInterface.DxgkCbNotifyInterrupt(adapter->DeviceHandle, &notifyData);
        adapter->DxgkInterface.DxgkCbQueueDpc(adapter->DeviceHandle);
    }

    return TRUE;
}

static VOID APIENTRY
I855DpcRoutine(_In_ PVOID MiniportDeviceContext)
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    if (adapter && adapter->DeviceHandle) {
        adapter->DxgkInterface.DxgkCbNotifyDpc(adapter->DeviceHandle);
    }
}

static NTSTATUS APIENTRY
I855ControlInterrupt(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGK_INTERRUPT_TYPE InterruptType,
    _In_ BOOLEAN EnableInterrupt
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    if (!adapter) {
        return STATUS_INVALID_PARAMETER;
    }

    if (InterruptType == DXGK_INTERRUPT_DISPLAYONLY_VSYNC ||
        InterruptType == DXGK_INTERRUPT_CRTC_VSYNC) {
        I855SetVSyncHwEx(adapter, EnableInterrupt ? TRUE : FALSE, TRUE);
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS APIENTRY
I855GetScanLine(
    _In_ CONST HANDLE hAdapter,
    _Inout_ DXGKARG_GETSCANLINE* pGetScanLine
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    ULONG dsl;

    if (!adapter || !pGetScanLine || pGetScanLine->VidPnTargetId != 0) {
        return STATUS_INVALID_PARAMETER;
    }

    if (!adapter->MmioBase || !adapter->PanelPoweredOn) {
        pGetScanLine->InVerticalBlank = TRUE;
        pGetScanLine->ScanLine = 0;
        return STATUS_SUCCESS;
    }

    dsl = I855ReadReg(adapter, I855_REG_PIPEBDSL) & PIPEDSL_LINE_MASK;
    pGetScanLine->ScanLine = dsl;
    pGetScanLine->InVerticalBlank = (dsl >= adapter->NativeHeight) ? TRUE : FALSE;
    return STATUS_SUCCESS;
}

/* =========================================================================
 * Child Output Discovery & Power Management
 * ========================================================================= */

static NTSTATUS APIENTRY
I855QueryChildRelations(
    _In_ PVOID MiniportDeviceContext,
    _Out_writes_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
    _In_ ULONG ChildRelationsSize
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    ULONG count;

    if (!adapter || !ChildRelations || ChildRelationsSize < 2u * sizeof(DXGK_CHILD_DESCRIPTOR)) {
        return STATUS_INVALID_PARAMETER;
    }

    RtlZeroMemory(ChildRelations, ChildRelationsSize);
    count = ChildRelationsSize / sizeof(DXGK_CHILD_DESCRIPTOR);
    if (count < 2u) {
        return STATUS_BUFFER_TOO_SMALL;
    }

    ChildRelations[0].ChildDeviceType = TypeVideoOutput;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = D3DKMDT_VOT_LVDS;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    ChildRelations[0].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    ChildRelations[0].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;
    ChildRelations[0].AcpiUid = adapter->PostDisplayInfo.AcpiId;
    ChildRelations[0].ChildUid = 0;

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855QueryChildStatus(
    _In_ PVOID MiniportDeviceContext,
    _Inout_ PDXGK_CHILD_STATUS ChildStatus,
    _In_ BOOLEAN NonDestructiveOnly
    )
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(NonDestructiveOnly);

    if (!ChildStatus || ChildStatus->ChildUid != 0) {
        return STATUS_INVALID_PARAMETER;
    }

    if (ChildStatus->Type == StatusConnection) {
        ChildStatus->HotPlug.Connected = TRUE;
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY
I855QueryDeviceDescriptor(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG ChildUid,
    _Inout_ PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor
    )
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(ChildUid);
    UNREFERENCED_PARAMETER(DeviceDescriptor);
    return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
}

static NTSTATUS APIENTRY
I855SetPowerState(
    _In_ PVOID MiniportDeviceContext,
    _In_ ULONG HardwareUid,
    _In_ DEVICE_POWER_STATE DevicePowerState,
    _In_ POWER_ACTION ActionType
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(ActionType);

    if (!adapter) {
        return STATUS_INVALID_PARAMETER;
    }

    ExAcquireFastMutex(&adapter->StateLock);

    if (HardwareUid == DISPLAY_ADAPTER_HW_ID) {
        adapter->AdapterPowerState = DevicePowerState;
        if (DevicePowerState == PowerDeviceD0) {
            if (adapter->MonitorPowerState == PowerDeviceD0) {
                I855SetPanelPower(adapter, TRUE);
            }
        } else {
            I855SetPanelPower(adapter, FALSE);
        }
    } else if (HardwareUid == 0) {
        adapter->MonitorPowerState = DevicePowerState;
        if (DevicePowerState == PowerDeviceD0) {
            if (adapter->AdapterPowerState == PowerDeviceD0) {
                I855SetPanelPower(adapter, TRUE);
            }
        } else {
            I855SetPanelPower(adapter, FALSE);
        }
    }

    ExReleaseFastMutex(&adapter->StateLock);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855QueryInterface(
    _In_ PVOID MiniportDeviceContext,
    _In_ PQUERY_INTERFACE QueryInterface
    )
{
    UNREFERENCED_PARAMETER(MiniportDeviceContext);
    UNREFERENCED_PARAMETER(QueryInterface);
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS APIENTRY
I855QueryAdapterInfo(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_QUERYADAPTERINFO* pQueryAdapterInfo
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    if (!adapter || !pQueryAdapterInfo || !pQueryAdapterInfo->pOutputData) {
        return STATUS_INVALID_PARAMETER;
    }

    if (pQueryAdapterInfo->Type == DXGKQAITYPE_DRIVERCAPS) {
        DXGK_DRIVERCAPS* caps = (DXGK_DRIVERCAPS*)pQueryAdapterInfo->pOutputData;
        if (pQueryAdapterInfo->OutputDataSize < sizeof(DXGK_DRIVERCAPS)) {
            return STATUS_BUFFER_TOO_SMALL;
        }

        RtlZeroMemory(caps, pQueryAdapterInfo->OutputDataSize);
        caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFFFFFFFULL;
        caps->WDDMVersion = DXGKDDI_WDDMv1_2;
        caps->SupportNonVGA = TRUE;

        if (adapter->CursorCpuVa != NULL) {
            caps->MaxPointerWidth = CURSOR_WIDTH;
            caps->MaxPointerHeight = CURSOR_HEIGHT;
            caps->PointerCaps.Color = 1;
            caps->PointerCaps.Monochrome = 1;
            caps->PointerCaps.MaskedColor = 1;
        }
        return STATUS_SUCCESS;
    }

    if ((ULONG)pQueryAdapterInfo->Type == 16u) {
        if (pQueryAdapterInfo->OutputDataSize >= sizeof(ULONG)) {
            RtlZeroMemory(pQueryAdapterInfo->pOutputData, pQueryAdapterInfo->OutputDataSize);
            return STATUS_SUCCESS;
        }
        return STATUS_BUFFER_TOO_SMALL;
    }

    return STATUS_NOT_SUPPORTED;
}

/* Pure 32-bit integer IEEE-754 single-precision encoder (no x87/SSE, no __aulldiv) */
static ULONG
I855FracToFloatBits(_In_ ULONG Num, _In_ ULONG Den)
{
    ULONG exp = 127u;
    ULONG rem, mant, bit;

    if (Num == 0u || Den == 0u) {
        return 0u;
    }
    while (Num >= 0x40000000u || Den >= 0x40000000u) {
        Num >>= 1;
        Den >>= 1;
    }
    if (Num == 0u || Den == 0u) {
        return 0u;
    }
    while (Num >= (Den << 1)) {
        Den <<= 1;
        exp++;
    }
    while (Num < Den) {
        Num <<= 1;
        exp--;
    }
    rem = Num - Den;
    mant = 0u;
    for (bit = 0u; bit < 24u; ++bit) {
        rem <<= 1;
        mant <<= 1;
        if (rem >= Den) {
            rem -= Den;
            mant |= 1u;
        }
    }
    mant = (mant + 1u) >> 1;
    if (mant >= 0x00800000u) {
        mant = 0u;
        exp++;
    }
    return ((exp & 0xFFu) << 23) | (mant & 0x007FFFFFu);
}

/* Hardware-scale a 32bpp source BO rect onto the native Pipe B framebuffer via Gen 2 3D quad */
static ULONG
I855EmitScaledPresent3DLocked(
    _In_ PI855_ADAPTER Adapter,
    _In_ ULONG SrcGtt,
    _In_ ULONG SrcPitch,
    _In_ ULONG SrcX,
    _In_ ULONG SrcY,
    _In_ ULONG SrcW,
    _In_ ULONG SrcH,
    _In_ ULONG OutL,
    _In_ ULONG OutT,
    _In_ ULONG OutR,
    _In_ ULONG OutB,
    _In_ ULONG Flags,
    _Out_ PULONG OutSeqno
    )
{
    ULONG cmd[96];
    ULONG n = 0u;
    ULONG texW = SrcX + SrcW;
    ULONG texH = SrcY + SrcH;
    ULONG texPitchDw = SrcPitch >> 2;
    ULONG fx0, fy0, fx1, fy1, fu0, fv0, fu1, fv1;

    if (texW < 1u || texW > 2048u || texH < 1u || texH > 2048u ||
        texPitchDw < 1u || texPitchDw > 2048u) {
        *OutSeqno = 0u;
        return I855_ESC_ERR_BAD_PARAM;
    }

    fx0 = I855FracToFloatBits(OutL, 1u);
    fy0 = I855FracToFloatBits(OutT, 1u);
    fx1 = I855FracToFloatBits(OutR, 1u);
    fy1 = I855FracToFloatBits(OutB, 1u);
    fu0 = I855FracToFloatBits(SrcX, texW);
    fv0 = I855FracToFloatBits(SrcY, texH);
    fu1 = 0x3F800000u; /* 1.0f */
    fv1 = 0x3F800000u; /* 1.0f */

    cmd[n++] = I855_MI_FLUSH_ALL;

    /* Render target = Display Plane B Framebuffer (GTT=0) */
    cmd[n++] = 0x7D8E0001u; /* _3DSTATE_BUF_INFO_CMD */
    cmd[n++] = (3u << 24) | ((Adapter->NativePitch >> 2) << 2);
    cmd[n++] = 0u;

    cmd[n++] = 0x7D850000u; /* _3DSTATE_DST_BUF_VARS_CMD: ARGB8888 + Z24S8 */
    cmd[n++] = (8u << 20) | (8u << 16) | (3u << 8) | (0u << 6) | (2u << 2);

    cmd[n++] = 0x7D800003u; /* _3DSTATE_DRAW_RECT_CMD */
    cmd[n++] = 0u;
    cmd[n++] = 0u;
    cmd[n++] = ((Adapter->NativeHeight - 1u) << 16) | (Adapter->NativeWidth - 1u);
    cmd[n++] = 0u;
    cmd[n++] = I855_MI_NOOP;

    cmd[n++] = 0x7C800002u; /* _3DSTATE_SCISSOR_ENABLE_CMD: disable */
    cmd[n++] = 0x63000000u | (1u<<23) | (1u<<21) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) | (1u<<1); /* ENABLES_1 */
    cmd[n++] = 0x64000000u | (1u<<21) | (1u<<17) | (1u<<16) | (1u<<10) | (1u<<9) | (1u<<3) | (1u<<2) | (1u<<1); /* ENABLES_2 */
    cmd[n++] = 0x62000000u | (1u<<20) | (1u<<11) | (1u<<9) | (1u<<7) | (1u<<5) | (1u<<3) | 1u; /* MODES_3: cull none */
    cmd[n++] = 0x67000000u | (1u<<15) | (1u<<13) | (1u<<8) | (1u<<5) | (1u<<2) | (1u<<6) | (2u<<3) | 2u; /* RASTER_RULES */

    cmd[n++] = 0x7D8B0000u; /* _3DSTATE_VERTEX_TRANSFORM */
    cmd[n++] = (1u << 31) | (1u << 29);

    cmd[n++] = 0x7D8D0001u; /* _3DSTATE_W_STATE_CMD */
    cmd[n++] = 0x00000008u;
    cmd[n++] = 0x3F800000u;

    cmd[n++] = 0x7C280000u | (1u << 12) | (1u << 7) | (1u << 3); /* _3DSTATE_MAP_TEX_STREAM_CMD */
    cmd[n++] = 0x7D8C0000u; /* _3DSTATE_MAP_COORD_TRANSFORM */
    cmd[n++] = (1u << 28);
    cmd[n++] = 0x7C500000u; /* _3DSTATE_MAP_CUBE */
    cmd[n++] = 0x7C080000u | (1u << 15) | (1u << 14) | (1u << 7) | (2u << 4) | (1u << 3) | 2u; /* _3DSTATE_MAP_COORD_SET_CMD: CLAMP */
    cmd[n++] = 0x7D020000u; /* _3DSTATE_MAP_COORD_SETBIND_CMD */
    cmd[n++] = 0x00000118u;

    /* Texture sampler 0 = source BO (ARGB8888, bilinear MAG/MIN, MIP=NONE) */
    cmd[n++] = 0x7D030804u; /* _3DSTATE_LOAD_STATE_IMM_2 | (1<<11) | 4 */
    cmd[n++] = SrcGtt & ~3u;
    cmd[n++] = ((texH - 1u) << 21) | ((texW - 1u) << 10) | (3u << 6) | (0u << 3);
    cmd[n++] = (texPitchDw - 1u) << 21;
    cmd[n++] = (1u << 28) | (1u << 26);
    cmd[n++] = 0u;

    /* Blend stage 0 = LAST_STAGE | ARG1 | TEXEL0 (direct copy, no tint/alpha blend) */
    cmd[n++] = 0x7D030081u; /* _3DSTATE_LOAD_STATE_IMM_2 | (1<<7) | 1 */
    cmd[n++] = (1u << 31) | (1u << 25) | (6u << 6);
    cmd[n++] = (1u << 25) | (6u << 6);

    cmd[n++] = 0x65000144u; /* _3DSTATE_VFT0_CMD: XYZW + DIFFUSE + 1x 2D texcoord */
    cmd[n++] = 0x6A000000u; /* _3DSTATE_VFT1_CMD */

    /* _3DPRIMITIVE TRILIST: 6 verts * 7 dwords = 42 dwords (length = 41) */
    cmd[n++] = 0x7F000029u;
    /* Tri 1 */
    cmd[n++] = fx0; cmd[n++] = fy0; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu0; cmd[n++] = fv0;
    cmd[n++] = fx1; cmd[n++] = fy0; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu1; cmd[n++] = fv0;
    cmd[n++] = fx1; cmd[n++] = fy1; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu1; cmd[n++] = fv1;
    /* Tri 2 */
    cmd[n++] = fx0; cmd[n++] = fy0; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu0; cmd[n++] = fv0;
    cmd[n++] = fx1; cmd[n++] = fy1; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu1; cmd[n++] = fv1;
    cmd[n++] = fx0; cmd[n++] = fy1; cmd[n++] = 0u; cmd[n++] = 0x3F800000u; cmd[n++] = 0xFFFFFFFFu; cmd[n++] = fu0; cmd[n++] = fv1;

    return I855GpuSubmitLocked(
               Adapter,
               cmd,
               n,
               I855_EXEC_FLUSH | ((Flags & I855_PRESENT_WAIT_IDLE) ? I855_EXEC_WAIT_IDLE : 0u),
               OutSeqno);
}

static NTSTATUS APIENTRY
I855Escape(_In_ CONST HANDLE hAdapter, _In_ CONST DXGKARG_ESCAPE* pEscape)
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    I855_ESC_HDR* hdr;
    ULONG bufSize;

    if (!adapter || !pEscape || !pEscape->pPrivateDriverData ||
        pEscape->PrivateDriverDataSize < sizeof(I855_ESC_HDR)) {
        return STATUS_INVALID_PARAMETER;
    }

    bufSize = pEscape->PrivateDriverDataSize;
    hdr = (I855_ESC_HDR*)pEscape->pPrivateDriverData;
    if (hdr->Magic != I855_ESC_MAGIC || hdr->Version != I855_ESC_VERSION) {
        hdr->Status = I855_ESC_ERR_BAD_MAGIC;
        return STATUS_SUCCESS;
    }

    hdr->Status = I855_ESC_OK;

    switch (hdr->Op) {
    case I855_ESC_GET_INFO:
    {
        I855_ESC_INFO* info = (I855_ESC_INFO*)hdr;
        if (bufSize < FIELD_OFFSET(I855_ESC_INFO, Ipeir)) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        ExAcquireFastMutex(&adapter->GpuLock);
        info->NativeWidth      = adapter->NativeWidth;
        info->NativeHeight     = adapter->NativeHeight;
        info->NativePitch      = adapter->NativePitch;
        info->FbGttOffset      = 0u;
        info->RingReady        = adapter->RingReady ? 1u : 0u;
        info->RingGttOffset    = I855_GTT_RING_PAGE * 4096u;
        info->RingSize         = I855_RING_SIZE;
        info->HwsPhys          = adapter->HwsPhys.LowPart;
        info->PrbHead          = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_HEAD) : 0u;
        info->PrbTail          = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_TAIL) : 0u;
        info->PrbCtl           = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_CTL) : 0u;
        info->InstDone         = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_INSTDONE) : 0u;
        info->Eir              = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_EIR) : 0u;
        info->Esr              = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_ESR) : 0u;
        info->PgeTblCtl        = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PGETBL_CTL) : 0u;
        info->PgeTblEr         = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PGETBL_ER) : 0u;
        info->TotalDynGttPages = I855_GTT_DYN_PAGES;
        info->FreeDynGttPages  = adapter->FreeDynGttPages;
        info->ActiveBoCount    = adapter->ActiveBoCount;
        info->SubmittedBatches = adapter->SubmittedBatches;
        info->LastSeqno        = adapter->LastSeqno;
        info->CompletedSeqno   = adapter->HwsCpuVa ? *(volatile ULONG*)&adapter->HwsCpuVa[I855_HWS_SEQNO_DWORD] : 0u;
        info->VSyncIrqCount    = adapter->VSyncIrqCount;
        if (bufSize >= sizeof(I855_ESC_INFO)) {
            info->Ipeir        = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_IPEIR) : 0u;
            info->Ipehr        = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_IPEHR) : 0u;
            info->Dovsta       = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_DOVSTA) : 0u;
            info->OverlayReady = adapter->OverlayReady ? 1u : 0u;
        }
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_ALLOC_BO:
    {
        I855_ESC_ALLOC* req = (I855_ESC_ALLOC*)hdr;
        ULONG alignedSize, numPages, slot, gttStart = 0, i;
        PI855_BO bo;
        PHYSICAL_ADDRESS lowAddr, highAddr, skipAddr;
        MEMORY_CACHING_TYPE cacheType;

        if (bufSize < sizeof(I855_ESC_ALLOC) || req->Size == 0 || req->Size > I855_MAX_BO_BYTES) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        if (!adapter->RingReady) {
            hdr->Status = I855_ESC_ERR_NO_RING;
            return STATUS_SUCCESS;
        }

        alignedSize = (req->Size + 4095u) & ~4095u;
        numPages = alignedSize >> 12;
        cacheType = (req->Flags & I855_BO_UNCACHED) ? MmNonCached : MmWriteCombined;

        ExAcquireFastMutex(&adapter->GpuLock);

        for (slot = 0; slot < I855_MAX_BOS; ++slot) {
            if (!adapter->Bos[slot].InUse) {
                break;
            }
        }
        if (slot >= I855_MAX_BOS) {
            ExReleaseFastMutex(&adapter->GpuLock);
            hdr->Status = I855_ESC_ERR_NO_MEMORY;
            return STATUS_SUCCESS;
        }

        if (!I855GttAllocRangeLocked(adapter, numPages, &gttStart)) {
            ExReleaseFastMutex(&adapter->GpuLock);
            hdr->Status = I855_ESC_ERR_NO_MEMORY;
            return STATUS_SUCCESS;
        }

        bo = &adapter->Bos[slot];
        RtlZeroMemory(bo, sizeof(*bo));
        lowAddr.QuadPart  = 0;
        highAddr.QuadPart = 0xFFFFFFFFULL;
        skipAddr.QuadPart = 0;

        if (req->Flags & I855_BO_CONTIGUOUS) {
            bo->KernelVa = (PUCHAR)MmAllocateContiguousMemorySpecifyCache(
                               alignedSize, lowAddr, highAddr, skipAddr, cacheType);
            if (!bo->KernelVa) {
                I855GttFreeRangeLocked(adapter, gttStart, numPages);
                ExReleaseFastMutex(&adapter->GpuLock);
                hdr->Status = I855_ESC_ERR_NO_MEMORY;
                return STATUS_SUCCESS;
            }
            RtlZeroMemory(bo->KernelVa, alignedSize);
            bo->PhysAddr = MmGetPhysicalAddress(bo->KernelVa);
            bo->PhysAddr.HighPart = (cacheType == MmNonCached) ? 1 : 0;
            bo->IsContiguous = TRUE;
            for (i = 0; i < numPages; ++i) {
                I855GttWritePte(adapter, gttStart + i, bo->PhysAddr.LowPart + (i * 4096u));
            }
            I855GttFlushWrites(adapter);
            req->PhysAddr = bo->PhysAddr.LowPart;
        } else {
            PPFN_NUMBER pfnArray;
            bo->Mdl = MmAllocatePagesForMdlEx(
                          lowAddr, highAddr, skipAddr, alignedSize, cacheType,
                          MM_ALLOCATE_FULLY_REQUIRED | MM_DONT_ZERO_ALLOCATION);
            if (!bo->Mdl) {
                I855GttFreeRangeLocked(adapter, gttStart, numPages);
                ExReleaseFastMutex(&adapter->GpuLock);
                hdr->Status = I855_ESC_ERR_NO_MEMORY;
                return STATUS_SUCCESS;
            }
            bo->KernelVa = (PUCHAR)MmMapLockedPagesSpecifyCache(
                               bo->Mdl, KernelMode, cacheType, NULL, FALSE, NormalPagePriority);
            if (!bo->KernelVa) {
                MmFreePagesFromMdl(bo->Mdl);
                IoFreeMdl(bo->Mdl);
                bo->Mdl = NULL;
                I855GttFreeRangeLocked(adapter, gttStart, numPages);
                ExReleaseFastMutex(&adapter->GpuLock);
                hdr->Status = I855_ESC_ERR_NO_MEMORY;
                return STATUS_SUCCESS;
            }
            RtlZeroMemory(bo->KernelVa, alignedSize);
            pfnArray = MmGetMdlPfnArray(bo->Mdl);
            for (i = 0; i < numPages; ++i) {
                I855GttWritePte(adapter, gttStart + i, (ULONG)(pfnArray[i] << PAGE_SHIFT));
            }
            I855GttFlushWrites(adapter);
            bo->IsContiguous = FALSE;
            req->PhysAddr = 0u;
        }

        bo->InUse        = TRUE;
        bo->OwnerPid     = (ULONG)(ULONG_PTR)PsGetCurrentProcessId();
        bo->Size         = alignedSize;
        bo->NumPages     = numPages;
        bo->GttStartPage = gttStart;
        bo->GttOffset    = gttStart * 4096u;
        adapter->ActiveBoCount++;

        req->Handle     = slot + 1u;
        req->GttOffset  = bo->GttOffset;
        req->ActualSize = alignedSize;

        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_FREE_BO:
    {
        I855_ESC_FREE* req = (I855_ESC_FREE*)hdr;
        if (bufSize < sizeof(I855_ESC_FREE) || req->Handle == 0 || req->Handle > I855_MAX_BOS) {
            hdr->Status = I855_ESC_ERR_BAD_HANDLE;
            return STATUS_SUCCESS;
        }
        ExAcquireFastMutex(&adapter->GpuLock);
        if (!adapter->Bos[req->Handle - 1u].InUse) {
            hdr->Status = I855_ESC_ERR_BAD_HANDLE;
        } else {
            if (adapter->OverlayActive && adapter->OverlayBoHandle == req->Handle) {
                I855OverlayOffLocked(adapter);
            }
            if (adapter->RingReady && adapter->LastSeqno != 0) {
                (VOID)I855GpuWaitSeqnoLocked(adapter, adapter->LastSeqno, 250u);
            }
            I855BoDestroyLocked(adapter, &adapter->Bos[req->Handle - 1u]);
        }
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_CLEANUP_PID:
    {
        ULONG pid = (ULONG)(ULONG_PTR)PsGetCurrentProcessId();
        ULONG i;
        ExAcquireFastMutex(&adapter->GpuLock);
        if (adapter->OverlayActive && adapter->OverlayOwnerPid == pid) {
            I855OverlayOffLocked(adapter);
        }
        if (adapter->RingReady && adapter->LastSeqno != 0) {
            (VOID)I855GpuWaitSeqnoLocked(adapter, adapter->LastSeqno, 250u);
        }
        for (i = 0; i < I855_MAX_BOS; ++i) {
            if (adapter->Bos[i].InUse && adapter->Bos[i].OwnerPid == pid) {
                I855BoDestroyLocked(adapter, &adapter->Bos[i]);
            }
        }
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_WRITE_BO:
    case I855_ESC_READ_BO:
    {
        I855_ESC_BO_IO* io = (I855_ESC_BO_IO*)hdr;
        PUCHAR payload;
        PI855_BO bo;

        if (bufSize < sizeof(I855_ESC_BO_IO) || io->Handle == 0 || io->Handle > I855_MAX_BOS ||
            io->Size == 0 || io->Size > I855_MAX_IO_BYTES ||
            bufSize < sizeof(I855_ESC_BO_IO) + io->Size) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }

        payload = (PUCHAR)(io + 1);
        ExAcquireFastMutex(&adapter->GpuLock);
        bo = &adapter->Bos[io->Handle - 1u];
        if (!bo->InUse || !bo->KernelVa) {
            hdr->Status = I855_ESC_ERR_BAD_HANDLE;
        } else if (io->Offset > bo->Size || io->Size > (bo->Size - io->Offset)) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
        } else if (hdr->Op == I855_ESC_WRITE_BO) {
            RtlCopyMemory(bo->KernelVa + io->Offset, payload, io->Size);
            KeMemoryBarrier();
            I855ChipsetFlush(adapter);
        } else {
            RtlCopyMemory(payload, bo->KernelVa + io->Offset, io->Size);
        }
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_EXEC_RING:
    {
        I855_ESC_EXEC* ex = (I855_ESC_EXEC*)hdr;
        const ULONG* dwords;
        ULONG seqno = 0;

        if (bufSize < sizeof(I855_ESC_EXEC) || ex->NumDwords > I855_MAX_EXEC_DWORDS ||
            bufSize < sizeof(I855_ESC_EXEC) + (ex->NumDwords * sizeof(ULONG))) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        if (!adapter->PanelPoweredOn) {
            hdr->Status = I855_ESC_ERR_POWER_OFF;
            return STATUS_SUCCESS;
        }

        dwords = (const ULONG*)(ex + 1);
        ExAcquireFastMutex(&adapter->GpuLock);
        hdr->Status = I855GpuSubmitLocked(adapter, dwords, ex->NumDwords, ex->Flags, &seqno);
        ex->Seqno          = seqno;
        ex->CompletedSeqno = adapter->HwsCpuVa ? *(volatile ULONG*)&adapter->HwsCpuVa[I855_HWS_SEQNO_DWORD] : 0u;
        ex->PrbHead        = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_HEAD) : 0u;
        ex->PrbTail        = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_TAIL) : 0u;
        ex->InstDone       = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_INSTDONE) : 0u;
        ex->Eir            = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_EIR) : 0u;
        ex->Esr            = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_ESR) : 0u;
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_PRESENT_BO:
    {
        I855_ESC_PRESENT* pr = (I855_ESC_PRESENT*)hdr;
        PI855_BO srcBo;
        ULONG bltCmd[8];
        ULONG seqno = 0, w, h;
        ULONG srcScrW, srcScrH, offX, offY;
        I855_SCALE_MODE scaleMode;

        if (bufSize < sizeof(I855_ESC_PRESENT) ||
            pr->SrcHandle == 0 || pr->SrcHandle > I855_MAX_BOS ||
            pr->Width == 0 || pr->Height == 0 ||
            pr->SrcPitch == 0 || (pr->SrcPitch & 3u) != 0) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        pr->Flags &= ~I855_PRESENT_3D_CLOBBERED;
        if (!adapter->PanelPoweredOn || !adapter->SourceVisible) {
            hdr->Status = I855_ESC_ERR_POWER_OFF;
            return STATUS_SUCCESS;
        }

        /* Snapshot active logical mode and scaling state under StateLock (lock order: StateLock -> GpuLock) */
        ExAcquireFastMutex(&adapter->StateLock);
        scaleMode = adapter->ScaleMode;
        srcScrW   = adapter->SourceWidth  ? adapter->SourceWidth  : adapter->NativeWidth;
        srcScrH   = adapter->SourceHeight ? adapter->SourceHeight : adapter->NativeHeight;
        offX      = adapter->CenterOffsetX;
        offY      = adapter->CenterOffsetY;
        ExReleaseFastMutex(&adapter->StateLock);

        if (pr->DstX >= srcScrW || pr->DstY >= srcScrH) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }

        w = pr->Width;
        h = pr->Height;
        if (pr->DstX + w > srcScrW) w = srcScrW - pr->DstX;
        if (pr->DstY + h > srcScrH) h = srcScrH - pr->DstY;

        /* Optional tear-free wait for Pipe B VBlank before hardware present */
        if ((pr->Flags & I855_PRESENT_WAIT_VSYNC) && adapter->MmioBase) {
            ULONG waitSpin;
            for (waitSpin = 0; waitSpin < 4000u; ++waitSpin) {
                ULONG dsl = I855ReadReg(adapter, I855_REG_PIPEBDSL) & PIPEDSL_LINE_MASK;
                if (dsl >= adapter->NativeHeight) {
                    break;
                }
                KeStallExecutionProcessor(5);
            }
        }

        ExAcquireFastMutex(&adapter->GpuLock);
        srcBo = &adapter->Bos[pr->SrcHandle - 1u];
        if (!srcBo->InUse) {
            hdr->Status = I855_ESC_ERR_BAD_HANDLE;
            ExReleaseFastMutex(&adapter->GpuLock);
            return STATUS_SUCCESS;
        }
        if ((pr->SrcX + w) > (pr->SrcPitch >> 2) ||
            (pr->SrcY + h) > (srcBo->Size / pr->SrcPitch)) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            ExReleaseFastMutex(&adapter->GpuLock);
            return STATUS_SUCCESS;
        }

        if (scaleMode == I855ScaleStretched &&
            (srcScrW != adapter->NativeWidth || srcScrH != adapter->NativeHeight)) {
            ULONG outL = (pr->DstX * adapter->NativeWidth) / srcScrW;
            ULONG outT = (pr->DstY * adapter->NativeHeight) / srcScrH;
            ULONG outR = (((pr->DstX + w) * adapter->NativeWidth) + srcScrW - 1u) / srcScrW;
            ULONG outB = (((pr->DstY + h) * adapter->NativeHeight) + srcScrH - 1u) / srcScrH;
            if (outR > adapter->NativeWidth)  outR = adapter->NativeWidth;
            if (outB > adapter->NativeHeight) outB = adapter->NativeHeight;
            if (outR <= outL || outB <= outT) {
                hdr->Status = I855_ESC_ERR_BAD_PARAM;
                ExReleaseFastMutex(&adapter->GpuLock);
                return STATUS_SUCCESS;
            }
            hdr->Status = I855EmitScaledPresent3DLocked(
                              adapter,
                              srcBo->GttOffset,
                              pr->SrcPitch,
                              pr->SrcX,
                              pr->SrcY,
                              w,
                              h,
                              outL,
                              outT,
                              outR,
                              outB,
                              pr->Flags,
                              &seqno);
            if (hdr->Status == I855_ESC_OK) {
                pr->Flags |= I855_PRESENT_3D_CLOBBERED;
            }
        } else {
            ULONG dstX = pr->DstX + ((scaleMode == I855ScaleCentered) ? offX : 0u);
            ULONG dstY = pr->DstY + ((scaleMode == I855ScaleCentered) ? offY : 0u);
            if (dstX >= adapter->NativeWidth || dstY >= adapter->NativeHeight) {
                hdr->Status = I855_ESC_ERR_BAD_PARAM;
                ExReleaseFastMutex(&adapter->GpuLock);
                return STATUS_SUCCESS;
            }
            if (dstX + w > adapter->NativeWidth)  w = adapter->NativeWidth  - dstX;
            if (dstY + h > adapter->NativeHeight) h = adapter->NativeHeight - dstY;

            /* Emit hardware XY_SRC_COPY_BLT (32bpp ARGB8888, ROP=0xCC) -> Framebuffer (GTT=0) */
            bltCmd[0] = I855_XY_SRC_COPY_BLT_32;
            bltCmd[1] = I855_BR13_8888_SRCCOPY | (adapter->NativePitch & 0xFFFFu);
            bltCmd[2] = ((dstY & 0xFFFFu) << 16) | (dstX & 0xFFFFu);
            bltCmd[3] = (((dstY + h) & 0xFFFFu) << 16) | ((dstX + w) & 0xFFFFu);
            bltCmd[4] = 0u; /* Destination GTT offset = Display Plane B Framebuffer (DSPBBASE=0) */
            bltCmd[5] = ((pr->SrcY & 0xFFFFu) << 16) | (pr->SrcX & 0xFFFFu);
            bltCmd[6] = (pr->SrcPitch & 0xFFFFu);
            bltCmd[7] = srcBo->GttOffset;

            hdr->Status = I855GpuSubmitLocked(
                              adapter,
                              bltCmd,
                              8u,
                              I855_EXEC_FLUSH | ((pr->Flags & I855_PRESENT_WAIT_IDLE) ? I855_EXEC_WAIT_IDLE : 0u),
                              &seqno);
        }
        pr->Seqno = seqno;
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_RESET_RING:
    {
        BOOLEAN alive;
        ExAcquireFastMutex(&adapter->GpuLock);
        alive = I855ResetGpuRingLocked(adapter);
        hdr->Status = alive ? I855_ESC_OK : I855_ESC_ERR_TIMEOUT;
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_OVERLAY_PUT:
    {
        I855_ESC_OVERLAY* ovl = (I855_ESC_OVERLAY*)hdr;
        ULONG pid = (ULONG)(ULONG_PTR)PsGetCurrentProcessId();
        if (bufSize < sizeof(I855_ESC_OVERLAY)) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        ExAcquireFastMutex(&adapter->GpuLock);
        hdr->Status = I855OverlayPutLocked(adapter, ovl, pid);
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_OVERLAY_OFF:
    {
        ExAcquireFastMutex(&adapter->GpuLock);
        I855OverlayOffLocked(adapter);
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    case I855_ESC_DUMP_RING:
    {
        I855_ESC_DUMP_RING_REQ* dr = (I855_ESC_DUMP_RING_REQ*)hdr;
        ULONG headOff, startOff, i;
        if (bufSize < sizeof(I855_ESC_DUMP_RING_REQ)) {
            hdr->Status = I855_ESC_ERR_BAD_PARAM;
            return STATUS_SUCCESS;
        }
        ExAcquireFastMutex(&adapter->GpuLock);
        dr->PrbHead  = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_HEAD) : 0u;
        dr->PrbTail  = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_PRB0_TAIL) : 0u;
        dr->InstDone = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_INSTDONE) : 0u;
        dr->Eir      = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_EIR) : 0u;
        dr->Esr      = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_ESR) : 0u;
        dr->Ipeir    = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_IPEIR) : 0u;
        dr->Ipehr    = adapter->MmioBase ? I855ReadReg(adapter, I855_REG_IPEHR) : 0u;
        headOff = dr->PrbHead & I855_RING_MASK;
        startOff = (headOff - 128u) & I855_RING_MASK; /* 32 dwords before HEAD .. 31 dwords after */
        dr->StartByteOff = startOff;
        if (adapter->RingCpuVa) {
            for (i = 0; i < 64u; ++i) {
                ULONG off = (startOff + i * 4u) & I855_RING_MASK;
                dr->Dwords[i] = adapter->RingCpuVa[off >> 2];
            }
        }
        ExReleaseFastMutex(&adapter->GpuLock);
        return STATUS_SUCCESS;
    }

    default:
        hdr->Status = I855_ESC_ERR_BAD_PARAM;
        return STATUS_SUCCESS;
    }
}

/* =========================================================================
 * Hardware Mouse Cursor DDIs (Pipe B CURBCNTR / CURBBASE / CURBPOS)
 * ========================================================================= */

static NTSTATUS APIENTRY
I855SetPointerShape(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_SETPOINTERSHAPE* pShape
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    const UCHAR* srcBase;
    ULONG x, y;
    BOOLEAN needsPremultiply = FALSE;
    KIRQL oldIrql;

    if (!adapter || !pShape || !pShape->pPixels) {
        return STATUS_INVALID_PARAMETER;
    }
    if (pShape->VidPnSourceId != 0 || !adapter->CursorCpuVa) {
        return STATUS_NOT_SUPPORTED;
    }
    if ((!pShape->Flags.Color && !pShape->Flags.Monochrome && !pShape->Flags.MaskedColor) ||
        pShape->Width == 0 || pShape->Height == 0 || pShape->Width > CURSOR_WIDTH) {
        KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
        adapter->CursorHasShape = FALSE;
        I855HwCursorApplyLocked(adapter);
        KeReleaseSpinLock(&adapter->CursorLock, oldIrql);
        return STATUS_NOT_SUPPORTED;
    }

    srcBase = (const UCHAR*)pShape->pPixels;

    if (pShape->Flags.Monochrome) {
        ULONG actualH = pShape->Height / 2u;
        if (actualH == 0 || actualH > CURSOR_HEIGHT) {
            return STATUS_NOT_SUPPORTED;
        }
        ExAcquireFastMutex(&adapter->StateLock);
        RtlZeroMemory(adapter->CursorCpuVa, CURSOR_BUF_BYTES);
        for (y = 0; y < actualH; ++y) {
            const UCHAR* andRow = srcBase + (y * pShape->Pitch);
            const UCHAR* xorRow = srcBase + ((y + actualH) * pShape->Pitch);
            ULONG* dstRow = adapter->CursorCpuVa + (y * CURSOR_WIDTH);
            for (x = 0; x < pShape->Width; ++x) {
                UCHAR mask = (UCHAR)(0x80u >> (x & 7u));
                BOOLEAN andBit = (andRow[x >> 3] & mask) != 0;
                BOOLEAN xorBit = (xorRow[x >> 3] & mask) != 0;
                if (!andBit && !xorBit) {
                    dstRow[x] = 0xFF000000u; /* Opaque black */
                } else if (!andBit && xorBit) {
                    dstRow[x] = 0xFFFFFFFFu; /* Opaque white */
                } else if (andBit && xorBit) {
                    /* Inverted/XOR pixel (e.g. I-beam cursor): render crisp dark-outlined white */
                    dstRow[x] = 0xFFE8E8E8u;
                } else {
                    dstRow[x] = 0x00000000u; /* Transparent */
                }
            }
        }
        KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
        adapter->CursorXHot = (INT)pShape->XHot;
        adapter->CursorYHot = (INT)pShape->YHot;
        adapter->CursorHasShape = TRUE;
        I855HwCursorApplyLocked(adapter);
        KeReleaseSpinLock(&adapter->CursorLock, oldIrql);
        ExReleaseFastMutex(&adapter->StateLock);
        return STATUS_SUCCESS;
    }

    if (pShape->Height > CURSOR_HEIGHT) {
        KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
        adapter->CursorHasShape = FALSE;
        I855HwCursorApplyLocked(adapter);
        KeReleaseSpinLock(&adapter->CursorLock, oldIrql);
        return STATUS_NOT_SUPPORTED;
    }

    if (pShape->Flags.MaskedColor) {
        ExAcquireFastMutex(&adapter->StateLock);
        RtlZeroMemory(adapter->CursorCpuVa, CURSOR_BUF_BYTES);
        for (y = 0; y < pShape->Height; ++y) {
            const ULONG* srcRow = (const ULONG*)(srcBase + y * pShape->Pitch);
            ULONG* dstRow = adapter->CursorCpuVa + (y * CURSOR_WIDTH);
            for (x = 0; x < pShape->Width; ++x) {
                ULONG px = srcRow[x];
                ULONG maskByte = (px >> 24) & 0xFFu;
                if (maskByte == 0u) {
                    dstRow[x] = 0xFF000000u | (px & 0x00FFFFFFu);
                } else if ((px & 0x00FFFFFFu) != 0u) {
                    dstRow[x] = 0xFF000000u | (~px & 0x00FFFFFFu);
                } else {
                    dstRow[x] = 0x00000000u;
                }
            }
        }
        KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
        adapter->CursorXHot = (INT)pShape->XHot;
        adapter->CursorYHot = (INT)pShape->YHot;
        adapter->CursorHasShape = TRUE;
        I855HwCursorApplyLocked(adapter);
        KeReleaseSpinLock(&adapter->CursorLock, oldIrql);
        ExReleaseFastMutex(&adapter->StateLock);
        return STATUS_SUCCESS;
    }

    for (y = 0; y < pShape->Height && !needsPremultiply; ++y) {
        const ULONG* row = (const ULONG*)(srcBase + y * pShape->Pitch);
        for (x = 0; x < pShape->Width; ++x) {
            ULONG px = row[x];
            ULONG a = (px >> 24) & 0xFFu;
            ULONG r = (px >> 16) & 0xFFu;
            ULONG g = (px >>  8) & 0xFFu;
            ULONG b = (px      ) & 0xFFu;
            if (r > a || g > a || b > a) {
                needsPremultiply = TRUE;
                break;
            }
        }
    }

    ExAcquireFastMutex(&adapter->StateLock);

    RtlZeroMemory(adapter->CursorCpuVa, CURSOR_BUF_BYTES);
    for (y = 0; y < pShape->Height; ++y) {
        const ULONG* srcRow = (const ULONG*)(srcBase + y * pShape->Pitch);
        ULONG* dstRow = adapter->CursorCpuVa + (y * CURSOR_WIDTH);
        if (!needsPremultiply) {
            RtlCopyMemory(dstRow, srcRow, pShape->Width * sizeof(ULONG));
        } else {
            for (x = 0; x < pShape->Width; ++x) {
                ULONG px = srcRow[x];
                ULONG a = (px >> 24) & 0xFFu;
                if (a == 0) {
                    dstRow[x] = 0;
                } else if (a == 255u) {
                    dstRow[x] = px;
                } else {
                    ULONG r = (((px >> 16) & 0xFFu) * a + 127u) / 255u;
                    ULONG g = (((px >>  8) & 0xFFu) * a + 127u) / 255u;
                    ULONG b = (((px      ) & 0xFFu) * a + 127u) / 255u;
                    dstRow[x] = (a << 24) | (r << 16) | (g << 8) | b;
                }
            }
        }
    }

    KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
    adapter->CursorXHot = (INT)pShape->XHot;
    adapter->CursorYHot = (INT)pShape->YHot;
    adapter->CursorHasShape = TRUE;
    I855HwCursorApplyLocked(adapter);
    KeReleaseSpinLock(&adapter->CursorLock, oldIrql);

    ExReleaseFastMutex(&adapter->StateLock);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855SetPointerPosition(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_SETPOINTERPOSITION* pPos
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    KIRQL oldIrql;

    if (!adapter || !pPos || pPos->VidPnSourceId != 0) {
        return STATUS_INVALID_PARAMETER;
    }

    KeAcquireSpinLock(&adapter->CursorLock, &oldIrql);
    adapter->CursorVisible = pPos->Flags.Visible ? TRUE : FALSE;
    if (adapter->CursorVisible) {
        adapter->CursorX = pPos->X;
        adapter->CursorY = pPos->Y;
    }
    I855HwCursorApplyLocked(adapter);
    KeReleaseSpinLock(&adapter->CursorLock, oldIrql);

    return STATUS_SUCCESS;
}

/* =========================================================================
 * VidPN Management DDIs (Native 1024x768 @ 60/85/100Hz + 1024/800/640 Sources)
 * ========================================================================= */

static VOID
I855FillPanelSignalInfoForHz(
    _In_ PI855_ADAPTER Adapter,
    _In_ ULONG RefreshHz,
    _Out_ D3DKMDT_VIDEO_SIGNAL_INFO* Sig
    )
{
    Sig->VideoStandard         = D3DKMDT_VSS_OTHER;
    Sig->ActiveSize.cx         = Adapter->NativeWidth;
    Sig->ActiveSize.cy         = Adapter->NativeHeight;
    if (RefreshHz == 100u) {
        Sig->TotalSize.cx          = 1248u;
        Sig->TotalSize.cy          = 790u;
        Sig->VSyncFreq.Numerator   = 100u;
        Sig->VSyncFreq.Denominator = 1u;
        Sig->HSyncFreq.Numerator   = 79000u;
        Sig->HSyncFreq.Denominator = 1u;
        Sig->PixelRate             = 98592000u;
    } else if (RefreshHz == 85u) {
        Sig->TotalSize.cx          = 1248u;
        Sig->TotalSize.cy          = 790u;
        Sig->VSyncFreq.Numerator   = 85u;
        Sig->VSyncFreq.Denominator = 1u;
        Sig->HSyncFreq.Numerator   = 67155u;
        Sig->HSyncFreq.Denominator = 1u;
        Sig->PixelRate             = 83809524u;
    } else {
        Sig->TotalSize.cx          = (Adapter->SavedHTotalReg != 0)
                                       ? (((Adapter->SavedHTotalReg >> 16) & 0xFFFFu) + 1u)
                                       : 1344u;
        Sig->TotalSize.cy          = (Adapter->SavedVTotalReg != 0)
                                       ? (((Adapter->SavedVTotalReg >> 16) & 0xFFFFu) + 1u)
                                       : 806u;
        Sig->VSyncFreq.Numerator   = I855_PANEL_VSYNC_HZ;
        Sig->VSyncFreq.Denominator = 1u;
        Sig->HSyncFreq.Numerator   = I855_PANEL_HSYNC_HZ;
        Sig->HSyncFreq.Denominator = 1u;
        Sig->PixelRate             = I855_PANEL_PIXEL_RATE;
    }
    Sig->ScanLineOrdering      = D3DDDI_VSSLO_PROGRESSIVE;
}

static NTSTATUS APIENTRY
I855IsSupportedVidPn(
    _In_ CONST HANDLE hAdapter,
    _Inout_ DXGKARG_ISSUPPORTEDVIDPN* pIsSupportedVidPn
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIface = NULL;
    D3DKMDT_HVIDPNTOPOLOGY hTopology = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIface = NULL;
    SIZE_T numPaths = 0;
    NTSTATUS status;

    if (!adapter || !pIsSupportedVidPn) {
        return STATUS_INVALID_PARAMETER;
    }

    pIsSupportedVidPn->IsVidPnSupported = FALSE;
    if (pIsSupportedVidPn->hDesiredVidPn == NULL) {
        pIsSupportedVidPn->IsVidPnSupported = TRUE;
        return STATUS_SUCCESS;
    }

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
                 pIsSupportedVidPn->hDesiredVidPn,
                 DXGK_VIDPN_INTERFACE_VERSION_V1,
                 &vidPnIface);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = vidPnIface->pfnGetTopology(pIsSupportedVidPn->hDesiredVidPn, &hTopology, &topoIface);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = topoIface->pfnGetNumPathsFromSource(hTopology, 0, &numPaths);
    if (status == STATUS_GRAPHICS_DATASET_IS_EMPTY) {
        pIsSupportedVidPn->IsVidPnSupported = TRUE;
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    pIsSupportedVidPn->IsVidPnSupported = (numPaths <= 1u) ? TRUE : FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855RecommendFunctionalVidPn(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN* pRecommendFunctionalVidPn
    )
{
    UNREFERENCED_PARAMETER(hAdapter);
    UNREFERENCED_PARAMETER(pRecommendFunctionalVidPn);
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
}

static NTSTATUS APIENTRY
I855RecommendMonitorModes(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_RECOMMENDMONITORMODES* pArgs
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    static const ULONG rates[3] = { 60u, 85u, 100u };
    ULONG count, i;
    NTSTATUS status;

    if (!adapter || !pArgs || !pArgs->pMonitorSourceModeSetInterface || pArgs->VideoPresentTargetId != 0) {
        return STATUS_INVALID_PARAMETER;
    }

    count = adapter->RefreshOcSupported ? 3u : 1u;
    for (i = 0; i < count; ++i) {
        D3DKMDT_MONITOR_SOURCE_MODE* mode = NULL;
        status = pArgs->pMonitorSourceModeSetInterface->pfnCreateNewModeInfo(
                     pArgs->hMonitorSourceModeSet, &mode);
        if (!NT_SUCCESS(status)) {
            return status;
        }

        I855FillPanelSignalInfoForHz(adapter, rates[i], &mode->VideoSignalInfo);
        mode->ColorBasis = D3DKMDT_CB_SRGB;
        mode->ColorCoeffDynamicRanges.FirstChannel  = 8;
        mode->ColorCoeffDynamicRanges.SecondChannel = 8;
        mode->ColorCoeffDynamicRanges.ThirdChannel  = 8;
        mode->ColorCoeffDynamicRanges.FourthChannel = 8;
        mode->Origin = D3DKMDT_MCO_DRIVER;
        mode->Preference = (rates[i] == 60u) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;

        status = pArgs->pMonitorSourceModeSetInterface->pfnAddMode(pArgs->hMonitorSourceModeSet, mode);
        if (!NT_SUCCESS(status)) {
            pArgs->pMonitorSourceModeSetInterface->pfnReleaseModeInfo(pArgs->hMonitorSourceModeSet, mode);
            if (status != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
                return status;
            }
        }
    }

    return STATUS_SUCCESS;
}

static NTSTATUS
I855AddSourceModes(
    _In_ PI855_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* Iface,
    _In_ D3DKMDT_HVIDPNSOURCEMODESET ModeSet
    )
{
    ULONG i;
    NTSTATUS status;

    for (i = 0; i < I855_NUM_SOURCE_MODES; ++i) {
        ULONG w = g_I855SourceModes[i].Width;
        ULONG h = g_I855SourceModes[i].Height;
        D3DKMDT_VIDPN_SOURCE_MODE* mode = NULL;

        if (w > Adapter->NativeWidth || h > Adapter->NativeHeight) {
            continue;
        }

        status = Iface->pfnCreateNewModeInfo(ModeSet, &mode);
        if (!NT_SUCCESS(status)) {
            return status;
        }

        mode->Type = D3DKMDT_RMT_GRAPHICS;
        mode->Format.Graphics.PrimSurfSize.cx      = w;
        mode->Format.Graphics.PrimSurfSize.cy      = h;
        mode->Format.Graphics.VisibleRegionSize.cx = w;
        mode->Format.Graphics.VisibleRegionSize.cy = h;
        mode->Format.Graphics.Stride               = w * 4u;
        mode->Format.Graphics.PixelFormat          = D3DDDIFMT_A8R8G8B8;
        mode->Format.Graphics.ColorBasis           = D3DKMDT_CB_SRGB;
        mode->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;

        status = Iface->pfnAddMode(ModeSet, mode);
        if (!NT_SUCCESS(status)) {
            Iface->pfnReleaseModeInfo(ModeSet, mode);
            if (status != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
                return status;
            }
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS
I855AddTargetModes(
    _In_ PI855_ADAPTER Adapter,
    _In_ CONST DXGK_VIDPNTARGETMODESET_INTERFACE* Iface,
    _In_ D3DKMDT_HVIDPNTARGETMODESET ModeSet
    )
{
    static const ULONG rates[3] = { 60u, 85u, 100u };
    ULONG count, i;
    NTSTATUS status;

    count = Adapter->RefreshOcSupported ? 3u : 1u;
    for (i = 0; i < count; ++i) {
        D3DKMDT_VIDPN_TARGET_MODE* mode = NULL;
        status = Iface->pfnCreateNewModeInfo(ModeSet, &mode);
        if (!NT_SUCCESS(status)) {
            return status;
        }

        I855FillPanelSignalInfoForHz(Adapter, rates[i], &mode->VideoSignalInfo);
        mode->Preference = (rates[i] == 60u) ? D3DKMDT_MP_PREFERRED : D3DKMDT_MP_NOTPREFERRED;

        status = Iface->pfnAddMode(ModeSet, mode);
        if (!NT_SUCCESS(status)) {
            Iface->pfnReleaseModeInfo(ModeSet, mode);
            if (status != STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET) {
                return status;
            }
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855EnumVidPnCofuncModality(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY* pArgs
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIface = NULL;
    D3DKMDT_HVIDPNTOPOLOGY hTopology = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIface = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH* path = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH* nextPath = NULL;
    NTSTATUS status;

    if (!adapter || !pArgs) {
        return STATUS_INVALID_PARAMETER;
    }

    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
                 pArgs->hConstrainingVidPn,
                 DXGK_VIDPN_INTERFACE_VERSION_V1,
                 &vidPnIface);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = vidPnIface->pfnGetTopology(pArgs->hConstrainingVidPn, &hTopology, &topoIface);
    if (!NT_SUCCESS(status)) {
        return status;
    }

    status = topoIface->pfnAcquireFirstPathInfo(hTopology, &path);
    if (status == STATUS_GRAPHICS_DATASET_IS_EMPTY) {
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    while (path != NULL) {
        D3DDDI_VIDEO_PRESENT_SOURCE_ID srcId = path->VidPnSourceId;
        D3DDDI_VIDEO_PRESENT_TARGET_ID tgtId = path->VidPnTargetId;

        /* 1. Source mode set (1024x768, 800x600, 640x480) */
        if (pArgs->EnumPivotType != D3DKMDT_EPT_VIDPNSOURCE ||
            pArgs->EnumPivot.VidPnSourceId != srcId) {
            D3DKMDT_HVIDPNSOURCEMODESET hSrcSet = NULL;
            CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* srcIface = NULL;
            status = vidPnIface->pfnAcquireSourceModeSet(
                         pArgs->hConstrainingVidPn, srcId, &hSrcSet, &srcIface);
            if (NT_SUCCESS(status)) {
                CONST D3DKMDT_VIDPN_SOURCE_MODE* pinned = NULL;
                NTSTATUS pinSt = srcIface->pfnAcquirePinnedModeInfo(hSrcSet, &pinned);
                if (NT_SUCCESS(pinSt) && pinned != NULL) {
                    srcIface->pfnReleaseModeInfo(hSrcSet, pinned);
                    vidPnIface->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, hSrcSet);
                } else {
                    vidPnIface->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, hSrcSet);
                    hSrcSet = NULL;
                    status = vidPnIface->pfnCreateNewSourceModeSet(
                                 pArgs->hConstrainingVidPn, srcId, &hSrcSet, &srcIface);
                    if (NT_SUCCESS(status)) {
                        status = I855AddSourceModes(adapter, srcIface, hSrcSet);
                        if (NT_SUCCESS(status)) {
                            status = vidPnIface->pfnAssignSourceModeSet(
                                         pArgs->hConstrainingVidPn, srcId, hSrcSet);
                            if (!NT_SUCCESS(status)) {
                                vidPnIface->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, hSrcSet);
                            }
                        } else {
                            vidPnIface->pfnReleaseSourceModeSet(pArgs->hConstrainingVidPn, hSrcSet);
                        }
                    }
                }
            }
        }

        /* 2. Target mode set (native 1024x768 @ 60Hz LVDS panel) */
        if (pArgs->EnumPivotType != D3DKMDT_EPT_VIDPNTARGET ||
            pArgs->EnumPivot.VidPnTargetId != tgtId) {
            D3DKMDT_HVIDPNTARGETMODESET hTgtSet = NULL;
            CONST DXGK_VIDPNTARGETMODESET_INTERFACE* tgtIface = NULL;
            status = vidPnIface->pfnAcquireTargetModeSet(
                         pArgs->hConstrainingVidPn, tgtId, &hTgtSet, &tgtIface);
            if (NT_SUCCESS(status)) {
                CONST D3DKMDT_VIDPN_TARGET_MODE* pinned = NULL;
                NTSTATUS pinSt = tgtIface->pfnAcquirePinnedModeInfo(hTgtSet, &pinned);
                if (NT_SUCCESS(pinSt) && pinned != NULL) {
                    tgtIface->pfnReleaseModeInfo(hTgtSet, pinned);
                    vidPnIface->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, hTgtSet);
                } else {
                    vidPnIface->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, hTgtSet);
                    hTgtSet = NULL;
                    status = vidPnIface->pfnCreateNewTargetModeSet(
                                 pArgs->hConstrainingVidPn, tgtId, &hTgtSet, &tgtIface);
                    if (NT_SUCCESS(status)) {
                        status = I855AddTargetModes(adapter, tgtIface, hTgtSet);
                        if (NT_SUCCESS(status)) {
                            status = vidPnIface->pfnAssignTargetModeSet(
                                         pArgs->hConstrainingVidPn, tgtId, hTgtSet);
                            if (!NT_SUCCESS(status)) {
                                vidPnIface->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, hTgtSet);
                            }
                        } else {
                            vidPnIface->pfnReleaseTargetModeSet(pArgs->hConstrainingVidPn, hTgtSet);
                        }
                    }
                }
            }
        }

        /* 3. Update rotation & scaling support (Identity + Centered + Stretched + AspectRatio) */
        {
            BOOLEAN updateRot = (pArgs->EnumPivotType != D3DKMDT_EPT_ROTATION ||
                                 pArgs->EnumPivot.VidPnSourceId != srcId ||
                                 pArgs->EnumPivot.VidPnTargetId != tgtId);
            BOOLEAN updateScale = (pArgs->EnumPivotType != D3DKMDT_EPT_SCALING ||
                                   pArgs->EnumPivot.VidPnSourceId != srcId ||
                                   pArgs->EnumPivot.VidPnTargetId != tgtId);
            if ((updateRot && path->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED) ||
                (updateScale && path->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED)) {
                D3DKMDT_VIDPN_PRESENT_PATH modPath;
                RtlCopyMemory(&modPath, path, sizeof(modPath));
                if (updateRot && modPath.ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED) {
                    RtlZeroMemory(&modPath.ContentTransformation.RotationSupport,
                                  sizeof(modPath.ContentTransformation.RotationSupport));
                    modPath.ContentTransformation.RotationSupport.Identity = 1;
                }
                if (updateScale && modPath.ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED) {
                    RtlZeroMemory(&modPath.ContentTransformation.ScalingSupport,
                                  sizeof(modPath.ContentTransformation.ScalingSupport));
                    modPath.ContentTransformation.ScalingSupport.Identity = 1;
                    modPath.ContentTransformation.ScalingSupport.Centered = 1;
                    modPath.ContentTransformation.ScalingSupport.Stretched = 1;
                    modPath.ContentTransformation.ScalingSupport.AspectRatioCenteredMax = 1;
                }
                (VOID)topoIface->pfnUpdatePathSupportInfo(hTopology, &modPath);
            }
        }

        nextPath = NULL;
        status = topoIface->pfnAcquireNextPathInfo(hTopology, path, &nextPath);
        topoIface->pfnReleasePathInfo(hTopology, path);
        if (status == STATUS_GRAPHICS_NO_MORE_ELEMENTS_IN_DATASET) {
            break;
        }
        if (!NT_SUCCESS(status)) {
            return status;
        }
        path = nextPath;
    }

    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855CommitVidPn(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_COMMITVIDPN* pCommitVidPn
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    CONST DXGK_VIDPN_INTERFACE* vidPnIface = NULL;
    D3DKMDT_HVIDPNTOPOLOGY hTopology = NULL;
    CONST DXGK_VIDPNTOPOLOGY_INTERFACE* topoIface = NULL;
    D3DKMDT_HVIDPNSOURCEMODESET hSrcSet = NULL;
    CONST DXGK_VIDPNSOURCEMODESET_INTERFACE* srcIface = NULL;
    CONST D3DKMDT_VIDPN_SOURCE_MODE* pinnedSrc = NULL;
    D3DKMDT_HVIDPNTARGETMODESET hTgtSet = NULL;
    CONST DXGK_VIDPNTARGETMODESET_INTERFACE* tgtIface = NULL;
    CONST D3DKMDT_VIDPN_TARGET_MODE* pinnedTgt = NULL;
    CONST D3DKMDT_VIDPN_PRESENT_PATH* path = NULL;
    ULONG newW, newH, newHz;
    I855_SCALE_MODE newScale = I855ScaleStretched;
    BOOLEAN modeChanged = FALSE;
    NTSTATUS status;

    if (!adapter || !pCommitVidPn) {
        return STATUS_INVALID_PARAMETER;
    }

    if (pCommitVidPn->Flags.PathPoweredOff) {
        return STATUS_SUCCESS;
    }

    newW  = adapter->NativeWidth;
    newH  = adapter->NativeHeight;
    newHz = adapter->CurrentRefreshHz ? adapter->CurrentRefreshHz : 60u;

    /* Extract pinned source resolution and path scaling transform */
    status = adapter->DxgkInterface.DxgkCbQueryVidPnInterface(
                 pCommitVidPn->hFunctionalVidPn,
                 DXGK_VIDPN_INTERFACE_VERSION_V1,
                 &vidPnIface);
    if (NT_SUCCESS(status)) {
        if (NT_SUCCESS(vidPnIface->pfnAcquireSourceModeSet(
                           pCommitVidPn->hFunctionalVidPn,
                           pCommitVidPn->AffectedVidPnSourceId,
                           &hSrcSet,
                           &srcIface))) {
            NTSTATUS pinSt = srcIface->pfnAcquirePinnedModeInfo(hSrcSet, &pinnedSrc);
            if (NT_SUCCESS(pinSt) && pinnedSrc != NULL) {
                if (pinnedSrc->Type == D3DKMDT_RMT_GRAPHICS &&
                    pinnedSrc->Format.Graphics.PrimSurfSize.cx > 0 &&
                    pinnedSrc->Format.Graphics.PrimSurfSize.cy > 0 &&
                    pinnedSrc->Format.Graphics.PrimSurfSize.cx <= adapter->NativeWidth &&
                    pinnedSrc->Format.Graphics.PrimSurfSize.cy <= adapter->NativeHeight) {
                    newW = pinnedSrc->Format.Graphics.PrimSurfSize.cx;
                    newH = pinnedSrc->Format.Graphics.PrimSurfSize.cy;
                }
                srcIface->pfnReleaseModeInfo(hSrcSet, pinnedSrc);
            }
            vidPnIface->pfnReleaseSourceModeSet(pCommitVidPn->hFunctionalVidPn, hSrcSet);
        }

        if (NT_SUCCESS(vidPnIface->pfnAcquireTargetModeSet(
                           pCommitVidPn->hFunctionalVidPn,
                           0,
                           &hTgtSet,
                           &tgtIface))) {
            NTSTATUS pinSt = tgtIface->pfnAcquirePinnedModeInfo(hTgtSet, &pinnedTgt);
            if (NT_SUCCESS(pinSt) && pinnedTgt != NULL) {
                ULONG num = pinnedTgt->VideoSignalInfo.VSyncFreq.Numerator;
                ULONG den = pinnedTgt->VideoSignalInfo.VSyncFreq.Denominator;
                if (den != 0) {
                    ULONG hz = (num + (den >> 1)) / den;
                    if (hz >= 95u) {
                        newHz = 100u;
                    } else if (hz >= 80u) {
                        newHz = 85u;
                    } else {
                        newHz = 60u;
                    }
                }
                tgtIface->pfnReleaseModeInfo(hTgtSet, pinnedTgt);
            }
            vidPnIface->pfnReleaseTargetModeSet(pCommitVidPn->hFunctionalVidPn, hTgtSet);
        }

        if (NT_SUCCESS(vidPnIface->pfnGetTopology(
                           pCommitVidPn->hFunctionalVidPn, &hTopology, &topoIface))) {
            if (NT_SUCCESS(topoIface->pfnAcquirePathInfo(
                               hTopology, pCommitVidPn->AffectedVidPnSourceId, 0, &path)) &&
                path != NULL) {
                if (path->ContentTransformation.Scaling == D3DKMDT_VPPS_CENTERED) {
                    newScale = I855ScaleCentered;
                } else {
                    newScale = I855ScaleStretched;
                }
                topoIface->pfnReleasePathInfo(hTopology, path);
            }
        }
    }

    ExAcquireFastMutex(&adapter->StateLock);
    status = I855MapFrameBuffer(adapter);
    if (NT_SUCCESS(status)) {
        if (newW == adapter->NativeWidth && newH == adapter->NativeHeight) {
            newScale = I855ScaleIdentity;
        }
        if (adapter->SourceWidth != newW || adapter->SourceHeight != newH ||
            adapter->ScaleMode != newScale) {
            modeChanged = TRUE;
            adapter->SourceWidth  = newW;
            adapter->SourceHeight = newH;
            adapter->ScaleMode    = newScale;
            I855UpdateScaleTablesLocked(adapter);
            /* Clear black borders cleanly on mode / scaling switch */
            I855BlackOutScreen(adapter);
            I855HwCursorUpdate(adapter);
        }
        if (newHz != adapter->CurrentRefreshHz) {
            modeChanged = TRUE;
            I855SetRefreshRateLocked(adapter, newHz);
        }
        if (adapter->AdapterPowerState == PowerDeviceD0 &&
            adapter->MonitorPowerState == PowerDeviceD0 && !adapter->PanelPoweredOn) {
            I855SetPanelPower(adapter, TRUE);
        }
    }
    ExReleaseFastMutex(&adapter->StateLock);

    if (modeChanged) {
        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
                   "i855kmdod: CommitVidPn mode=%ux%u@%uHz scale=%u\n",
                   newW, newH, adapter->CurrentRefreshHz, (ULONG)newScale);
    }

    return status;
}

static NTSTATUS APIENTRY
I855UpdateActiveVidPnPresentPath(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH* pArgs
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    if (!adapter || !pArgs) {
        return STATUS_INVALID_PARAMETER;
    }

    ExAcquireFastMutex(&adapter->StateLock);
    if (adapter->SourceWidth != adapter->NativeWidth ||
        adapter->SourceHeight != adapter->NativeHeight) {
        I855_SCALE_MODE newScale =
            (pArgs->VidPnPresentPathInfo.ContentTransformation.Scaling == D3DKMDT_VPPS_CENTERED)
            ? I855ScaleCentered : I855ScaleStretched;
        if (newScale != adapter->ScaleMode) {
            adapter->ScaleMode = newScale;
            I855UpdateScaleTablesLocked(adapter);
            I855BlackOutScreen(adapter);
            I855HwCursorUpdate(adapter);
        }
    }
    ExReleaseFastMutex(&adapter->StateLock);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855SetVidPnSourceVisibility(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_SETVIDPNSOURCEVISIBILITY* pVis
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    if (!adapter || !pVis) {
        return STATUS_INVALID_PARAMETER;
    }

    ExAcquireFastMutex(&adapter->StateLock);
    adapter->SourceVisible = pVis->Visible ? TRUE : FALSE;
    if (!adapter->SourceVisible) {
        I855HwCursorUpdate(adapter);
        I855BlackOutScreen(adapter);
    } else {
        I855HwCursorUpdate(adapter);
    }
    ExReleaseFastMutex(&adapter->StateLock);
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY
I855QueryVidPnHWCapability(
    _In_ CONST HANDLE hAdapter,
    _Inout_ DXGKARG_QUERYVIDPNHWCAPABILITY* pCaps
    )
{
    UNREFERENCED_PARAMETER(hAdapter);
    if (!pCaps) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlZeroMemory(&pCaps->VidPnHWCaps, sizeof(pCaps->VidPnHWCaps));
    pCaps->VidPnHWCaps.DriverScaling = 1;
    return STATUS_SUCCESS;
}

/* =========================================================================
 * Fast Write-Combined PresentDisplayOnly (Native 1:1, Centered, & Stretched)
 * ========================================================================= */

static VOID
I855BlitRectToFb(
    _In_ PI855_ADAPTER Adapter,
    _In_ const UCHAR* SrcBase,
    _In_ LONG SrcPitch,
    _In_ ULONG BytesPerPixel,
    _In_ const RECT* Rc
    )
{
    LONG left   = Rc->left;
    LONG top    = Rc->top;
    LONG right  = Rc->right;
    LONG bottom = Rc->bottom;
    LONG y, rowBytes;
    const UCHAR* srcRow;
    UCHAR* dstRow;

    if (left < 0) left = 0;
    if (top  < 0) top  = 0;
    if (right  > (LONG)Adapter->SourceWidth)  right  = (LONG)Adapter->SourceWidth;
    if (bottom > (LONG)Adapter->SourceHeight) bottom = (LONG)Adapter->SourceHeight;
    if (left >= right || top >= bottom) {
        return;
    }

    /* Fast path 1: Native 1024x768 1:1 OR Centered 1:1 */
    if (Adapter->ScaleMode == I855ScaleIdentity || Adapter->ScaleMode == I855ScaleCentered) {
        LONG offX = (LONG)Adapter->CenterOffsetX;
        LONG offY = (LONG)Adapter->CenterOffsetY;

        if (BytesPerPixel == 4u) {
            rowBytes = (right - left) * 4L;
            srcRow = SrcBase + (top * SrcPitch) + (left * 4L);
            dstRow = Adapter->FbBase + ((top + offY) * (LONG)Adapter->NativePitch) + ((left + offX) * 4L);

            if (Adapter->ScaleMode == I855ScaleIdentity &&
                left == 0 && right == (LONG)Adapter->NativeWidth &&
                SrcPitch == (LONG)Adapter->NativePitch) {
                RtlCopyMemory(dstRow, srcRow, (SIZE_T)(bottom - top) * (SIZE_T)Adapter->NativePitch);
                return;
            }

            for (y = top; y < bottom; ++y) {
                RtlCopyMemory(dstRow, srcRow, (SIZE_T)rowBytes);
                srcRow += SrcPitch;
                dstRow += Adapter->NativePitch;
            }
        } else if (BytesPerPixel == 3u) {
            LONG x;
            for (y = top; y < bottom; ++y) {
                const UCHAR* s = SrcBase + (y * SrcPitch) + (left * 3L);
                ULONG* d = (ULONG*)(Adapter->FbBase + ((y + offY) * (LONG)Adapter->NativePitch) + ((left + offX) * 4L));
                for (x = left; x < right; ++x) {
                    *d++ = ((ULONG)s[0]) | ((ULONG)s[1] << 8) | ((ULONG)s[2] << 16) | 0xFF000000u;
                    s += 3;
                }
            }
        }
        return;
    }

    /* Fast path 2: Stretched 4:3 scaling (800x600 or 640x480 -> 1024x768) using WC line bursts */
    {
        LONG dstLeft   = (left   * (LONG)Adapter->NativeWidth)  / (LONG)Adapter->SourceWidth;
        LONG dstTop    = (top    * (LONG)Adapter->NativeHeight) / (LONG)Adapter->SourceHeight;
        LONG dstRight  = ((right  * (LONG)Adapter->NativeWidth)  + (LONG)Adapter->SourceWidth  - 1L) / (LONG)Adapter->SourceWidth;
        LONG dstBottom = ((bottom * (LONG)Adapter->NativeHeight) + (LONG)Adapter->SourceHeight - 1L) / (LONG)Adapter->SourceHeight;
        LONG dy, dx, spanPixels, lastSrcY = -1;
        ULONG* lineBuf = Adapter->ScaleLineBuf;

        if (dstLeft < 0) dstLeft = 0;
        if (dstTop  < 0) dstTop  = 0;
        if (dstRight  > (LONG)Adapter->NativeWidth)  dstRight  = (LONG)Adapter->NativeWidth;
        if (dstBottom > (LONG)Adapter->NativeHeight) dstBottom = (LONG)Adapter->NativeHeight;
        spanPixels = dstRight - dstLeft;
        if (spanPixels <= 0 || dstTop >= dstBottom) {
            return;
        }

        dstRow = Adapter->FbBase + (dstTop * (LONG)Adapter->NativePitch) + (dstLeft * 4L);
        for (dy = dstTop; dy < dstBottom; ++dy) {
            LONG sy = (LONG)Adapter->ScaleMapY[dy];
            if (sy != lastSrcY) {
                if (BytesPerPixel == 4u) {
                    const ULONG* sLine = (const ULONG*)(SrcBase + (sy * SrcPitch));
                    for (dx = 0; dx < spanPixels; ++dx) {
                        lineBuf[dx] = sLine[Adapter->ScaleMapX[dstLeft + dx]];
                    }
                } else {
                    const UCHAR* sLine = SrcBase + (sy * SrcPitch);
                    for (dx = 0; dx < spanPixels; ++dx) {
                        const UCHAR* p = sLine + (Adapter->ScaleMapX[dstLeft + dx] * 3u);
                        lineBuf[dx] = ((ULONG)p[0]) | ((ULONG)p[1] << 8) | ((ULONG)p[2] << 16) | 0xFF000000u;
                    }
                }
                lastSrcY = sy;
            }
            /* Single sequential Write-Combined burst copy per destination scanline */
            RtlCopyMemory(dstRow, lineBuf, (SIZE_T)spanPixels * sizeof(ULONG));
            dstRow += Adapter->NativePitch;
        }
    }
}

static NTSTATUS APIENTRY
I855PresentDisplayOnly(
    _In_ CONST HANDLE hAdapter,
    _In_ CONST DXGKARG_PRESENT_DISPLAYONLY* pPresent
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)hAdapter;
    ULONG i;
    const UCHAR* src;

    if (!adapter || !pPresent) {
        return STATUS_INVALID_PARAMETER;
    }
    if (pPresent->VidPnSourceId != 0 || pPresent->BytesPerPixel < 3u) {
        return STATUS_INVALID_PARAMETER;
    }
    if (!adapter->FbBase || !adapter->SourceVisible || !adapter->PanelPoweredOn ||
        adapter->MonitorPowerState != PowerDeviceD0) {
        return STATUS_SUCCESS;
    }

    src = (const UCHAR*)pPresent->pSource;
    if (!src) {
        return STATUS_SUCCESS;
    }

    {
        ULONG hwDone = 0u;
        if (pPresent->NumMoves > 0u &&
            adapter->RingReady &&
            adapter->ActiveBoCount == 0u &&
            adapter->ScaleMode == I855ScaleIdentity &&
            pPresent->BytesPerPixel == 4u &&
            pPresent->Flags.Rotate == 0u) {
            ULONG bltCmd[16 * 8];
            ULONG nCmd = 0u;
            BOOLEAN hwOk = TRUE;

            ExAcquireFastMutex(&adapter->GpuLock);
            if (adapter->ActiveBoCount == 0u &&
                adapter->MmioBase &&
                (I855ReadReg(adapter, I855_REG_ESR) & ~adapter->BaselineEsr) == 0u) {
                for (i = 0; i < pPresent->NumMoves; ++i) {
                    const D3DKMT_MOVE_RECT* m = &pPresent->pMoves[i];
                    LONG dstL = m->DestRect.left;
                    LONG dstT = m->DestRect.top;
                    LONG dstR = m->DestRect.right;
                    LONG dstB = m->DestRect.bottom;
                    LONG w    = dstR - dstL;
                    LONG h    = dstB - dstT;
                    LONG srcX = m->SourcePoint.x;
                    LONG srcY = m->SourcePoint.y;

                    if (dstL < 0 || dstT < 0 ||
                        dstR > (LONG)adapter->NativeWidth ||
                        dstB > (LONG)adapter->NativeHeight ||
                        srcX < 0 || srcY < 0 ||
                        (srcX + w) > (LONG)adapter->NativeWidth ||
                        (srcY + h) > (LONG)adapter->NativeHeight ||
                        w <= 0 || h <= 0 || (w * h) < 4096) {
                        hwOk = FALSE;
                        break;
                    }

                    bltCmd[nCmd + 0] = I855_XY_SRC_COPY_BLT_32;
                    bltCmd[nCmd + 1] = I855_BR13_8888_SRCCOPY | (adapter->NativePitch & 0xFFFFu);
                    bltCmd[nCmd + 2] = (((ULONG)dstT & 0xFFFFu) << 16) | ((ULONG)dstL & 0xFFFFu);
                    bltCmd[nCmd + 3] = (((ULONG)dstB & 0xFFFFu) << 16) | ((ULONG)dstR & 0xFFFFu);
                    bltCmd[nCmd + 4] = 0u; /* Dest GTT offset = Display Plane B FB */
                    bltCmd[nCmd + 5] = (((ULONG)srcY & 0xFFFFu) << 16) | ((ULONG)srcX & 0xFFFFu);
                    bltCmd[nCmd + 6] = (adapter->NativePitch & 0xFFFFu);
                    bltCmd[nCmd + 7] = 0u; /* Src GTT offset = Display Plane B FB */
                    nCmd += 8u;
                    hwDone = i + 1u;

                    if (nCmd == 16u * 8u) {
                        if (I855GpuSubmitLocked(adapter, bltCmd, nCmd, I855_EXEC_FLUSH, NULL) != I855_ESC_OK) {
                            hwDone -= (nCmd / 8u);
                            nCmd = 0u;
                            hwOk = FALSE;
                            break;
                        }
                        nCmd = 0u;
                    }
                }
                if (nCmd > 0u) {
                    if (I855GpuSubmitLocked(adapter, bltCmd, nCmd,
                                            I855_EXEC_FLUSH | I855_EXEC_WAIT_IDLE, NULL) == I855_ESC_OK) {
                        adapter->HwMoveBlts += hwDone;
                    } else {
                        hwDone -= (nCmd / 8u);
                        hwOk = FALSE;
                    }
                } else if (hwOk && hwDone > 0u) {
                    (VOID)I855GpuWaitSeqnoLocked(adapter, adapter->LastSeqno, 3000u);
                    adapter->HwMoveBlts += hwDone;
                }
                (void)hwOk;
            }
            ExReleaseFastMutex(&adapter->GpuLock);
        }

        for (i = hwDone; i < pPresent->NumMoves; ++i) {
            I855BlitRectToFb(adapter, src, pPresent->Pitch, pPresent->BytesPerPixel,
                             &pPresent->pMoves[i].DestRect);
        }
    }

    for (i = 0; i < pPresent->NumDirtyRects; ++i) {
        I855BlitRectToFb(adapter, src, pPresent->Pitch, pPresent->BytesPerPixel,
                         &pPresent->pDirtyRect[i]);
    }

    return STATUS_SUCCESS;
}

/* =========================================================================
 * System Display (BSOD / Bugcheck) DDIs
 * ========================================================================= */

static NTSTATUS APIENTRY
I855SystemDisplayEnable(
    _In_ PVOID MiniportDeviceContext,
    _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
    _In_opt_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags,
    _Out_ UINT* Width,
    _Out_ UINT* Height,
    _Out_ D3DDDIFORMAT* ColorFormat
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    UNREFERENCED_PARAMETER(TargetId);
    UNREFERENCED_PARAMETER(Flags);

    if (!adapter || !Width || !Height || !ColorFormat) {
        return STATUS_INVALID_PARAMETER;
    }

    if (adapter->MmioBase) {
        I855WriteReg(adapter, I855_REG_CURBCNTR, MCURSOR_MODE_DISABLE);
        I855WriteReg(adapter, I855_REG_CURBBASE, 0u);
        if (!adapter->PanelPoweredOn) {
            I855SetPanelPower(adapter, TRUE);
        }
    }

    *Width       = adapter->NativeWidth;
    *Height      = adapter->NativeHeight;
    *ColorFormat = adapter->ColorFormat;
    return STATUS_SUCCESS;
}

static VOID APIENTRY
I855SystemDisplayWrite(
    _In_ PVOID MiniportDeviceContext,
    _In_reads_bytes_(SourceHeight * SourceStride) PVOID Source,
    _In_ UINT SourceWidth,
    _In_ UINT SourceHeight,
    _In_ UINT SourceStride,
    _In_ UINT PositionX,
    _In_ UINT PositionY
    )
{
    PI855_ADAPTER adapter = (PI855_ADAPTER)MiniportDeviceContext;
    UINT y, copyW;
    const UCHAR* src;
    UCHAR* dst;

    if (!adapter || !adapter->FbBase || !Source) {
        return;
    }
    if (PositionX >= adapter->NativeWidth || PositionY >= adapter->NativeHeight) {
        return;
    }

    copyW = SourceWidth;
    if (PositionX + copyW > adapter->NativeWidth) {
        copyW = adapter->NativeWidth - PositionX;
    }

    src = (const UCHAR*)Source;
    dst = adapter->FbBase + (PositionY * adapter->NativePitch) + (PositionX * 4u);

    for (y = 0; y < SourceHeight && (PositionY + y) < adapter->NativeHeight; ++y) {
        RtlCopyMemory(dst, src, copyW * 4u);
        src += SourceStride;
        dst += adapter->NativePitch;
    }
}

/* =========================================================================
 * Self-Contained 1507 dxgkrnl.sys KMDOD Registration (Replaces dispmprt.lib)
 * ========================================================================= */

static NTSTATUS
I855QueryDxgkInitDod(_Out_ PFN_DXGK_INITIALIZE_DOD* OutFn)
{
    UNICODE_STRING svcPath, devPath;
    PFILE_OBJECT fileObj = NULL;
    PDEVICE_OBJECT devObj = NULL;
    PIRP irp;
    KEVENT evt;
    IO_STATUS_BLOCK iosb;
    PFN_DXGK_INITIALIZE_DOD fn = NULL;
    NTSTATUS status;
    ULONG retry;

    *OutFn = NULL;

    RtlInitUnicodeString(&svcPath,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\DXGKrnl");
    status = ZwLoadDriver(&svcPath);
    if (!NT_SUCCESS(status) && status != STATUS_IMAGE_ALREADY_LOADED) {
        return status;
    }

    RtlInitUnicodeString(&devPath, L"\\Device\\DxgKrnl");
    status = STATUS_UNSUCCESSFUL;
    for (retry = 0; retry < 10; ++retry) {
        status = IoGetDeviceObjectPointer(&devPath, FILE_ALL_ACCESS, &fileObj, &devObj);
        if (NT_SUCCESS(status)) {
            break;
        }
        I855SleepMs(5);
    }
    if (!NT_SUCCESS(status)) {
        return status;
    }

    KeInitializeEvent(&evt, NotificationEvent, FALSE);
    RtlZeroMemory(&iosb, sizeof(iosb));
    irp = IoBuildDeviceIoControlRequest(
              IOCTL_DXGK_GET_KMDOD_INIT,
              devObj,
              NULL, 0,
              &fn, sizeof(fn),
              TRUE,
              &evt,
              &iosb);
    if (!irp) {
        ObDereferenceObject(fileObj);
        return STATUS_INSUFFICIENT_RESOURCES;
    }

    status = IofCallDriver(devObj, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&evt, Executive, KernelMode, FALSE, NULL);
        status = iosb.Status;
    }

    ObDereferenceObject(fileObj);

    if (NT_SUCCESS(status) && fn != NULL) {
        *OutFn = fn;
        return STATUS_SUCCESS;
    }
    return NT_SUCCESS(status) ? STATUS_UNSUCCESSFUL : status;
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    KMDDOD_INITIALIZATION_DATA initData;
    PFN_DXGK_INITIALIZE_DOD pfnInitDod = NULL;
    NTSTATUS status;

    if (!DriverObject || !RegistryPath) {
        return STATUS_INVALID_PARAMETER;
    }

    status = I855QueryDxgkInitDod(&pfnInitDod);
    if (!NT_SUCCESS(status)) {
        DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_ERROR_LEVEL,
                   "i855kmdod: Failed to acquire DxgkInitializeDisplayOnlyDriver: 0x%08X\n",
                   status);
        return status;
    }

    RtlZeroMemory(&initData, sizeof(initData));
    initData.Version                                       = DXGKDDI_INTERFACE_VERSION_WDDM1_3;
    initData.DxgkDdiAddDevice                              = I855AddDevice;
    initData.DxgkDdiStartDevice                            = I855StartDevice;
    initData.DxgkDdiStopDevice                             = I855StopDevice;
    initData.DxgkDdiRemoveDevice                           = I855RemoveDevice;
    initData.DxgkDdiDispatchIoRequest                      = I855DispatchIoRequest;
    initData.DxgkDdiInterruptRoutine                       = I855InterruptRoutine;
    initData.DxgkDdiDpcRoutine                             = I855DpcRoutine;
    initData.DxgkDdiQueryChildRelations                    = I855QueryChildRelations;
    initData.DxgkDdiQueryChildStatus                       = I855QueryChildStatus;
    initData.DxgkDdiQueryDeviceDescriptor                  = I855QueryDeviceDescriptor;
    initData.DxgkDdiSetPowerState                          = I855SetPowerState;
    initData.DxgkDdiResetDevice                            = I855ResetDevice;
    initData.DxgkDdiUnload                                 = I855Unload;
    initData.DxgkDdiQueryInterface                         = I855QueryInterface;
    initData.DxgkDdiQueryAdapterInfo                       = I855QueryAdapterInfo;
    initData.DxgkDdiSetPointerPosition                     = I855SetPointerPosition;
    initData.DxgkDdiSetPointerShape                        = I855SetPointerShape;
    initData.DxgkDdiEscape                                 = I855Escape;
    initData.DxgkDdiIsSupportedVidPn                       = I855IsSupportedVidPn;
    initData.DxgkDdiRecommendFunctionalVidPn               = I855RecommendFunctionalVidPn;
    initData.DxgkDdiEnumVidPnCofuncModality                = I855EnumVidPnCofuncModality;
    initData.DxgkDdiSetVidPnSourceVisibility               = I855SetVidPnSourceVisibility;
    initData.DxgkDdiCommitVidPn                            = I855CommitVidPn;
    initData.DxgkDdiUpdateActiveVidPnPresentPath           = I855UpdateActiveVidPnPresentPath;
    initData.DxgkDdiRecommendMonitorModes                  = I855RecommendMonitorModes;
    initData.DxgkDdiGetScanLine                            = I855GetScanLine;
    initData.DxgkDdiQueryVidPnHWCapability                 = I855QueryVidPnHWCapability;
    initData.DxgkDdiPresentDisplayOnly                     = I855PresentDisplayOnly;
    initData.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = I855StopDeviceAndReleasePostDisplayOwnership;
    initData.DxgkDdiSystemDisplayEnable                    = I855SystemDisplayEnable;
    initData.DxgkDdiSystemDisplayWrite                     = I855SystemDisplayWrite;
    initData.DxgkDdiControlInterrupt                       = I855ControlInterrupt;

    status = pfnInitDod(DriverObject, RegistryPath, &initData);
    DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL,
               "i855kmdod v1.3: DxgkInitializeDisplayOnlyDriver -> 0x%08X\n", status);
    return status;
}
