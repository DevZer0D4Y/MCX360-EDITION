// mc360 - Minecraft layout for the on-screen gamepad (Android phones).
//
// The runtime's default touch pad is a generic FPS layout labelled with pad
// buttons. This relabels it for TU9's controls and drops the move stick's
// double-tap-forward = L3 (in TU9 L3 switches the camera; the game sprints by
// itself on a double flick forward).
//
//   A Jump   B Drop (hold: Sneak = RS)   X Craft   Y Inv
//   RT Mine  LT Use   LB/RB hotbar   Start Pause   Back Players   LS View

#pragma once

#include <rex/input/touch/touch_layout.h>

namespace mc360 {

inline rex::input::touch::TouchLayoutModel MinecraftTouchLayout() {
  using namespace rex::input::touch;
  TouchLayoutModel layout = CreateDefaultTouchLayout();
  layout.layout_id = "mc360_tu9";
  layout.display_name = "Minecraft";
  TouchControlDefinition view;  // copied from Back below
  bool have_view = false;
  for (auto& c : layout.controls) {
    if (c.identifier == "move_stick") {
      c.secondary_behavior = TouchInteractionBehavior{};
    } else if (c.identifier == "a_button") {
      c.label = "Jump";
    } else if (c.identifier == "b_button") {
      c.label = "Drop";
    } else if (c.identifier == "x_button") {
      c.label = "Craft";
    } else if (c.identifier == "y_button") {
      c.label = "Inv";
    } else if (c.identifier == "right_trigger_button") {
      c.label = "Mine";
    } else if (c.identifier == "left_trigger_button") {
      c.label = "Use";
    } else if (c.identifier == "left_bumper_button") {
      c.label = "<";
    } else if (c.identifier == "right_bumper_button") {
      c.label = ">";
    } else if (c.identifier == "start_button") {
      c.label = "Pause";
    } else if (c.identifier == "back_button") {
      c.label = "Players";
      view = c;
      have_view = true;
    }
  }
  if (have_view) {
    // Camera view (L3), left of Players.
    ConfigureTouchControlAction(TouchAction::kLeftThumb, &view);
    view.identifier = "view_button";
    view.label = "View";
    view.normalized_frame.x -= view.normalized_frame.width + 0.02f;
    layout.controls.push_back(std::move(view));
  }
  return layout;
}

}  // namespace mc360
