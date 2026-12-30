#include <windows.h>

int esp32studio_run(HINSTANCE instance, LPSTR command_line, int show_command);

extern "C" int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR command_line, int show_command) {
    return esp32studio_run(instance, command_line, show_command);
}
