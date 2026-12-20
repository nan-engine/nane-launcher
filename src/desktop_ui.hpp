#pragma once

#include <nane/ui_kit.hpp>
#include <deque>
#include <string>
#include <string_view>

namespace nane::desktop {

// Local to the Windows launcher while evaluating the denser workspace.
void theme();
inline float scale() { return ImGui::GetFontSize() / 16.f; }
inline float px(float units) { return units * scale(); }
inline constexpr ImVec4 canvas{.016f, .016f, .016f, 1};
inline constexpr ImVec4 panel{.037f, .037f, .037f, 1};
inline constexpr ImVec4 bar{.044f, .044f, .044f, 1};
inline constexpr ImVec4 strip{.026f, .026f, .026f, 1};
inline constexpr ImVec4 accent{.055f, .114f, .164f, 1};
inline constexpr ImVec4 good{.268f, .55f, .225f, 1};
inline constexpr ImVec4 warning{.83f, .441f, .085f, 1};
inline constexpr ImVec4 bad{.89f, .23f, .16f, 1};
inline constexpr ImVec4 muted{.415f, .44f, .47f, 1};

enum class Icon { none, file, add, folder, search, refresh, pin, box, person, tree, list, grid,
                  options, external, play, download, check, copy, clear, output, down, up, branch };
enum class Face { normal, flat, active, primary };

void icon(Icon kind, ImVec2 center, ImVec4 color = muted);
bool button(const char* label, Icon symbol = Icon::none, float width = 0, Face face = Face::normal,
            bool enabled = true, float height = 0);
bool tool(const char* label, Icon symbol, bool enabled = true);
bool tab(const char* label, bool active, Icon symbol = Icon::none, float height = 28);
void heading(const char* title);
void hint(const char* message);
void text(const char* value, float width = 0, Icon symbol = Icon::none, ImVec4 color = muted);
void status(const char* label, ImVec4 color);
void property(const char* label);
void field(const char* label, const char* value);
void row_text(const char* value);
void next(float pad = 5);
void right(float width);

// Consecutive panes share a one-pixel divider. Only the content panes scroll.
class Pane {
public:
    Pane(const char* id, ImVec2 size, ImVec4 background, float pad_x = 0, float pad_y = 0, bool scroll = false);
    ~Pane();
    Pane(const Pane&) = delete;
    Pane& operator=(const Pane&) = delete;
};

class Output {
    struct Entry {
        std::string stamp, source, message;
        EditorTone tone;
        bool build;
    };
    std::deque<Entry> lines_;
    int filter_ = 0;
    bool follow_ = false;
public:
    bool collapsed = false;
    void add(std::string_view source, std::string_view message, EditorTone tone = EditorTone::neutral,
             bool build = false);
    void draw(float height);
};

} // namespace nane::desktop
