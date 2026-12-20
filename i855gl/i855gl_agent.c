/*
 * i855gl_agent.c — JVMTI Agent (-agentpath:C:\i855gl\i855gl_agent.dll)
 * Preloads our hardware-accelerated Intel 855GM opengl32.dll into java.exe/javaw.exe
 * AND redirects gdi32.dll's SwapBuffers / PixelFormat thunks directly to our opengl32.dll
 * so Windows 10's gdi32.dll never bypasses us to System32\opengl32.dll!
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>

static void patch_jmp5(void* target, void* detour) {
    DWORD oldProt = 0;
    uint8_t* p = (uint8_t*)target;
    int32_t rel;
    if (!target || !detour) return;
    if (VirtualProtect(p, 8, PAGE_EXECUTE_READWRITE, &oldProt)) {
        rel = (int32_t)((uintptr_t)detour - ((uintptr_t)p + 5u));
        p[0] = 0xE9;
        p[1] = (uint8_t)(rel & 0xFF);
        p[2] = (uint8_t)((rel >> 8) & 0xFF);
        p[3] = (uint8_t)((rel >> 16) & 0xFF);
        p[4] = (uint8_t)((rel >> 24) & 0xFF);
        FlushInstructionCache(GetCurrentProcess(), p, 8);
        VirtualProtect(p, 8, oldProt, &oldProt);
    }
}

__declspec(dllexport) int __stdcall Agent_OnLoad(void* vm, char* options, void* reserved) {
    const char* dllPath = (options && options[0]) ? options : "C:\\i855gl\\hw\\opengl32.dll";
    HMODULE hGl, hGdi;
    (void)vm; (void)reserved;

    hGl = LoadLibraryA(dllPath);
    hGdi = GetModuleHandleA("gdi32.dll");
    if (!hGdi) hGdi = LoadLibraryA("gdi32.dll");

    if (hGl && hGdi) {
        patch_jmp5(GetProcAddress(hGdi, "SwapBuffers"),         GetProcAddress(hGl, "wglSwapBuffers"));
        patch_jmp5(GetProcAddress(hGdi, "ChoosePixelFormat"),   GetProcAddress(hGl, "wglChoosePixelFormat"));
        patch_jmp5(GetProcAddress(hGdi, "DescribePixelFormat"), GetProcAddress(hGl, "wglDescribePixelFormat"));
        patch_jmp5(GetProcAddress(hGdi, "SetPixelFormat"),      GetProcAddress(hGl, "wglSetPixelFormat"));
        patch_jmp5(GetProcAddress(hGdi, "GetPixelFormat"),      GetProcAddress(hGl, "wglGetPixelFormat"));
    }
    return 0; /* JNI_OK */
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD r, LPVOID p) {
    (void)h; (void)r; (void)p;
    return TRUE;
}
