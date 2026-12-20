/*
 * i855_esc.h — Shared User/Kernel Escape Protocol for Intel 855GM (i855kmdod v1.3)
 *
 * Allows any user-mode process (OpenGL 1.3 driver, 3D demos, YUV video overlay players)
 * to allocate GTT-mapped 855GM GPU buffers, submit 2D BLT / Gen 2 3D command batches
 * to Primary Ring Buffer 0 (PRB0), present frames, and drive the 855GM Hardware YUV
 * Video Overlay Engine (OVADD / MI_OVERLAY_FLIP) on Pipe B.
 */
#ifndef I855_ESC_H
#define I855_ESC_H

#define I855_ESC_MAGIC              0x35353849u  /* 'I855' */
#define I855_ESC_VERSION            1u

/* Escape operations */
#define I855_ESC_GET_INFO           1u
#define I855_ESC_ALLOC_BO           2u
#define I855_ESC_FREE_BO            3u
#define I855_ESC_WRITE_BO           4u
#define I855_ESC_READ_BO            5u
#define I855_ESC_EXEC_RING          6u
#define I855_ESC_PRESENT_BO         7u
#define I855_ESC_CLEANUP_PID        8u
#define I855_ESC_RESET_RING         9u
#define I855_ESC_OVERLAY_PUT        10u
#define I855_ESC_OVERLAY_OFF        11u
#define I855_ESC_DUMP_RING          12u

/* Allocation flags */
#define I855_BO_CONTIGUOUS          0x00000001u
#define I855_BO_UNCACHED            0x00000002u

/* Exec flags */
#define I855_EXEC_WAIT_IDLE         0x00000001u
#define I855_EXEC_FLUSH             0x00000002u

/* Present flags */
#define I855_PRESENT_WAIT_VSYNC     0x00000001u
#define I855_PRESENT_WAIT_IDLE      0x00000002u
#define I855_PRESENT_3D_CLOBBERED   0x00000004u /* Out: kernel used 3D engine to scale present */

/* Overlay formats & flags */
#define I855_OVL_FMT_YUY2           0u  /* Packed YUV 4:2:2 (YUYV) */
#define I855_OVL_FMT_I420           1u  /* Planar YUV 4:2:0 (Y, U, V planes) */
#define I855_OVL_FLAG_COLORKEY      0x00000001u

/* Limits */
#define I855_MAX_BOS                256u
#define I855_MAX_BO_BYTES           (16u * 1024u * 1024u)
#define I855_MAX_EXEC_DWORDS        12288u       /* 48 KB per ring submission */
#define I855_MAX_IO_BYTES           (256u * 1024u)

/* Status codes returned in Hdr.Status */
#define I855_ESC_OK                 0u
#define I855_ESC_ERR_BAD_MAGIC      1u
#define I855_ESC_ERR_BAD_PARAM      2u
#define I855_ESC_ERR_NO_RING        3u
#define I855_ESC_ERR_NO_MEMORY      4u
#define I855_ESC_ERR_BAD_HANDLE     5u
#define I855_ESC_ERR_TIMEOUT        6u
#define I855_ESC_ERR_POWER_OFF      7u

#pragma pack(push, 4)

typedef struct _I855_ESC_HDR {
    unsigned long Magic;
    unsigned long Version;
    unsigned long Op;
    unsigned long Status;
} I855_ESC_HDR;

typedef struct _I855_ESC_INFO {
    I855_ESC_HDR  Hdr;
    unsigned long NativeWidth;
    unsigned long NativeHeight;
    unsigned long NativePitch;
    unsigned long FbGttOffset;
    unsigned long RingReady;
    unsigned long RingGttOffset;
    unsigned long RingSize;
    unsigned long HwsPhys;
    unsigned long PrbHead;
    unsigned long PrbTail;
    unsigned long PrbCtl;
    unsigned long InstDone;
    unsigned long Eir;
    unsigned long Esr;
    unsigned long PgeTblCtl;
    unsigned long PgeTblEr;
    unsigned long TotalDynGttPages;
    unsigned long FreeDynGttPages;
    unsigned long ActiveBoCount;
    unsigned long SubmittedBatches;
    unsigned long LastSeqno;
    unsigned long CompletedSeqno;
    unsigned long VSyncIrqCount;
    /* v1.3 additions (backward-compatible tail) */
    unsigned long Ipeir;
    unsigned long Ipehr;
    unsigned long Dovsta;
    unsigned long OverlayReady;
} I855_ESC_INFO;

