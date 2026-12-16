#pragma once

#include "../../slate/gtk/palette.h"

namespace appearance {

inline constexpr char css[] = R"css(
window.nanocast { background: transparent; }
.nanocast .surface {
    background: #222223;
    color: #fafafa;
    border: 1px solid #373739;
    border-radius: 9px;
    font-family: "Segoe UI", "Cantarell", sans-serif;
    font-size: 14px;
}
.nanocast .search {
    min-height: 64px;
    padding: 0 16px;
    border-bottom: 1px solid #49494c;
}
.nanocast entry {
    background: transparent;
    color: #fff;
    caret-color: #fff;
    font-size: 18px;
    border: none;
    outline: none;
    box-shadow: none;
    padding: 0;
}
.nanocast entry placeholder { color: #bcbcc6; opacity: 1; }
.nanocast .logo {
    background: #1e1e20;
    border-radius: 4px;
    min-width: 20px;
    min-height: 20px;
}
.nanocast .section { margin: 12px 15px 5px; font-size: 12px; }
.nanocast list { background: transparent; color: #bcbcc5; margin: 0 7px; }
.nanocast row {
    min-height: 38px;
    border-radius: 8px;
    padding: 0 8px 0 0;
    color: #fff;
    font-size: 15px;
    font-weight: bold;
    outline: none;
}
.nanocast row:hover { background: #343436; }
.nanocast row:selected { background: #4b4b50; }
.nanocast .detail { font-weight: normal; font-size: 14px; }
.nanocast .section, .nanocast .detail, .nanocast .hint { color: #bcbcc6; }
.nanocast .footer {
    margin-top: 8px;
    padding: 0 15px;
    min-height: 40px;
    border-top: 1px solid #49494c;
    font-size: 12px;
}
.nanocast .action { font-weight: bold; font-size: 13px; }
.nanocast .key {
    color: #f6f6f8;
    font-size: 11px;
    background: #404044;
    border: 1px solid #606064;
    border-radius: 5px;
    padding: 2px 5px;
}
)css";

inline GtkWidget* caption(GtkBox* box, const char* text, const char* style) {
    auto* label = gtk_label_new(text);
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(label, style);
    gtk_box_append(box, label);
    return label;
}

inline GtkWidget* configure(slate::gtk::Palette& palette) {
    auto* window = palette.window();
    gtk_window_set_decorated(window, false);
    gtk_window_set_default_size(window, 750, 544);
    gtk_widget_add_css_class(GTK_WIDGET(window), "nanocast");
    auto* provider = gtk_css_provider_new();
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css);
#else
    gtk_css_provider_load_from_data(provider, css, -1);
#endif
    gtk_style_context_add_provider_for_display(gtk_widget_get_display(GTK_WIDGET(window)),
        GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    auto* content = palette.content();
    auto* surface = GTK_WIDGET(content);
    gtk_widget_add_css_class(surface, "surface");
    gtk_box_set_spacing(content, 0);
    gtk_widget_set_margin_top(surface, 0);
    gtk_widget_set_margin_bottom(surface, 0);
    gtk_widget_set_margin_start(surface, 0);
    gtk_widget_set_margin_end(surface, 0);

    auto* search = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_add_css_class(search, "search");
    gtk_box_prepend(content, search);
    auto* logo = gtk_drawing_area_new();
    gtk_widget_add_css_class(logo, "logo");
    gtk_widget_set_valign(logo, GTK_ALIGN_CENTER);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(logo),
        [](GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer) {
            cairo_translate(cr, w / 2., h / 2.);
            cairo_rotate(cr, G_PI_4);
            cairo_set_source_rgb(cr, .93, .93, .94);
            cairo_set_line_width(cr, 3);
            cairo_rectangle(cr, -3.4, -3.4, 6.8, 6.8);
            cairo_stroke(cr);
        }, nullptr, nullptr);
    gtk_box_append(GTK_BOX(search), logo);
    auto* entry = GTK_WIDGET(palette.entry());
    g_object_ref(entry);
    gtk_box_remove(content, entry);
    gtk_box_append(GTK_BOX(search), entry);
    g_object_unref(entry);
    gtk_widget_set_hexpand(entry, true);
    auto* section = gtk_label_new("Applications");
    gtk_widget_add_css_class(section, "section");
    gtk_label_set_xalign(GTK_LABEL(section), 0);
    gtk_box_insert_child_after(content, section, search);

    auto* handle = gtk_window_handle_new();
    gtk_box_append(content, handle);
    auto* footer = GTK_BOX(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8));
    gtk_window_handle_set_child(GTK_WINDOW_HANDLE(handle), GTK_WIDGET(footer));
    gtk_widget_add_css_class(GTK_WIDGET(footer), "footer");
    caption(footer, "↑", "key");
    caption(footer, "↓", "key");
    auto* hint = caption(footer, "Navigate", "hint");
    gtk_widget_set_hexpand(hint, true);
    gtk_label_set_xalign(GTK_LABEL(hint), 0);
    auto* open = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(footer, open);
    caption(GTK_BOX(open), "Open Application", "action");
    caption(GTK_BOX(open), "↵", "key");
    caption(footer, "Close", "hint");
    caption(footer, "Esc", "key");
    return open;
}

}  // namespace appearance
