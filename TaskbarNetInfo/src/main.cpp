#include "Application/Application.h"

int WINAPI wWinMain(
    HINSTANCE hInstance,
    HINSTANCE,
    PWSTR,
    int)
{
    Application application;
    return application.Run(hInstance);
}