#include "Application/Application.h"
#include <windows.h>
#include <objbase.h>

// C4100 при /W4: аргументы wWinMain не используются (приложение — скрытый
// сервис без командной строки и без управления видимостью окна).
#pragma warning(push)
#pragma warning(disable : 4100)
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PWSTR pCmdLine, int nCmdShow) {
    UNREFERENCED_PARAMETER(hInstance);
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(pCmdLine);
    UNREFERENCED_PARAMETER(nCmdShow);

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
#pragma warning(pop)