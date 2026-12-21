#include "desktop_ui.hpp"
#include "project_system.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace nane::desktop {

void theme() {
    auto& s = ImGui::GetStyle();
    s.WindowPadding = {10, 8};
    s.FramePadding = {7, 3};
    s.ItemSpacing = {6, 5};
    s.ItemInnerSpacing = {5, 4};
    s.CellPadding = {7, 4};
    s.WindowRounding = s.ChildRounding = s.FrameRounding = s.TabRounding = s.PopupRounding = 0;
    s.GrabRounding = s.ScrollbarRounding = 1;
    s.FrameBorderSize = 1;
    s.WindowBorderSize = s.ChildBorderSize = 0;
    s.PopupBorderSize = 1;
    s.ScrollbarSize = 12;
    s.DisabledAlpha = .45f;
    auto* c = s.Colors;
    c[ImGuiCol_Text] = {.75f, .77f, .8f, 1};
    c[ImGuiCol_TextDisabled] = muted;
    c[ImGuiCol_WindowBg] = panel;
    c[ImGuiCol_ChildBg] = canvas;
    c[ImGuiCol_MenuBarBg] = c[ImGuiCol_PopupBg] = c[ImGuiCol_TitleBgActive] = bar;
    c[ImGuiCol_Border] = c[ImGuiCol_Separator] = c[ImGuiCol_TableBorderStrong] =
        c[ImGuiCol_TableBorderLight] = {.012f, .012f, .012f, 1};
    c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    c[ImGuiCol_TitleBg] = c[ImGuiCol_ScrollbarBg] = c[ImGuiCol_TableHeaderBg] = strip;
    c[ImGuiCol_FrameBg] = canvas;
    c[ImGuiCol_FrameBgHovered] = {.06f, .068f, .075f, 1};
    c[ImGuiCol_FrameBgActive] = {.04f, .054f, .062f, 1};
    c[ImGuiCol_Button] = c[ImGuiCol_Tab] = {.069f, .069f, .069f, 1};
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = c[ImGuiCol_TabHovered] =
        {.092f, .117f, .135f, 1};
    c[ImGuiCol_Header] = c[ImGuiCol_ButtonActive] = c[ImGuiCol_TabSelected] = accent;
    c[ImGuiCol_HeaderActive] = c[ImGuiCol_TextSelectedBg] = {.08f, .17f, .24f, 1};
    c[ImGuiCol_ScrollbarGrab] = {.12f, .12f, .12f, 1};
    c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = {.2f, .2f, .2f, 1};
    c[ImGuiCol_CheckMark] = c[ImGuiCol_NavCursor] = c[ImGuiCol_TabSelectedOverline] =
        {.34f, .62f, .82f, 1};
    c[ImGuiCol_TableRowBg] = canvas;
    c[ImGuiCol_TableRowBgAlt] = {.021f, .021f, .021f, 1};
}

Pane::Pane(const char* id, ImVec2 size, ImVec4 background, float pad_x, float pad_y, bool scroll) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(pad_x), px(pad_y)});
    ImGui::BeginChild(id, size, ImGuiChildFlags_AlwaysUseWindowPadding,
        scroll ? ImGuiWindowFlags_None : ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
        pad_x || pad_y ? ImVec2{px(6), px(5)} : ImVec2{1, 1});
}

Pane::~Pane() {
    ImGui::PopStyleVar();
    ImGui::EndChild();
}

