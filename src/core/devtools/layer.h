// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once
#include <string>

#include "imgui/imgui_layer.h"

namespace Core::Devtools {

class Layer final : public ImGui::Layer {
public:
    static void SetupSettings();

    void Draw() override;
    bool ShouldKeepDrawing() override;

private:
    static void DrawMenuBar();
    static void DrawAdvanced();
    static void DrawSimple();
};

} // namespace Core::Devtools

namespace Overlay {

void ToggleSimpleFps();
void SetSimpleFps(bool enabled);
// The F10 counter's size, 0 (small) to 2 (large), or -1 while it is off.
int SimpleFpsSize();
// Shows the counter at a size of SimpleFpsSize's, or hides it for -1.
void SetSimpleFpsSize(int size);
void ToggleQuitWindow();
void ShowVolume();

void TextCentered(const std::string& text);

} // namespace Overlay
