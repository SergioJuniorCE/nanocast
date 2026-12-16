#undef NDEBUG
#include <cassert>
#include <filesystem>
#include <fstream>
#include "../src/linux/apps.h"

int main() {
    namespace fs = std::filesystem;
    auto* temp = g_dir_make_tmp("nanocast-test-XXXXXX", nullptr);
    assert(temp);
    fs::path root(temp);
    g_setenv("XDG_DATA_HOME", temp, true);
    g_setenv("XDG_DATA_DIRS", temp, true);
    g_free(temp);
    auto dir = root / "applications";
    fs::create_directory(dir);
    auto add = [&](const char* file, const char* fields) {
        std::ofstream(dir / file) << "[Desktop Entry]\nType=Application\nExec=/bin/true\n" << fields << "\n";
    };
    add("a.desktop", "Name=Café Code");
    add("b.desktop", "Name=Code");
    add("c.desktop", "Name=Hidden\nNoDisplay=true");
    add("d.desktop", "Name=VisualStudioCode");

    auto catalog = apps::discover();
    auto all = apps::search(catalog, "");
    assert(all.size() == 3 && std::string(all.front()->label()) == "Café Code");
    auto code = apps::search(catalog, "code");
    assert(code.size() == 3 && std::string(code.front()->label()) == "Code");
    assert(apps::search(catalog, "CAFE").size() == 1);
    assert(apps::search(catalog, "vsc").size() == 1);
    assert(apps::search(catalog, "hidden").empty());
    fs::remove_all(root);
}