void icon(Icon kind, ImVec2 p, ImVec4 color) {
    if (kind == Icon::none) return;
    auto& d = *ImGui::GetWindowDrawList();
    const auto c = ImGui::GetColorU32(color);
    const auto pt = [p](float x, float y) { return ImVec2{std::floor(p.x) + px(x), std::floor(p.y) + px(y)}; };
    const auto line = [&](float x, float y, float a, float b) {
        d.AddLine(pt(x,y), pt(a,b), c, px(1.3f));
    };
    const auto rect = [&](float x, float y, float a, float b) { d.AddRect(pt(x,y), pt(a,b), c); };
    const auto fill = [&](float x, float y, float a, float b) { d.AddRectFilled(pt(x,y), pt(a,b), c); };
    switch (kind) {
    case Icon::box:
        d.AddQuadFilled(pt(-7,-4), pt(0,-7), pt(7,-4), pt(0,-1), c);
        d.AddQuadFilled(pt(-7,-3), pt(-.5f,0), pt(-.5f,7), pt(-7,3), ImGui::GetColorU32(c, .82f));
        d.AddQuadFilled(pt(.5f,0), pt(7,-3), pt(7,3), pt(.5f,7), ImGui::GetColorU32(c, .53f));
        break;
    case Icon::file: rect(-5,-7,5,7); line(-2,-2,2,-2); line(-2,1,2,1); line(-2,4,1,4); break;
    case Icon::folder: fill(-7,-3,6,5); fill(-7,-5,-1,-3);
        d.AddQuadFilled(pt(-5,-1), pt(8,-1), pt(6,5), pt(-7,5), ImGui::GetColorU32(ImGuiCol_Text)); break;
    case Icon::add: line(-6,0,6,0); line(0,-6,0,6); break;
    case Icon::search: d.AddCircle(pt(-2,-2),px(4.6f),c,20,px(1.3f)); line(1,1,6,6); break;
    case Icon::refresh: d.PathArcTo(p,px(5.5f),.18f,5.42f,24); d.PathStroke(c,0,px(1.3f));
        line(4,-7,4,-3); line(0,-3,4,-3); break;
    case Icon::pin: line(-2,-6,4,-6); line(-2,-6,-3,1); line(3,-6,3,1);
        line(-4,2,4,2); line(0,2,0,6); break;
    case Icon::person: d.AddCircleFilled(pt(0,-3),px(3),c); d.AddTriangleFilled(pt(-7,6),pt(0,-1),pt(7,6),c); break;
    case Icon::tree: d.AddTriangleFilled(pt(-5,1),pt(0,-7),pt(5,1),c);
        d.AddTriangleFilled(pt(-7,5),pt(0,-4),pt(7,5),c); fill(-1,4,1,8); break;
    case Icon::list: for (float y : {-5.f,0.f,5.f}) { line(-6,y,-5,y); line(-2,y,6,y); } break;
    case Icon::grid: for (float x : {-6.f,1.f}) for (float y : {-6.f,1.f}) rect(x,y,x+5,y+5); break;
    case Icon::options: for (float y : {-5.f,0.f,5.f}) {
        line(-6,y,6,y); const auto x = y == 0 ? -2.f : 2.f; fill(x-1,y-2,x+2,y+2);
    } break;
    case Icon::external: line(-5,-4,-5,5); line(-5,5,5,5); line(5,5,5,1); line(-5,-4,-1,-4);
        line(0,0,6,-6); line(6,-6,6,-2); line(6,-6,2,-6); break;
    case Icon::play: d.AddTriangleFilled(pt(-4,-6),pt(6,0),pt(-4,6),c); break;
    case Icon::download: line(0,-6,0,2); line(-4,-1,0,3); line(4,-1,0,3);
        line(-6,3,-6,6); line(-6,6,6,6); line(6,6,6,3); break;
    case Icon::check: line(-5,0,-2,4); line(-2,4,6,-5); break;
    case Icon::copy: rect(-3,-6,5,3); line(-6,-3,-6,6); line(-6,6,2,6); break;
    case Icon::clear: rect(-4,-3,4,6); line(-6,-5,6,-5); line(-2,-7,2,-7); line(0,-1,0,4); break;
    case Icon::output: rect(-7,-5,7,6); line(-4,-2,-2,0); line(-2,0,-4,2); line(0,2,3,2); break;
    case Icon::down: d.AddTriangleFilled(pt(-4,-2),pt(4,-2),pt(0,3),c); break;
    case Icon::up: d.AddTriangleFilled(pt(-4,2),pt(4,2),pt(0,-3),c); break;
    case Icon::branch: line(-3,-5,-3,6); line(-3,2,4,-4); d.AddCircleFilled(pt(4,-4),px(2),c);
        d.AddCircleFilled(pt(-3,-5),px(2),c); break;
    default: break;
    }
}

