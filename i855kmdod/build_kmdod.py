#!/usr/bin/env python3
"""
Builds, verifies 1507 x86 kernel imports, and test-signs i855kmdod.sys (+ optional .cat).
"""
import shutil
import struct
import subprocess
from pathlib import Path
import pefile

ROOT = Path(__file__).resolve().parent
import os
WDK_INC = Path(os.environ.get("WDK_INC", r"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"))
SDK_INC = Path(os.environ.get("SDK_INC", r"C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0"))
SDK_BIN = Path(os.environ.get("SDK_BIN", r"C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64"))
MSVC_BIN = Path(os.environ.get("MSVC_BIN", r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x86"))
MSVC_INC = Path(os.environ.get("MSVC_INC", r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207\include"))
LIB_DIR = ROOT / "build" / "lib_x86"
SYS1507 = Path(os.environ["SYS1507"]) if os.environ.get("SYS1507") else None
OUT_DIR = ROOT / "build"

LIB_DIR.mkdir(parents=True, exist_ok=True)
OUT_DIR.mkdir(parents=True, exist_ok=True)


def make_import_lib(dll_name: str, exports: list[str], out_lib: Path) -> None:
    """Build x86 import lib with lib.exe /def: and flip NameType to UNDECORATE (3) for stdcall/fastcall."""
    def_path = out_lib.with_suffix(".def")
    lines = [f"LIBRARY {dll_name}", "EXPORTS"] + [f"  {sym}" for sym in exports]
    def_path.write_text("\n".join(lines) + "\n", encoding="ascii")
    subprocess.run(
        [str(MSVC_BIN / "lib.exe"), "/nologo", "/machine:x86", f"/def:{def_path}", f"/out:{out_lib}"],
        check=True,
    )
    data = bytearray(out_lib.read_bytes())
    pos = 8
    while pos + 60 <= len(data):
        hdr = data[pos : pos + 60]
        size = int(hdr[48:58].decode("ascii").strip())
        mstart = pos + 60
        if size >= 20 and data[mstart : mstart + 4] == b"\x00\x00\xff\xff":
            sym_end = data.find(b"\x00", mstart + 20, mstart + size)
            sym = data[mstart + 20 : sym_end].decode("ascii", errors="ignore")
            if "@" in sym:
                flags = struct.unpack_from("<H", data, mstart + 18)[0]
                flags = (flags & ~0x1C) | (3 << 2)  # IMPORT_OBJECT_NAME_UNDECORATE
                struct.pack_into("<H", data, mstart + 18, flags)
        pos = mstart + size + (size & 1)
    out_lib.write_bytes(bytes(data))


def ensure_test_cert(cert_dir: Path) -> tuple[Path, Path]:
    """Create a self-signed SHA-256 test code-signing cert (PFX + CER) if not already created."""
    pfx = cert_dir / "i855kmdod_test.pfx"
    cer = cert_dir / "i855kmdod_test.cer"
    if pfx.exists() and cer.exists():
        return pfx, cer

    ps = rf"""
$c = New-SelfSignedCertificate -Type CodeSigningCert -Subject "CN=SL10-117 i855kmdod Test" -CertStoreLocation Cert:\CurrentUser\My -KeyUsage DigitalSignature -KeyExportPolicy Exportable -NotBefore (Get-Date).AddYears(-10) -NotAfter (Get-Date).AddYears(10)
$pwd = ConvertTo-SecureString -String "i855test" -Force -AsPlainText
Export-PfxCertificate -Cert $c -FilePath "{pfx}" -Password $pwd | Out-Null
Export-Certificate -Cert $c -FilePath "{cer}" | Out-Null
"""
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], check=True)
    return pfx, cer


def main() -> None:
    nt_exports = [
        "MmMapIoSpace@16",
        "MmUnmapIoSpace@8",
        "MmAllocateContiguousMemorySpecifyCache@32",
        "MmFreeContiguousMemorySpecifyCache@12",
        "MmAllocatePagesForMdlEx@36",
        "MmFreePagesFromMdl@4",
        "MmMapLockedPagesSpecifyCache@24",
        "MmUnmapLockedPages@8",
        "IoFreeMdl@4",
        "PsGetCurrentProcessId@0",
        "MmGetPhysicalAddress@4",
        "READ_REGISTER_ULONG@4",
        "WRITE_REGISTER_ULONG@8",
        "RtlInitUnicodeString@8",
        "ExAllocatePoolWithTag@12",
        "ExFreePoolWithTag@8",
        "KeDelayExecutionThread@12",
        "KeInitializeEvent@12",
        "KeWaitForSingleObject@20",
        "KeInitializeSpinLock@4",
        "IoGetDeviceObjectPointer@16",
        "IoBuildDeviceIoControlRequest@36",
        "@IofCallDriver@8",
        "@ObfDereferenceObject@4",
        "ZwLoadDriver@4",
        "DbgPrintEx",
        "memcpy",
        "memset",
        "memcmp",
    ]
    hal_exports = [
        "KeStallExecutionProcessor@4",
        "@KfAcquireSpinLock@4",
        "@KfReleaseSpinLock@8",
        "@ExAcquireFastMutex@4",
        "@ExReleaseFastMutex@4",
        "KeGetCurrentIrql@0",
    ]

    nt_lib = LIB_DIR / "ntoskrnl.lib"
    hal_lib = LIB_DIR / "hal.lib"
    make_import_lib("ntoskrnl.exe", nt_exports, nt_lib)
    make_import_lib("HAL.dll", hal_exports, hal_lib)

    obj = OUT_DIR / "i855kmdod.obj"
    sys_out = OUT_DIR / "i855kmdod.sys"

    cl_cmd = [
        str(MSVC_BIN / "cl.exe"),
        "/nologo", "/c", "/kernel", "/Gz", "/GS-", "/O2", "/W4", "/WX-",
        "/D_X86_=1", "/Di386=1", "/DSTD_CALL",
        "/DNTDDI_VERSION=0x0A000000", "/D_WIN32_WINNT=0x0A00",
        f"/I{WDK_INC / 'km'}",
        f"/I{WDK_INC / 'km' / 'crt'}",
        f"/I{WDK_INC / 'shared'}",
        f"/I{SDK_INC / 'shared'}",
        f"/I{SDK_INC / 'ucrt'}",
        f"/I{MSVC_INC}",
        f"/Fo{obj}",
        str(ROOT / "i855kmdod.c"),
    ]
    subprocess.run(cl_cmd, check=True)

    link_cmd = [
        str(MSVC_BIN / "link.exe"),
        "/nologo", "/driver", "/subsystem:native,6.01", "/machine:x86",
        "/entry:DriverEntry@8", "/nodefaultlib", "/integritycheck",
        f"/out:{sys_out}",
        str(obj),
        str(nt_lib),
        str(hal_lib),
    ]
    subprocess.run(link_cmd, check=True)

    # Optional: verify 100% of PE imports against target ntoskrnl.exe & hal.dll if SYS1507 env var is set
    if SYS1507 and (SYS1507 / "ntoskrnl.exe").exists() and (SYS1507 / "hal.dll").exists():
        pe = pefile.PE(str(sys_out))
        exp_map = {}
        for dll in ("ntoskrnl.exe", "hal.dll"):
            dpe = pefile.PE(str(SYS1507 / dll))
            exp_map[dll.lower()] = {e.name.decode() for e in dpe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}
        for entry in pe.DIRECTORY_ENTRY_IMPORT:
            dn = entry.dll.decode().lower()
            imps = [imp.name.decode() for imp in entry.imports]
            print(f"Imports from {entry.dll.decode()} ({len(imps)}): {imps}")
            for name in imps:
                assert name in exp_map[dn], f"MISSING 1507 export: {dn}!{name}"
        print(f"[PASS] Verified 100% of imports against target x86 binaries ({sys_out.stat().st_size} B)!")

    # Copy INF next to .sys
    shutil.copy2(ROOT / "i855kmdod.inf", OUT_DIR / "i855kmdod.inf")

    # Test-sign i855kmdod.sys (using SHA1+SHA256 or SHA256; 1507 natively supports SHA256!)
    pfx, cer = ensure_test_cert(OUT_DIR)
    signtool = SDK_BIN / "signtool.exe"
    subprocess.run(
        [
            str(signtool), "sign", "/v", "/fd", "SHA256",
            "/f", str(pfx), "/p", "i855test",
            str(sys_out),
        ],
        check=True,
    )
    print(f"[PASS] Signed {sys_out} with test certificate {cer.name}!")

    # Generate and sign i855kmdod.cat using makecat.exe + signtool.exe
    makecat = SDK_BIN / "makecat.exe"
    cat_path = OUT_DIR / "i855kmdod.cat"
    cdf_path = OUT_DIR / "i855kmdod.cdf"
    if makecat.exists():
        cdf_content = (
            "[CatalogHeader]\n"
            f"Name={cat_path.name}\n"
            "PublicVersion=0x0000001\n"
            "CatalogVersion=2\n"
            "HashAlgorithms=SHA256\n"
            "CATATTR1=0x10010001:OSAttr:2:10.0,2:6.3,2:6.2\n"
            "CATATTR2=0x00010001:HWID1:pci\\ven_8086&dev_3582&cc_0300\n"
            "\n"
            "[CatalogFiles]\n"
            "<hash>i855kmdod.inf=i855kmdod.inf\n"
            "<hash>i855kmdod.infATTR1=0x11010001:File:i855kmdod.inf\n"
            "<hash>i855kmdod.sys=i855kmdod.sys\n"
            "<hash>i855kmdod.sysATTR1=0x11010001:File:i855kmdod.sys\n"
        )
        cdf_path.write_text(cdf_content, encoding="ascii")
        subprocess.run([str(makecat), "-v", str(cdf_path)], cwd=str(OUT_DIR), check=True)
        cdf_path.unlink(missing_ok=True)
        subprocess.run(
            [
                str(signtool), "sign", "/v", "/fd", "SHA256",
                "/f", str(pfx), "/p", "i855test",
                str(cat_path),
            ],
            check=True,
        )
        print(f"[PASS] Built and signed catalog {cat_path}!")
    else:
        print("[INFO] makecat.exe not installed; removing CatalogFile line from staged build INF.")
        inf_txt = (OUT_DIR / "i855kmdod.inf").read_text(encoding="utf-8")
        inf_txt = "\n".join(line for line in inf_txt.splitlines() if not line.strip().startswith("CatalogFile")) + "\n"
        (OUT_DIR / "i855kmdod.inf").write_text(inf_txt, encoding="utf-8")


if __name__ == "__main__":
    main()

