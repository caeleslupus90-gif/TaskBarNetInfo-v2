#include "Application/Application.h"
#include <windows.h>
#include <objbase.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    // Инициализация COM для будущей работы с WinHTTP и сетевыми API
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        return 1;
    }

    Application app;
    int result = app.Run();

    CoUninitialize();
    return result;
}