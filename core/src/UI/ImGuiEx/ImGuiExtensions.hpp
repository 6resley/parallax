#pragma once

#include "imgui_internal.h"

namespace ImGuiEx
{
    void DrawLine3D(glm::vec3 from, glm::vec3 to, ImVec4 color, float thickness);
    void DrawPoint3D(glm::vec3 point, ImVec4 color, ImVec2 size = ImVec2(3, 3));

    bool TimescaleSlider(const char* label, float* v, float v_min, float v_max, const char* format,
                         ImGuiSliderFlags flags);

    struct DragSliderOptions
    {
        std::optional<float> origin;      // where the bar fills from; 0 if the range spans it, v_min otherwise
        std::optional<float> resetValue;  // offered when right-clicking the slider
        ImGuiSliderFlags flags = ImGuiSliderFlags_None;
    };

    // Looks like a slider, with the bar filled from the origin to the value, but works like ImGui's drag widgets: a
    // click doesn't move the value, dragging across the whole bar covers the range (Alt drags slower, Shift faster),
    // and a double-click or Ctrl+click types an exact value.
    bool DragSlider(const char* label, float* v, float v_min, float v_max, const char* format = "%.2f",
                    const DragSliderOptions& options = {});

    // A number dragged left and right to change it, shown as After Effects shows its values: coloured text with a
    // line under it and no box around it (a double-click or Ctrl+click types it). ImGui's Drag controls, restyled:
    // HotText colours what is drawn while it lives, and underlines the item drawn last as it goes.
    struct HotText
    {
        HotText();
        ~HotText();
        HotText(const HotText&) = delete;
        HotText& operator=(const HotText&) = delete;
    };
    template <typename... Args> bool DragFloat(Args&&... args)
    {
        HotText hot;
        return ImGui::DragFloat(std::forward<Args>(args)...);
    }
    template <typename... Args> bool DragFloat2(Args&&... args)
    {
        HotText hot;
        return ImGui::DragFloat2(std::forward<Args>(args)...);
    }
    template <typename... Args> bool DragFloat3(Args&&... args)
    {
        HotText hot;
        return ImGui::DragFloat3(std::forward<Args>(args)...);
    }
    template <typename... Args> bool DragFloat4(Args&&... args)
    {
        HotText hot;
        return ImGui::DragFloat4(std::forward<Args>(args)...);
    }
    template <typename... Args> bool DragInt(Args&&... args)
    {
        HotText hot;
        return ImGui::DragInt(std::forward<Args>(args)...);
    }

    // A right-click menu with a reset entry for the last item. Returns true when the entry is chosen. Groups such as
    // ColorEdit3 have no ID of their own, so they need a popupId.
    bool ResetMenu(const char* valueText, const char* popupId = nullptr);

    // ImGui's CollapsingHeader, whose content, once opened, unrolls from the header down (a wipe that fades in) over
    // a moment. ApplyReveals, once a frame before ImGui::Render, does the unrolling to what was drawn.
    bool CollapsingHeader(const char* label, ImGuiTreeNodeFlags flags = 0);
    void ApplyReveals();
}  // namespace ImGuiEx
