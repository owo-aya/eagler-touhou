#include <windows.h>

#include "platform/app.h"

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int) {
    return platform_run(hinst);
}
