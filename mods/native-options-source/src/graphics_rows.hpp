// State shared by the game's Graphics page and the present-thread settings recorder.
#pragma once
#include "mkw_plugin.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace native_options {
struct GraphicsRow {
    int tab;
    unsigned kind, flags;
    std::string id, label, display, note, description, value;
    std::vector<std::string> choices, names;
    int current;
    double number, low, high, step, auto_start;

    std::array<std::string,3> cells{};
    std::array<bool,3> enabled{};

    std::optional<std::string> change(int direction) const {
        if (flags & MKW_SETF_DISABLED) return {};
        if (kind == MKW_SET_BUTTON) return direction == 0 ? std::optional<std::string>("press") : std::nullopt;
        if (kind == MKW_SET_TOGGLE) return value == "1" ? "0" : "1";
        int sign = direction < 0 ? -1 : 1;
        if (kind == MKW_SET_CHOICE && !choices.empty())
            return choices[!direction ? (current+1) % choices.size() : std::clamp(current + sign, 0, static_cast<int>(choices.size()) - 1)];
        if (kind != MKW_SET_SLIDER || step <= 0 || low > high) return {};
        if ((flags & MKW_SETF_AUTO) && number <= low && sign < 0) return "";
        double next = (number < low && (flags & MKW_SETF_AUTO)) ? auto_start : number + sign * step;
        if (!direction && next > high) {
            if (flags & MKW_SETF_AUTO) return "";
            next = low;
        }
        char buffer[48];
        std::snprintf(buffer, sizeof buffer, "%.12g", std::clamp(next, low, high));
        return buffer;
    }
};

class GraphicsRows {
    struct Capture { int tab; std::vector<GraphicsRow> rows; };
    struct Edit { int tab; std::string id, value; };
    mutable std::mutex mutex_;
    std::vector<GraphicsRow> rows_;
    std::optional<Edit> pending_;
    static std::string str(const char *s) { return s ? s : ""; }
    static void record(const MkwSettingRow *r, void *arg) {
        auto &c = *static_cast<Capture *>(arg);
        GraphicsRow row{c.tab,r->kind,r->flags,str(r->id),str(r->label),str(r->value_text),str(r->note),
                        str(r->desc),str(r->value),{},{},r->current,r->num,r->lo,r->hi,r->step,r->auto_start};
        for (int i = 0; i < r->n_choices; ++i) {
            row.choices.push_back(str(r->choice_values[i]));
            row.names.push_back(r->choice_names ? str(r->choice_names[i]) : row.choices.back());
        }
        for(int i=0;i<3;++i) {
            row.cells[i]=str(r->cells[i]);
            row.enabled[i]=r->cell_enabled[i]!=0;
        }
        c.rows.push_back(std::move(row));
    }
public:
    std::vector<GraphicsRow> snapshot() const {
        std::lock_guard guard(mutex_);
        return rows_;
    }
    bool edit(int tab, const std::string &id, int direction) {
        std::lock_guard guard(mutex_);
        if (pending_ || id.empty()) return false;
        for (auto &row : rows_) if (row.tab == tab && row.id == id) {
            auto value = row.change(direction);
            if (!value) return false;
            pending_ = Edit{tab,id,*value};
            return true;
        }
        return false;
    }
    // Called only by the present callback. The guest UI uses a copied snapshot.
    bool refresh(const MkwPluginApi &api,int category=0) {
        std::optional<Edit> edit;
        {
            std::lock_guard guard(mutex_);
            edit.swap(pending_);
        }
        bool applied = !edit || api.settings_set(edit->tab,edit->id.c_str(),edit->value.c_str()) == 0;
        Capture capture{};
        for (int tab=category ? category+1 : 0; tab <= (category ? category+1 : 1); ++tab) {
            capture.tab = tab;
            if (api.settings_rows(tab,record,&capture) != 0) return false;
        }
        std::lock_guard guard(mutex_);
        rows_.swap(capture.rows);
        return applied;
    }
};
}
