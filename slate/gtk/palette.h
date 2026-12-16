#pragma once

#include <gtk/gtk.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace slate::gtk {

struct Row {
    std::string label;
    GIcon* icon = nullptr; // Borrowed for the duration of set_rows.
    std::string detail{};
};

class Palette {
public:
    std::function<void(std::string)> on_search;
    std::function<void(std::size_t)> on_activate;
    std::function<void()> on_dismiss;

    explicit Palette(GtkApplication* app = nullptr, const char* search_icon = "system-search-symbolic") {
        gtk_window_set_application(window_, app);
        gtk_window_set_title(window_, "Search");
        gtk_window_set_default_size(window_, 520, 380);

        auto* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_start(box, 12);
        gtk_widget_set_margin_end(box, 12);
        gtk_widget_set_margin_top(box, 12);
        gtk_widget_set_margin_bottom(box, 12);
        gtk_window_set_child(window_, box);

        gtk_entry_set_placeholder_text(entry_, "Search applications");
        if (search_icon) gtk_entry_set_icon_from_icon_name(entry_, GTK_ENTRY_ICON_PRIMARY, search_icon);
        gtk_box_append(GTK_BOX(box), GTK_WIDGET(entry_));
        auto* scroll = gtk_scrolled_window_new();
        gtk_widget_set_vexpand(scroll, true);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_box_append(GTK_BOX(box), scroll);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(list_));
        gtk_list_box_set_placeholder(list_, gtk_label_new("No results"));
        gtk_list_box_set_selection_mode(list_, GTK_SELECTION_BROWSE);
        gtk_list_box_set_activate_on_single_click(list_, true);

        auto* keys = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
        gtk_widget_add_controller(GTK_WIDGET(window_), keys);
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](
            GtkEventControllerKey*, guint key, guint, GdkModifierType, Palette* self) -> gboolean {
            switch (key) {
            case GDK_KEY_Escape: self->dismiss(); return TRUE;
            case GDK_KEY_Up: self->move(-1); return TRUE;
            case GDK_KEY_Down: self->move(1); return TRUE;
            default: return FALSE;
            }
        }), this);
        g_signal_connect(entry_, "changed", G_CALLBACK(+[](GtkEditable* edit, Palette* self) {
            if (self->on_search && !self->resetting_)
                self->on_search(gtk_editable_get_text(edit));
        }), this);
        g_signal_connect(entry_, "activate", G_CALLBACK(+[](GtkEntry*, Palette* self) {
            self->activate(gtk_list_box_get_selected_row(self->list_));
        }), this);
        g_signal_connect(list_, "row-activated", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, Palette* self) {
            self->activate(row);
        }), this);
        g_signal_connect(window_, "close-request", G_CALLBACK(+[](GtkWindow*, Palette* self) -> gboolean {
            self->dismiss();
            return TRUE;
        }), this);
    }

    Palette(const Palette&) = delete;
    Palette& operator=(const Palette&) = delete;
    ~Palette() { gtk_window_destroy(window_); }

    GtkWindow* window() const { return window_; }
    GtkEntry* entry() const { return entry_; }
    GtkBox* content() const { return GTK_BOX(gtk_window_get_child(window_)); }

    void present() {
        resetting_ = true;
        gtk_editable_set_text(GTK_EDITABLE(entry_), "");
        resetting_ = false;
        gtk_window_present(window_);
        gtk_widget_grab_focus(GTK_WIDGET(entry_));
        if (on_search) on_search("");
        else select_first();
    }

    void dismiss() {
        if (!gtk_widget_get_visible(GTK_WIDGET(window_))) return;
        gtk_widget_set_visible(GTK_WIDGET(window_), false);
        if (on_dismiss) on_dismiss();
    }

    void set_rows(const std::vector<Row>& rows, int icon_size = 28) {
        while (auto* row = gtk_list_box_get_row_at_index(list_, 0))
            gtk_list_box_remove(list_, GTK_WIDGET(row));

        for (const auto& item : rows) {
            auto* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            auto* icon = item.icon ? gtk_image_new_from_gicon(item.icon)
                                   : gtk_image_new_from_icon_name("application-x-executable");
            gtk_image_set_pixel_size(GTK_IMAGE(icon), icon_size);
            gtk_widget_set_margin_start(icon, 8);
            gtk_widget_set_margin_top(icon, 6);
            gtk_widget_set_margin_bottom(icon, 6);
            gtk_box_append(GTK_BOX(box), icon);
            auto* label = gtk_label_new(item.label.c_str());
            gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
            gtk_box_append(GTK_BOX(box), label);
            if (!item.detail.empty()) {
                gtk_widget_set_hexpand(label, true);
                gtk_label_set_xalign(GTK_LABEL(label), 0);
                auto* detail = gtk_label_new(item.detail.c_str());
                gtk_widget_add_css_class(detail, "detail");
                gtk_box_append(GTK_BOX(box), detail);
            }
            gtk_list_box_append(list_, box);
        }
        select_first();
    }

private:
    GtkWindow* window_ = GTK_WINDOW(gtk_window_new());
    GtkEntry* entry_ = GTK_ENTRY(gtk_entry_new());
    GtkListBox* list_ = GTK_LIST_BOX(gtk_list_box_new());
    bool resetting_ = false;

    void select_first() {
        if (auto* first = gtk_list_box_get_row_at_index(list_, 0))
            gtk_list_box_select_row(list_, first);
        gtk_adjustment_set_value(gtk_list_box_get_adjustment(list_), 0);
    }

    void move(int delta) {
        auto* current = gtk_list_box_get_selected_row(list_);
        int index = current ? gtk_list_box_row_get_index(current) + delta : 0;
        if (index < 0) return;
        if (auto* row = gtk_list_box_get_row_at_index(list_, index)) {
            gtk_list_box_select_row(list_, row);
            // Let GTK reveal the row, then keep typing at the existing cursor.
            gtk_widget_grab_focus(GTK_WIDGET(row));
            gtk_entry_grab_focus_without_selecting(entry_);
        }
    }

    void activate(GtkListBoxRow* row) {
        if (!row || !gtk_widget_get_visible(GTK_WIDGET(window_))) return;
        auto index = static_cast<std::size_t>(gtk_list_box_row_get_index(row));
        gtk_widget_set_visible(GTK_WIDGET(window_), false);
        if (on_activate) on_activate(index);
    }
};

} // namespace slate::gtk
