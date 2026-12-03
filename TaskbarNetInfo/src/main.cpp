#include "Application/Application.h"

#include <windows.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    Application app(hInstance);
    return app.Run();
}
