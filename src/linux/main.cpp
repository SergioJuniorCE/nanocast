#include "apps.h"
#include "appearance.h"

namespace {

struct Launcher {
    apps::Catalog catalog = apps::discover();
    std::vector<const apps::App*> results;
    slate::gtk::Palette palette;
    int status = 0;

    explicit Launcher(GtkApplication* app) : palette(app, nullptr) {
        gtk_window_set_title(palette.window(), "NanoCast");
        auto* open = appearance::configure(palette);
        palette.on_search = [this, open](const std::string& input) {
            results = apps::search(catalog, input.c_str());
            std::vector<slate::gtk::Row> rows;
            rows.reserve(results.size());
            for (auto* result : results)
                rows.push_back({result->label(), g_app_info_get_icon(result->info.get()), "Application"});
            palette.set_rows(rows, 20);
            gtk_widget_set_visible(open, !rows.empty());
        };
        palette.on_dismiss = [app] { g_application_quit(G_APPLICATION(app)); };
        palette.on_activate = [this, app](size_t index) {
            if (index >= results.size()) return;
            auto* selected = results[index];
            auto* context = gdk_display_get_app_launch_context(gdk_display_get_default());
            GError* error = nullptr;
            if (!g_app_info_launch(selected->info.get(), nullptr, G_APP_LAUNCH_CONTEXT(context), &error)) {
                g_printerr("NanoCast could not open %s: %s\n", selected->label(), error->message);
                g_error_free(error);
                status = 1;
            }
            g_object_unref(context);
            g_application_quit(G_APPLICATION(app));
        };
    }
};

void activate(GtkApplication* app, gpointer data) {
    auto& launcher = *static_cast<std::unique_ptr<Launcher>*>(data);
    if (!launcher) launcher = std::make_unique<Launcher>(app);
    launcher->palette.present();
}

}  // namespace

int main(int argc, char** argv) {
    auto* app = gtk_application_new("io.github.SergioJuniorCE.NanoCast", GApplicationFlags{});
    std::unique_ptr<Launcher> launcher;
    g_signal_connect(app, "activate", G_CALLBACK(activate), &launcher);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    if (launcher && launcher->status) status = launcher->status;
    launcher.reset();
    g_object_unref(app);
    return status;
}