void hint(const char* message) {
    if (message && *message && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", message);
}

void next(float pad) { ImGui::SameLine(0, px(pad)); }
void right(float width) { ImGui::SameLine(ImGui::GetWindowWidth() - width); }

bool button(const char* label, Icon symbol, float width, Face face, bool enabled, float height) {
    const auto size = ImGui::CalcTextSize(label, nullptr, true);
    const float offset = symbol == Icon::none ? 0 : px(size.x ? 21.f : 14.f);
    if (width == 0) width = size.x + offset + px(18);
    if (!height) height = ImGui::GetFrameHeight();
    ImGui::BeginDisabled(!enabled);
    const bool flat = face == Face::flat || face == Face::active;
    if (flat) ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
    if (face != Face::normal)
        ImGui::PushStyleColor(ImGuiCol_Button, face == Face::primary ? accent :
            face == Face::active ? ImVec4{.065f, .065f, .065f, 1} : ImVec4{0, 0, 0, 0});
    ImGui::PushID(label);
    const bool pressed = ImGui::Button("##action", {width, height});
    ImGui::PopID();
    if (face != Face::normal) ImGui::PopStyleColor();
    if (flat) ImGui::PopStyleVar();
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    auto& draw = *ImGui::GetWindowDrawList();
    const float x = (std::max)(a.x, std::floor((a.x + b.x - size.x - offset) * .5f));
    const float y = (a.y + b.y) * .5f;
    draw.PushClipRect(a, b, true);
    icon(symbol, {x + px(7), y}, face == Face::primary ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : muted);
    if (size.x) draw.AddText({x + offset, std::floor(y - size.y * .5f)}, ImGui::GetColorU32(ImGuiCol_Text),
                              label, std::strstr(label, "##"));
    draw.PopClipRect();
    ImGui::EndDisabled();
    if (size.x + offset > b.x - a.x) hint(label);
    return pressed;
}

bool tool(const char* label, Icon symbol, bool enabled) {
    return button(label, symbol, 0, Face::flat, enabled, px(28));
}

bool tab(const char* label, bool active, Icon symbol, float height) {
    const bool pressed = button(label, symbol, ImGui::CalcTextSize(label).x + px(symbol == Icon::none ? 24.f : 49.f),
                                active ? Face::active : Face::flat, true, px(height));
    if (active) {
        auto a = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddRectFilled(a, {ImGui::GetItemRectMax().x, a.y + px(2)},
                                                  ImGui::GetColorU32(ImGuiCol_CheckMark));
    }
    return pressed;
}

void heading(const char* title) {
    ImGui::PushID(title);
    {
        Pane row("##heading", {0, px(28)}, strip, 10, 6);
        ImGui::TextUnformatted(title);
    }
    ImGui::PopID();
}

void text(const char* value, float width, Icon symbol, ImVec4 color) {
    if (!width) width = ImGui::GetContentRegionAvail().x;
    const auto start = ImGui::GetCursorScreenPos();
    const auto height = ImGui::GetFrameHeight();
    ImGui::Dummy({(std::max)(width,1.f), height});
    const float offset = symbol == Icon::none ? 0 : px(21);
    auto& draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(start, ImGui::GetItemRectMax(), true);
    icon(symbol, {start.x + px(7), start.y + height * .5f}, color);
    draw.AddText({start.x + offset, start.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text), value);
    draw.PopClipRect();
    if (ImGui::CalcTextSize(value).x + offset > width) hint(value);
}

void row_text(const char* value) {
    const auto width = ImGui::GetContentRegionAvail().x;
    ImGui::TextUnformatted(value);
    if (ImGui::GetItemRectSize().x > width) hint(value);
}

void status(const char* label, ImVec4 color) {
    const auto p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddCircleFilled({p.x + px(4), p.y + ImGui::GetFontSize() * .5f},
                                              px(3.5f), ImGui::GetColorU32(color));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(13));
    row_text(label);
}

void property(const char* label) {
    const float end = ImGui::GetCursorPosX() + px(108);
    ImGui::SetCursorPosX(end - ImGui::CalcTextSize(label).x - px(10));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::SameLine(end);
    ImGui::SetNextItemWidth(-1);
}

void field(const char* label, const char* value) {
    property(label);
    const auto start = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::GetWindowDrawList()->AddRectFilled(start, {start.x + width, start.y + ImGui::GetFrameHeight()},
                                              ImGui::GetColorU32(canvas));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + px(6));
    text(value);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::SetClipboardText(value);
}

void Output::add(std::string_view source, std::string_view message, EditorTone tone, bool build) {
    if (message.empty()) return;
    if (lines_.size() == 256) lines_.pop_front();
    lines_.push_back({current_utc_iso8601().substr(11, 8), std::string(source), std::string(message), tone, build});
    follow_ = true;
}

void Output::draw(float height) {
    Pane output("Output", {0, height}, canvas);
    const auto matches = [&](const Entry& e) {
        return filter_ == 0 || (filter_ == 1 ? e.build : e.tone == EditorTone::warning || e.tone == EditorTone::danger);
    };
    {
        Pane header("##controls", {0, px(28)}, strip);
        const char* names[]{"Output", "Build", "Diagnostics"};
        for (int i = 0; i < 3; ++i) {
            if (i) next(1);
            if (tab(names[i], filter_ == i, i ? Icon::none : Icon::output)) {
                filter_ = i;
                collapsed = false;
                follow_ = true;
            }
        }
        right(px(101));
        if (tool("##copy", Icon::copy)) {
            std::string log;
            for (const auto& e : lines_) if (matches(e)) log += e.stamp + "  " + e.source + "  " + e.message + "\n";
            ImGui::SetClipboardText(log.c_str());
        }
        hint("Copy visible output");
        next(1);
        if (tool("##clear", Icon::clear)) lines_.clear();
        hint("Clear all output");
        next(1);
        if (tool("##collapse", collapsed ? Icon::up : Icon::down)) collapsed = !collapsed;
        hint(collapsed ? "Expand output" : "Collapse output");
    }
    if (collapsed || height <= px(29)) return;
    Pane body("##lines", {0,0}, canvas, 10, 7, true);
    bool empty = true;
    for (const auto& e : lines_) {
        if (!matches(e)) continue;
        empty = false;
        const auto color = e.tone == EditorTone::danger ? bad : e.tone == EditorTone::warning ? warning :
                           e.tone == EditorTone::success ? good : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        ImGui::TextColored(muted, "%s", e.stamp.c_str());
        ImGui::SameLine(px(94));
        ImGui::TextColored({.32f,.57f,.75f,1}, "%s", e.source.c_str());
        ImGui::SameLine(px(226));
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(e.message.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    if (empty) ImGui::TextDisabled("No messages.");
    if (follow_) ImGui::SetScrollHereY(1.f);
    follow_ = false;
}

} // namespace nane::desktop
