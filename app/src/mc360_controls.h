// mc360 - "Controls" screen (desktop): rebind the keyboard and mouse with
// Minecraft names instead of controller button names, and set the mouse
// speed. Opened with F4; changes apply at once and are saved to mc360.toml.
#pragma once

#include <algorithm>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/virtual_key.h>

namespace mc360 {

class ControlsDialog : public rex::ui::ImGuiDialog {
 public:
  ControlsDialog(rex::ui::ImGuiDrawer* drawer, std::filesystem::path config_path,
                 std::function<void()> on_close)
      : rex::ui::ImGuiDialog(drawer),
        config_path_(std::move(config_path)),
        on_close_(std::move(on_close)) {}

  // Closes from outside (F4 again).
  void Dismiss() { Close(); }

 protected:
  void OnClose() override {
    REXLOG_INFO("mc360: controls screen closed");
    if (on_close_) on_close_();
  }

  void OnDraw(ImGuiIO& io) override {
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("mc360: controls screen open ({}x{})", int(io.DisplaySize.x), int(io.DisplaySize.y));
    }
    const ImVec2 size(620.0f, std::min(640.0f, io.DisplaySize.y - 40.0f));
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    bool open = true;
    if (!ImGui::Begin("Controls", &open,
                      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
      ImGui::End();
      return;
    }
    if (!capturing_.empty()) {
      Capture();
    } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      open = false;
    }

    ImGui::TextWrapped("Click Change, then press a key or mouse button (Esc cancels). "
                       "Changes apply at once and are saved.");
    ImGui::Separator();

    float sens = float(QueryDouble("mnk_sensitivity", 1.0));
    ImGui::Text("Mouse speed");
    ImGui::SameLine(200.0f);
    ImGui::SetNextItemWidth(260.0f);
    if (ImGui::SliderFloat("##sens", &sens, 0.1f, 3.0f, "%.2f")) {
      rex::cvar::SetFlagByName("mnk_sensitivity", std::to_string(sens));
      dirty_ = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset##sens")) {
      Reset("mnk_sensitivity");
    }

    if (ImGui::BeginChild("##binds", ImVec2(0, -36.0f), true)) {
      Section("Movement");
      Row("Walk forward", "keybind_lstick_up");
      Row("Walk backwards", "keybind_lstick_down");
      Row("Strafe left", "keybind_lstick_left");
      Row("Strafe right", "keybind_lstick_right");
      Row("Jump", "keybind_a");
      Row("Sneak", "keybind_rstick_press");
      Row("Sprint", "keybind_sprint");
      Section("Gameplay");
      Row("Attack / mine", "keybind_right_trigger");
      Row("Use item / place block", "keybind_left_trigger");
      Row("Drop item", "keybind_b");
      Row("Previous hotbar slot", "keybind_left_shoulder");
      Row("Next hotbar slot", "keybind_right_shoulder");
      Section("Inventory");
      Row("Inventory", "keybind_y");
      Row("Crafting", "keybind_x");
      for (int i = 1; i <= 9; ++i) {
        Row("Hotbar slot " + std::to_string(i), "keybind_hotbar_" + std::to_string(i));
      }
      Section("Miscellaneous");
      Row("Camera view", "keybind_lstick_press");
      Row("Pause", "keybind_start");
      Row("Host settings / players", "keybind_back");
    }
    ImGui::EndChild();

    if (ImGui::Button("Reset all to defaults")) {
      for (const char* name : kAll) Reset(name);
      for (int i = 1; i <= 9; ++i) Reset("keybind_hotbar_" + std::to_string(i));
      Reset("mnk_sensitivity");
    }
    ImGui::SameLine(ImGui::GetWindowWidth() - 90.0f);
    if (ImGui::Button("Done", ImVec2(80.0f, 0))) open = false;
    ImGui::End();

    if (dirty_) {
      rex::cvar::SaveConfig(config_path_);
      dirty_ = false;
    }
    if (!open) Close();
  }

 private:
  static constexpr const char* kAll[] = {
      "keybind_lstick_up",     "keybind_lstick_down",    "keybind_lstick_left",
      "keybind_lstick_right",  "keybind_a",              "keybind_rstick_press",
      "keybind_sprint",        "keybind_right_trigger",  "keybind_left_trigger",
      "keybind_b",             "keybind_left_shoulder",  "keybind_right_shoulder",
      "keybind_y",             "keybind_x",              "keybind_lstick_press",
      "keybind_start",         "keybind_back"};

  static double QueryDouble(const char* name, double fallback) {
    try {
      return std::stod(rex::cvar::GetFlagByName(name));
    } catch (...) {
      return fallback;
    }
  }

  static std::string Pretty(const std::string& bind) {
    if (bind.empty()) return "(none)";
    std::string out;
    size_t start = 0;
    while (start <= bind.size()) {
      size_t comma = bind.find(',', start);
      std::string key = bind.substr(start, comma == std::string::npos ? std::string::npos
                                                                       : comma - start);
      if (key == "LMB") key = "Left click";
      else if (key == "RMB") key = "Right click";
      else if (key == "MMB") key = "Middle click";
      else if (key == "WheelUp") key = "Wheel up";
      else if (key == "WheelDown") key = "Wheel down";
      else if (key == "Return") key = "Enter";
      else if (key == "Control") key = "Ctrl";
      if (!key.empty()) out += (out.empty() ? "" : ", ") + key;
      if (comma == std::string::npos) break;
      start = comma + 1;
    }
    return out;
  }

