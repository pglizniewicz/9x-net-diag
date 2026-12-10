/*
 * Import gate self-test: ole32 is not on the allow-list, so a program
 * that imports CoInitialize must make tools/check_imports.py fail.
 */
#include <windows.h>
#include <objbase.h>

int WINAPI WinMain(HINSTANCE h, HINSTANCE p, LPSTR c, int n)
{
    (void)h; (void)p; (void)c; (void)n;
    return (int)CoInitialize(NULL);
}
