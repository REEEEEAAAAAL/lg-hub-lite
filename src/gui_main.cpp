#include "gui_backend.hpp"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR command, int) {
    auto backend = lgh::gui::make_live_backend();
    const bool startup = std::wstring_view(command) == lgh::gui::startup_argument;
    return lgh::gui::run_editor(instance, *backend, startup);
}