  void Section(const char* title) {
    ImGui::Spacing();
    ImGui::TextDisabled("%s", title);
    ImGui::Separator();
  }

  void Row(const std::string& label, const std::string& name) {
    ImGui::PushID(name.c_str());
    ImGui::TextUnformatted(label.c_str());
    ImGui::SameLine(200.0f);
    if (capturing_ == name) {
      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Press a key...");
    } else {
      ImGui::TextUnformatted(Pretty(rex::cvar::GetFlagByName(name)).c_str());
    }
    ImGui::SameLine(460.0f);
    if (ImGui::SmallButton("Change")) {
      capturing_ = name;
      capture_armed_ = false;  // ignore the click that opened it
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset")) Reset(name);
    ImGui::PopID();
  }

  void Reset(const std::string& name) {
    if (const auto* info = rex::cvar::GetFlagInfo(name)) {
      rex::cvar::SetFlagByName(name, info->default_value);
      dirty_ = true;
    }
  }

  // The new key replaces the first one of the bind; extra keys (Enter next to
  // Space for jump/confirm) stay.
  void Apply(const std::string& key) {
    std::string bind = rex::cvar::GetFlagByName(capturing_);
    const size_t comma = bind.find(',');
    std::string rest = comma == std::string::npos ? "" : bind.substr(comma);
    // Drop the new key from the rest so it is not listed twice.
    std::string cleaned;
    size_t start = 1;
    while (!rest.empty() && start <= rest.size()) {
      size_t next = rest.find(',', start);
      std::string k = rest.substr(start, next == std::string::npos ? std::string::npos
                                                                     : next - start);
      if (!k.empty() && k != key) cleaned += "," + k;
      if (next == std::string::npos) break;
      start = next + 1;
    }
    rex::cvar::SetFlagByName(capturing_, key + cleaned);
    dirty_ = true;
    capturing_.clear();
  }

  void Capture() {
    // Wait for every key and button to be up first, so the click on Change
    // is not taken as the new bind.
    if (!capture_armed_) {
      bool any = ImGui::IsAnyMouseDown();
      for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END && !any; ++k) {
        any = ImGui::IsKeyDown(static_cast<ImGuiKey>(k));
      }
      if (!any) capture_armed_ = true;
      return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      capturing_.clear();
      return;
    }
    const char* mouse[] = {"LMB", "RMB", "MMB", "Mouse4", "Mouse5"};
    for (int b = 0; b < 5; ++b) {
      if (ImGui::IsMouseClicked(b)) {
        Apply(mouse[b]);
        return;
      }
    }
    ImGuiIO& io = ImGui::GetIO();
    if (io.MouseWheel > 0.0f) {
      Apply("WheelUp");
      return;
    }
    if (io.MouseWheel < 0.0f) {
      Apply("WheelDown");
      return;
    }
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
      const auto key = static_cast<ImGuiKey>(k);
      if (key == ImGuiKey_Escape || !ImGui::IsKeyPressed(key, false)) continue;
      const std::string name = rex::ui::VirtualKeyToString(ToVirtualKey(key));
      if (!name.empty()) {
        Apply(name);
        return;
      }
    }
  }

  static rex::ui::VirtualKey ToVirtualKey(ImGuiKey key) {
    using VK = rex::ui::VirtualKey;
    if (key >= ImGuiKey_A && key <= ImGuiKey_Z)
      return static_cast<VK>(uint16_t(VK::kA) + (key - ImGuiKey_A));
    if (key >= ImGuiKey_0 && key <= ImGuiKey_9)
      return static_cast<VK>(uint16_t(VK::k0) + (key - ImGuiKey_0));
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F12)
      return static_cast<VK>(uint16_t(VK::kF1) + (key - ImGuiKey_F1));
    if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9)
      return static_cast<VK>(uint16_t(VK::kNumpad0) + (key - ImGuiKey_Keypad0));
    switch (key) {
      case ImGuiKey_Space: return VK::kSpace;
      case ImGuiKey_Enter: return VK::kReturn;
      case ImGuiKey_Tab: return VK::kTab;
      case ImGuiKey_Backspace: return VK::kBack;
      case ImGuiKey_Delete: return VK::kDelete;
      case ImGuiKey_Insert: return VK::kInsert;
      case ImGuiKey_Home: return VK::kHome;
      case ImGuiKey_End: return VK::kEnd;
      case ImGuiKey_PageUp: return VK::kPrior;
      case ImGuiKey_PageDown: return VK::kNext;
      case ImGuiKey_LeftArrow: return VK::kLeft;
      case ImGuiKey_RightArrow: return VK::kRight;
      case ImGuiKey_UpArrow: return VK::kUp;
      case ImGuiKey_DownArrow: return VK::kDown;
      case ImGuiKey_LeftShift:
      case ImGuiKey_RightShift: return VK::kShift;
      case ImGuiKey_LeftCtrl:
      case ImGuiKey_RightCtrl: return VK::kControl;
      case ImGuiKey_LeftAlt:
      case ImGuiKey_RightAlt: return VK::kMenu;
      default: return VK::kNone;
    }
  }

  std::filesystem::path config_path_;
  std::function<void()> on_close_;
  std::string capturing_;
  bool capture_armed_ = false;
  bool dirty_ = false;
  bool logged_ = false;
};

}  // namespace mc360
