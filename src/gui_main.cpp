#include "gui_backend.hpp"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    auto backend = lgh::gui::make_live_backend();
    return lgh::gui::run_editor(instance, *backend);
}