typedef struct _I855_ESC_ALLOC {
    I855_ESC_HDR  Hdr;
    unsigned long Size;          /* In: requested bytes */
    unsigned long Flags;         /* In: I855_BO_* */
    unsigned long Handle;        /* Out: 1..I855_MAX_BOS */
    unsigned long GttOffset;     /* Out: GPU aperture offset (bytes) */
    unsigned long ActualSize;    /* Out: page-aligned size */
    unsigned long PhysAddr;      /* Out: physical address if contiguous, else 0 */
} I855_ESC_ALLOC;

typedef struct _I855_ESC_FREE {
    I855_ESC_HDR  Hdr;
    unsigned long Handle;        /* In: handle to free */
} I855_ESC_FREE;

typedef struct _I855_ESC_BO_IO {
    I855_ESC_HDR  Hdr;
    unsigned long Handle;        /* In */
    unsigned long Offset;        /* In: byte offset within BO */
    unsigned long Size;          /* In: bytes to write/read (<= I855_MAX_IO_BYTES) */
    unsigned long Reserved;
    /* Followed immediately by unsigned char Data[Size] */
} I855_ESC_BO_IO;

typedef struct _I855_ESC_EXEC {
    I855_ESC_HDR  Hdr;
    unsigned long NumDwords;     /* In: count of 32-bit GPU commands (<= I855_MAX_EXEC_DWORDS) */
    unsigned long Flags;         /* In: I855_EXEC_* */
    unsigned long Seqno;         /* Out: assigned sequence number */
    unsigned long CompletedSeqno;/* Out: hardware-retired sequence number */
    unsigned long PrbHead;       /* Out: PRB0_HEAD after exec */
    unsigned long PrbTail;       /* Out: PRB0_TAIL after exec */
    unsigned long InstDone;      /* Out: INSTDONE after exec */
    unsigned long Eir;           /* Out: EIR */
    unsigned long Esr;           /* Out: ESR */
    /* Followed immediately by unsigned long Dwords[NumDwords] */
} I855_ESC_EXEC;

typedef struct _I855_ESC_PRESENT {
    I855_ESC_HDR  Hdr;
    unsigned long SrcHandle;     /* In: source BO handle (32bpp ARGB/XRGB) */
    unsigned long SrcPitch;      /* In: source stride in bytes (4-byte aligned) */
    unsigned long SrcX;          /* In */
    unsigned long SrcY;          /* In */
    unsigned long DstX;          /* In */
    unsigned long DstY;          /* In */
    unsigned long Width;         /* In */
    unsigned long Height;        /* In */
    unsigned long Flags;         /* In: I855_PRESENT_* */
    unsigned long Seqno;         /* Out */
} I855_ESC_PRESENT;

typedef struct _I855_ESC_OVERLAY {
    I855_ESC_HDR  Hdr;
    unsigned long BoHandle;      /* In: BO holding YUY2 or planar I420 frame */
    unsigned long Format;        /* In: I855_OVL_FMT_YUY2 or I855_OVL_FMT_I420 */
    unsigned long Flags;         /* In: I855_OVL_FLAG_* */
    unsigned long SrcWidth;      /* In: source video width (pixels, even) */
    unsigned long SrcHeight;     /* In: source video height (pixels, even) */
    unsigned long StrideY;       /* In: Y (or YUY2) stride in bytes (multiple of 64) */
    unsigned long StrideUV;      /* In: U/V stride in bytes for I420 (multiple of 64) */
    unsigned long OffsetY;       /* In: byte offset of Y plane inside BO */
    unsigned long OffsetU;       /* In: byte offset of U plane inside BO (I420) */
    unsigned long OffsetV;       /* In: byte offset of V plane inside BO (I420) */
    unsigned long DstX;          /* In: destination X on Pipe B screen */
    unsigned long DstY;          /* In: destination Y on Pipe B screen */
    unsigned long DstWidth;      /* In: scaled destination width */
    unsigned long DstHeight;     /* In: scaled destination height */
    unsigned long ColorKey;      /* In: 0x00RRGGBB destination colorkey if enabled */
    unsigned long Dovsta;        /* Out: DOVSTA register after flip */
} I855_ESC_OVERLAY;

typedef struct _I855_ESC_DUMP_RING_REQ {
    I855_ESC_HDR  Hdr;
    unsigned long PrbHead;
    unsigned long PrbTail;
    unsigned long InstDone;
    unsigned long Eir;
    unsigned long Esr;
    unsigned long Ipeir;
    unsigned long Ipehr;
    unsigned long StartByteOff;
    unsigned long Dwords[64];
} I855_ESC_DUMP_RING_REQ;

#pragma pack(pop)

#endif /* I855_ESC_H */
