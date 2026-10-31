/*
* Copyright (c) 2026, NVIDIA CORPORATION. All rights reserved.
*
* Permission is hereby granted, free of charge, to any person obtaining a
* copy of this software and associated documentation files (the "Software"),
* to deal in the Software without restriction, including without limitation
* the rights to use, copy, modify, merge, publish, distribute, sublicense,
* and/or sell copies of the Software, and to permit persons to whom the
* Software is furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included in
* all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
* IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
* FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
* THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
* LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
* FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
* DEALINGS IN THE SOFTWARE.
*/
#include "dxvk_imgui_first_use_guide.h"

#include "imgui.h"
#include "../rtx_render/rtx_options.h"
#include "../rtx_render/rtx_utils.h"
#include "../../util/util_env.h"
#include "../../util/util_sentry.h"
#include "../../util/util_local_data.h"
#include "../../util/log/log.h"

namespace dxvk {

  static constexpr const char* kLicenseUrl = "https://github.com/NVIDIAGameWorks/dxvk-remix/blob/main/LICENSE-MIT";
  static constexpr const char* kPrivacyPolicyUrl = "https://www.nvidia.com/en-us/about-nvidia/privacy-policy/";
  static constexpr const char* kNeverShowFirstUseGuideKey = "neverShowFirstUseGuide";

  namespace {

    void showPrivacyPolicyLink() {
      if (ImGui::SmallButton("NVIDIA Privacy Policy")) {
        env::openUrlInBrowser(kPrivacyPolicyUrl);
      }
      if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", kPrivacyPolicyUrl);
      }
    }

    bool showPermissionsCheckboxes(bool& allowCrash, bool& allowUsage) {
      ImGui::TextWrapped("Help improve RTX Remix by allowing NVIDIA to collect diagnostic data:");
      ImGui::Spacing();

      bool changed = false;
      changed |= ImGui::Checkbox("Basic session and system information", &allowUsage);
      bool usageHovered = ImGui::IsItemHovered();
      ImGui::Indent(30.0f);
      ImGui::Text("Collected each time RTX Remix is launched.");
      ImGui::Unindent(30.0f);
      if (usageHovered || ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Includes game name, Remix version, GPU model and driver, OS version,\nRAM, and session configuration flags. Does not include user files, game\ncontent, or broad system state. NVIDIA will use this data to prioritize\ndevelopment work.");
      }
      changed |= ImGui::Checkbox("Technical crash information", &allowCrash);
      bool crashHovered = ImGui::IsItemHovered();
      ImGui::Indent(30.0f);
      ImGui::Text("Automatically submitted when RTX Remix crashes.");
      ImGui::Unindent(30.0f);
      if (crashHovered || ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Includes the same basic system information above plus crash type, error\nseverity, and GPU diagnostic state at the time of the crash, without identifying\nyou. NVIDIA will use this data to prioritize, investigate, and fix issues.");
      }

      ImGui::Spacing();
      ImGui::TextWrapped("Data collected will be used to improve RTX Remix, and is kept in compliance with NVIDIA's Privacy Policy:");

      showPrivacyPolicyLink();
      return changed;
    }
  }

  bool ImGuiFirstUseGuide::shouldShow() {
    LocalData::app().load();
    return !LocalData::app().get<bool>(kNeverShowFirstUseGuideKey, false)
           && !RtxOptions::Automation::disableBlockingDialogBoxes();
  }

  bool ImGuiFirstUseGuide::saveChoices(bool crash, bool usage, bool neverShow) {
    m_saveFailed = !diagnostics::saveChoices(LocalData::app(), crash, usage, neverShow);
    sentry::syncConsentFromUserSettings();
    return !m_saveFailed;
  }

  void ImGuiFirstUseGuide::showPermissionsUI(bool showWelcomeControl) {
    bool allowCrash = diagnostics::allowCrash(LocalData::app());
    bool allowUsage = diagnostics::allowUsage(LocalData::app());

    if (showPermissionsCheckboxes(allowCrash, allowUsage)) {
      saveChoices(allowCrash, allowUsage, LocalData::app().get<bool>(kNeverShowFirstUseGuideKey, false));
    }
    if (showWelcomeControl) {
      bool showWelcome = !LocalData::app().get<bool>(kNeverShowFirstUseGuideKey, false);
      if (ImGui::Checkbox("Show the welcome window at startup", &showWelcome)) {
        saveChoices(allowCrash, allowUsage, !showWelcome);
      }
    }
    if (m_saveFailed) {
      ImGui::TextWrapped("Could not save your preference. Check that the settings folder is writable.");
    }
  }

  bool ImGuiFirstUseGuide::show(ImFont* boldFont) {
    bool wantClose = false;
    bool permanent = false;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 windowSize(520.0f, 0.0f);
    ImGui::SetNextWindowPos(
      ImVec2(viewport->Size.x * 0.5f, viewport->Size.y * 0.5f),
      ImGuiCond_Always,
      ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(windowSize, ImGuiCond_Always);

    constexpr ImGuiWindowFlags kWindowFlags =
      ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize |
      ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_AlwaysAutoResize;

    if (!ImGui::Begin("Welcome to RTX Remix", nullptr, kWindowFlags)) {
      ImGui::End();
      return false;
    }

    const auto& io = ImGui::GetIO();
    if (!m_dismissal.started()) {
      Logger::info("Remix welcome: shown; unattended timeout is 12 seconds.");
    }
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    bool mouseInput = hovered && (io.MouseWheel != 0.f || io.MouseWheelH != 0.f);
    for (int button = 0; button < 5; ++button) {
      mouseInput |= hovered && ImGui::IsMouseClicked(button);
    }
    // Cursor release/warping is automatic. Only actual clicks, scrolling and navigation cancel dismissal.
    bool navigation = false;
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) {
      navigation = ImGui::IsAnyItemActive();
      for (ImGuiKey key : {ImGuiKey_Tab, ImGuiKey_Enter, ImGuiKey_Space, ImGuiKey_Escape,
                           ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow}) {
        navigation |= ImGui::IsKeyPressed(key, false);
      }
      for (float input : io.NavInputs) {
        navigation |= input > 0.f;
      }
    }
    const bool timedOut = m_dismissal.update(ImGui::GetTime(), mouseInput || navigation);
    wantClose = timedOut;

    ImGui::Spacing();

    {
      const auto keyBindDescriptor = buildKeyBindDescriptorStringForDisplay(RtxOptions::remixMenuKeyBinds());
      ImGui::TextWrapped(
        "RTX Remix is now active. To open or close the Remix menus press:");
      ImGui::Spacing();

      if (boldFont) {
        ImGui::PushFont(boldFont);
      }
      ImGui::Indent(20.0f);
      ImGui::Text("%s", keyBindDescriptor.c_str());
      ImGui::Unindent(20.0f);
      if (boldFont) {
        ImGui::PopFont();
      }
      ImGui::TextWrapped(
        "RTX Remix Menus can be navigated using mouse, keyboard, or gamepad. On keyboard, use the arrow keys to navigate and the spacebar to select.");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    ImGui::TextWrapped("By using this software, you agree to RTX Remix's License:");
    ImGui::Spacing();

    if (ImGui::SmallButton("RTX Remix License")) {
      env::openUrlInBrowser(kLicenseUrl);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", kLicenseUrl);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    showPermissionsUI(false);
    ImGui::Spacing();
    ImGui::TextWrapped("These settings can also be changed at any time in the permissions tab of Remix's User Graphics Settings Menu.");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (!m_dismissal.interacted()) {
      ImGui::TextWrapped("Automatically closes in %d seconds. Interact with this window to keep it open.",
                         m_dismissal.secondsLeft(ImGui::GetTime()));
    }

    {
      const float buttonWidth = 180.0f;
      const float availableWidth = ImGui::GetContentRegionAvail().x;
      const float spacing = ImGui::GetStyle().ItemSpacing.x;
      const float totalButtonsWidth = buttonWidth * 2.0f + spacing;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (availableWidth - totalButtonsWidth) * 0.5f);

      if (ImGui::Button("Close", ImVec2(buttonWidth, 0))) {
        wantClose = true;
      }

      ImGui::SameLine();

      if (ImGui::Button("Never Show This Again", ImVec2(buttonWidth, 0))) {
        permanent = true;
        wantClose = true;
      }
    }

    if (wantClose) {
      const bool saved = saveChoices(diagnostics::allowCrash(LocalData::app()), diagnostics::allowUsage(LocalData::app()),
                                    permanent || LocalData::app().get<bool>(kNeverShowFirstUseGuideKey, false));
      // Temporary dismissal still works when storage is unavailable; permanent dismissal must be saved.
      wantClose = saved || !permanent;
      if (wantClose) {
        Logger::info(permanent ? "Remix welcome: permanently dismissed."
                              : timedOut ? "Remix welcome: unattended timeout."
                                         : "Remix welcome: closed by user.");
      }
    }

    ImGui::Spacing();
    ImGui::End();

    return wantClose;
  }

}
