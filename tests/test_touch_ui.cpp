// The shipping implementation, exercised where it is used: geometry that places
// the controls inside the safe area, contact routing that keeps a touch from
// becoming a tap, reference-counted actions, and a rendered frame captured from
// the real SDL renderer so a style change that stops drawing fails here.
#include "touch_ui/touch_ui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

namespace {

int g_failures = 0;

void check(bool condition, const char *what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL %s\n", what);
    ++g_failures;
  }
}

touch_ui::Config test_config() {
  touch_ui::Config config;
  const std::uint32_t up = 1U << 0U;
  const std::uint32_t down = 1U << 1U;
  const std::uint32_t left = 1U << 2U;
  const std::uint32_t right = 1U << 3U;
  const std::uint32_t fire = 1U << 4U;
  const std::uint32_t interact = 1U << 5U;
  config.controls = {
      {1, touch_ui::Placement::dpad_up, "direction_up", false, up},
      {2, touch_ui::Placement::dpad_down, "direction_down", false, down},
      {3, touch_ui::Placement::dpad_left, "direction_left", false, left},
      {4, touch_ui::Placement::dpad_right, "direction_right", false, right},
      {5, touch_ui::Placement::action_primary, "attack", true, fire},
      {6, touch_ui::Placement::action_secondary, "use", true, interact},
      {7, touch_ui::Placement::top_right, "pause", true, 1U << 6U},
      {8, touch_ui::Placement::top_left, "camera", true, 1U << 7U},
  };
  return config;
}

touch_ui::Geometry phone_landscape() {
  touch_ui::Geometry geometry;
  geometry.output_width = 2400;
  geometry.output_height = 1080;
  geometry.display_scale = 3.0F;
  geometry.safe = touch_ui::Rect{0.0F, 0.0F, 2400.0F, 1080.0F};
  return geometry;
}

void layout_stays_inside_the_safe_area_and_scales_with_the_surface() {
  touch_ui::Config config = test_config();
  const touch_ui::Layout phone = touch_ui::make_layout(config, phone_landscape());
  // The property, not the tuned number: a unit a thumb can hit, and never one
  // that takes over the short side. Asserting the clamp's literals here would
  // make every sizing change a test change.
  const float short_side =
      static_cast<float>(std::min(phone_landscape().output_width, phone_landscape().output_height));
  check(phone.unit >= 44.0F, "a control is at least a finger's width");
  check(phone.unit <= short_side * 0.25F, "the controls do not take over the screen");
  check(phone.visuals.size() == 8, "every configured control draws once");
  // The two corner placements are different places: a control at each must not
  // land on top of the other, which is what a single shared bound would do.
  const touch_ui::Visual *top_right = nullptr;
  const touch_ui::Visual *top_left = nullptr;
  for (const touch_ui::Visual &visual : phone.visuals) {
    if (visual.id == 7) {
      top_right = &visual;
    } else if (visual.id == 8) {
      top_left = &visual;
    }
  }
  check(top_right != nullptr && top_left != nullptr, "both corner controls are placed");
  if (top_right != nullptr && top_left != nullptr) {
    check(top_left->bounds.right < top_right->bounds.left, "the corners do not overlap");
  }
  for (const touch_ui::Zone &zone : phone.zones) {
    check(zone.bounds.left >= 0.0F && zone.bounds.top >= 0.0F, "zones start inside the surface");
    check(zone.bounds.right <= 2400.0F && zone.bounds.bottom <= 1080.0F,
          "zones end inside the surface");
  }
  // A phone held the other way round must not push the controls off screen.
  touch_ui::Geometry portrait = phone_landscape();
  portrait.output_width = 1080;
  portrait.output_height = 2400;
  portrait.safe = touch_ui::Rect{0.0F, 0.0F, 1080.0F, 2400.0F};
  const touch_ui::Layout tall = touch_ui::make_layout(config, portrait);
  for (const touch_ui::Zone &zone : tall.zones) {
    check(zone.bounds.right <= 1080.0F && zone.bounds.bottom <= 2400.0F,
          "portrait zones stay on screen");
  }
  // Insets move the controls away from the cutout rather than hiding them.
  touch_ui::Geometry inset = phone_landscape();
  inset.safe = touch_ui::Rect{90.0F, 40.0F, 2310.0F, 1040.0F};
  const touch_ui::Layout inset_layout = touch_ui::make_layout(config, inset);
  for (const touch_ui::Zone &zone : inset_layout.zones) {
    check(zone.bounds.left >= 90.0F && zone.bounds.top >= 40.0F,
          "an inset moves the controls inward");
    check(zone.bounds.right <= 2310.0F && zone.bounds.bottom <= 1040.0F,
          "an inset keeps the controls reachable");
  }
}

void a_diagonal_cell_asserts_both_directions() {
  touch_ui::Config config = test_config();
  const touch_ui::Layout layout = touch_ui::make_layout(config, phone_landscape());
  bool found_diagonal = false;
  for (const touch_ui::Zone &zone : layout.zones) {
    const std::uint32_t direction_bits = zone.actions & 0x0FU;
    if (direction_bits != 0 && (direction_bits & (direction_bits - 1U)) != 0) {
      found_diagonal = true;
    }
  }
  check(found_diagonal, "a diagonal cell exists and asserts two directions");
  constexpr std::uint32_t kDirectionBits = 0x0FU;
  std::size_t direction_zones = 0;
  for (const touch_ui::Zone &zone : layout.zones) {
    if ((zone.actions & kDirectionBits) != 0U) {
      ++direction_zones;
    }
  }
  check(direction_zones == 8, "the eight direction cells are all hit regions");
}

void actions_are_reference_counted_across_two_fingers() {
  std::vector<std::pair<std::uint32_t, bool>> transitions;
  touch_ui::Controls controls(test_config(), [&transitions](std::uint32_t action, bool down) {
    transitions.emplace_back(action, down);
  });
  controls.set_geometry(phone_landscape());

  const touch_ui::Layout &layout = controls.layout();
  const touch_ui::Zone *up = nullptr;
  for (const touch_ui::Zone &zone : layout.zones) {
    if (zone.actions == 1U) {
      up = &zone;
      break;
    }
  }
  check(up != nullptr, "the up zone exists");
  if (up == nullptr) {
    return;
  }
  const float x = (up->bounds.left + up->bounds.right) * 0.5F / 2400.0F;
  const float y = (up->bounds.top + up->bounds.bottom) * 0.5F / 1080.0F;

  SDL_Event first{};
  first.type = SDL_EVENT_FINGER_DOWN;
  first.tfinger.fingerID = 1;
  first.tfinger.x = x;
  first.tfinger.y = y;
  check(controls.handle_event(first), "a touch inside a control is claimed");

  SDL_Event second = first;
  second.tfinger.fingerID = 2;
  controls.handle_event(second);
  check(transitions.size() == 1 && transitions[0] == std::make_pair(1U, true),
        "a second finger does not re-press the same action");

  SDL_Event lift = second;
  lift.type = SDL_EVENT_FINGER_UP;
  controls.handle_event(lift);
  check(transitions.size() == 1, "the action stays held while one finger remains");

  lift.tfinger.fingerID = 1;
  controls.handle_event(lift);
  check(transitions.size() == 2 && transitions[1] == std::make_pair(1U, false),
        "the action releases when the last finger lifts");
}

using Transitions = std::vector<std::pair<std::uint32_t, bool>>;

void a_thumb_slides_between_directions() {
  constexpr std::uint32_t kUp = 1U << 0U;
  constexpr std::uint32_t kDown = 1U << 1U;
  constexpr std::uint32_t kLeft = 1U << 2U;
  constexpr std::uint32_t kRight = 1U << 3U;
  constexpr std::uint32_t kFire = 1U << 4U;
  Transitions seen;
  touch_ui::Controls controls(test_config(), [&seen](std::uint32_t action, bool down) {
    seen.emplace_back(action, down);
  });
  controls.set_geometry(phone_landscape());
  const touch_ui::Rect pad = controls.layout().dpad;
  // Position in the pad's own cells: (0, 0) is the dead centre, 1 the next cell.
  const auto send = [&](Uint32 type, touch_ui::Point cell) {
    SDL_Event event{};
    event.type = type;
    event.tfinger.fingerID = 1;
    const float unit = pad.width() / 3.0F;
    event.tfinger.x = (pad.left + pad.width() * 0.5F + cell.x * unit) / 2400.0F;
    event.tfinger.y = (pad.top + pad.height() * 0.5F + cell.y * unit) / 1080.0F;
    seen.clear();
    check(controls.handle_event(event), "a steering finger is claimed");
    return seen;
  };

  check(send(SDL_EVENT_FINGER_DOWN, {1.0F, 0.0F}) == Transitions{{kRight, true}}, "right presses");
  check(send(SDL_EVENT_FINGER_MOTION, {1.0F, 1.0F}) == Transitions{{kDown, true}},
        "right to down-right adds down and keeps right");
  check(send(SDL_EVENT_FINGER_MOTION, {0.0F, 1.0F}) == Transitions{{kRight, false}},
        "down-right to down lets right go");
  check(send(SDL_EVENT_FINGER_MOTION, {0.0F, 0.0F}).empty(), "the dead centre keeps the direction");
  check(send(SDL_EVENT_FINGER_MOTION, {-1.0F, 0.0F}) == Transitions{{kDown, false}, {kLeft, true}},
        "one direction goes before the other comes, in one event");
  check(send(SDL_EVENT_FINGER_MOTION, {-5.0F, 0.5F}).empty(), "off the pad the angle still steers");
  check(send(SDL_EVENT_FINGER_MOTION, {0.2F, -4.0F}) == Transitions{{kLeft, false}, {kUp, true}},
        "off the pad the direction still changes");
  check(send(SDL_EVENT_FINGER_MOTION, {11.0F, 0.0F}) == Transitions{{kUp, false}, {kRight, true}},
        "a steering finger over the buttons stays a direction");
  check(send(SDL_EVENT_FINGER_UP, {11.0F, 0.0F}) == Transitions{{kRight, false}},
        "lifting releases what is held");

  check(send(SDL_EVENT_FINGER_DOWN, {0.0F, 0.0F}).empty(), "the dead centre alone is no direction");
  check(send(SDL_EVENT_FINGER_MOTION, {1.0F, 1.0F}).size() == 2,
        "a thumb steers out of the centre");
  check(send(SDL_EVENT_FINGER_UP, {1.0F, 1.0F}).size() == 2, "a diagonal releases both");

  const auto fire = std::find_if(controls.layout().zones.begin(), controls.layout().zones.end(),
                                 [](const touch_ui::Zone &zone) {
                                   return zone.actions == kFire;
                                 });
  const float unit = pad.width() / 3.0F;
  const float column = (fire->bounds.left + unit * 0.5F - pad.left) / unit - 1.5F;
  const float row = (fire->bounds.top + unit * 0.5F - pad.top) / unit - 1.5F;
  check(send(SDL_EVENT_FINGER_DOWN, {column, row}) == Transitions{{kFire, true}},
        "a button presses");
  check(send(SDL_EVENT_FINGER_MOTION, {1.0F, 0.0F}).empty(), "a button's finger never steers");
  check(send(SDL_EVENT_FINGER_UP, {1.0F, 0.0F}) == Transitions{{kFire, false}},
        "a button releases");
}

void withdrawing_a_control_leaves_the_other_fingers_alone() {
  constexpr std::uint32_t kRight = 1U << 3U;
  constexpr std::uint32_t kFire = 1U << 4U;
  constexpr std::uint32_t kInteract = 1U << 5U;
  Transitions seen;
  touch_ui::Controls controls(test_config(), [&seen](std::uint32_t action, bool down) {
    seen.emplace_back(action, down);
  });
  controls.set_geometry(phone_landscape());
  struct Press {
    SDL_FingerID finger;
    std::uint32_t action;
  };
  const auto touch = [&](Uint32 type, Press press) {
    for (const touch_ui::Zone &zone : controls.layout().zones) {
      if (zone.actions == press.action) {
        SDL_Event event{};
        event.type = type;
        event.tfinger.fingerID = press.finger;
        event.tfinger.x = (zone.bounds.left + zone.bounds.right) * 0.5F / 2400.0F;
        event.tfinger.y = (zone.bounds.top + zone.bounds.bottom) * 0.5F / 1080.0F;
        seen.clear();
        controls.handle_event(event);
        return seen;
      }
    }
    check(false, "the zone exists");
    return seen;
  };
  const auto withdraw = [&](std::uint32_t actions) {
    seen.clear();
    controls.set_unavailable_actions(actions);
    return seen;
  };

  touch(SDL_EVENT_FINGER_DOWN, {1, kRight});
  touch(SDL_EVENT_FINGER_DOWN, {2, kFire});
  check(withdraw(kInteract).empty(), "a finger on another control keeps its hold");
  check(withdraw(0U).empty(), "so it does when the control comes back");
  check(withdraw(kFire) == Transitions{{kFire, false}}, "a withdrawn control lets go");
  check(touch(SDL_EVENT_FINGER_UP, {2, kFire}).empty(),
        "and lifting that finger does nothing more");
  check(withdraw(kFire | kRight) == Transitions{{kRight, false}}, "a withdrawn direction lets go");
  check(withdraw(0U).empty(), "a control that comes back is not pressed by itself");
  check(touch(SDL_EVENT_FINGER_MOTION, {1, kRight}) == Transitions{{kRight, true}},
        "the thumb still on the pad steers again");
  check(touch(SDL_EVENT_FINGER_UP, {1, kRight}) == Transitions{{kRight, false}}, "and lifts");
  check(touch(SDL_EVENT_FINGER_DOWN, {3, kFire}) == Transitions{{kFire, true}},
        "the button presses again");
}

void a_touch_outside_the_controls_is_not_a_game_click() {
  std::vector<std::pair<float, float>> pointers;
  touch_ui::Controls controls(test_config(), [](std::uint32_t, bool) {
  });
  controls.set_geometry(phone_landscape());
  controls.set_pointer_sink([&pointers](touch_ui::Point position, int state) {
    if (state == 1) {
      pointers.emplace_back(position.x, position.y);
    }
  });

  SDL_Event outside{};
  outside.type = SDL_EVENT_FINGER_DOWN;
  outside.tfinger.fingerID = 3;
  outside.tfinger.x = 0.5F;
  outside.tfinger.y = 0.5F;
  check(controls.handle_event(outside), "a touch outside the controls is still consumed");
  check(pointers.size() == 1, "the touch becomes a pointer gesture for the game");

  // A hidden overlay must not swallow the game's own input.
  controls.set_enabled(false);
  check(!controls.handle_event(outside), "a disabled overlay lets the touch through");
  controls.set_enabled(true);

  // Using a controller steps the overlay aside, and touching brings it back.
  controls.note_controller_input();
  check(!controls.visible(), "controller input hides the overlay");
  check(!controls.handle_event(outside), "a hidden overlay lets the touch through");
  controls.note_touch_input();
  check(controls.visible(), "touching restores the overlay");
}

std::vector<std::uint32_t> read_back(SDL_Renderer *renderer, int width, int height) {
  SDL_Surface *captured = SDL_RenderReadPixels(renderer, nullptr);
  if (captured == nullptr) {
    check(false, "the frame can be read back");
    return {};
  }
  SDL_Surface *converted = captured->format == SDL_PIXELFORMAT_ARGB8888
                               ? captured
                               : SDL_ConvertSurface(captured, SDL_PIXELFORMAT_ARGB8888);
  std::vector<std::uint32_t> pixels;
  if (converted != nullptr) {
    pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int row = 0; row < height; ++row) {
      const auto *source =
          static_cast<const unsigned char *>(converted->pixels) +
          static_cast<std::size_t>(row) * static_cast<std::size_t>(converted->pitch);
      const auto *row_pixels = reinterpret_cast<const std::uint32_t *>(source);
      for (int column = 0; column < width; ++column) {
        pixels[static_cast<std::size_t>(row) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(column)] = row_pixels[column];
      }
    }
  }
  if (converted != captured) {
    SDL_DestroySurface(converted);
  }
  SDL_DestroySurface(captured);
  return pixels;
}

std::vector<std::uint32_t> render_frame(touch_ui::Controls &controls, int width, int height) {
  SDL_Surface *surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
  check(surface != nullptr, "the capture surface exists");
  if (surface == nullptr) {
    return {};
  }
  SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(surface);
  check(renderer != nullptr, "the offscreen renderer exists");
  if (renderer == nullptr) {
    SDL_DestroySurface(surface);
    return {};
  }
  SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
  SDL_RenderClear(renderer);
  controls.present(renderer);
  const std::vector<std::uint32_t> pixels = read_back(renderer, width, height);
  SDL_DestroyRenderer(renderer);
  SDL_DestroySurface(surface);
  return pixels;
}

std::size_t drawn_pixels(const std::vector<std::uint32_t> &pixels) {
  std::size_t drawn = 0;
  for (const std::uint32_t pixel : pixels) {
    if ((pixel & 0x00FFFFFFU) != 0U) {
      ++drawn;
    }
  }
  return drawn;
}

void the_controls_are_drawn_into_the_frame() {
  touch_ui::Controls controls(test_config(), [](std::uint32_t, bool) {
  });
  touch_ui::Geometry geometry = phone_landscape();
  geometry.output_width = 960;
  geometry.output_height = 432;
  controls.set_geometry(geometry);

  const std::vector<std::uint32_t> before = render_frame(controls, 960, 432);
  const std::size_t controls_drawn = drawn_pixels(before);
  check(controls_drawn > 2000, "the controls cover a real part of the frame");

  // The same frame with the overlay hidden must be empty: the capture is
  // measuring the controls, not the renderer's clear colour.
  controls.set_enabled(false);
  const std::vector<std::uint32_t> hidden = render_frame(controls, 960, 432);
  check(drawn_pixels(hidden) == 0, "a hidden overlay draws nothing");
  controls.set_enabled(true);

  // Pressing a control changes what is drawn over that control.
  const touch_ui::Layout &layout = controls.layout();
  check(!layout.zones.empty(), "the layout has zones");
  if (!layout.zones.empty()) {
    const touch_ui::Zone &zone = layout.zones.front();
    SDL_Event press{};
    press.type = SDL_EVENT_FINGER_DOWN;
    press.tfinger.fingerID = 7;
    press.tfinger.x = (zone.bounds.left + zone.bounds.right) * 0.5F / 960.0F;
    press.tfinger.y = (zone.bounds.top + zone.bounds.bottom) * 0.5F / 432.0F;
    check(controls.handle_event(press), "the press is claimed");
    const std::vector<std::uint32_t> pressed = render_frame(controls, 960, 432);
    std::size_t changed = 0;
    for (std::size_t index = 0; index < before.size() && index < pressed.size(); ++index) {
      if (before[index] != pressed[index]) {
        ++changed;
      }
    }
    check(changed > 100, "pressing a control visibly changes it");
  }
}

} // namespace

// A full controller: d-pad, four face buttons, four shoulders, Select, Start
// and a menu button. Every control keeps its own region on landscape phones.
void a_full_controller_layout_does_not_overlap() {
  touch_ui::Config config;
  using touch_ui::Placement;
  const std::vector<std::pair<Placement, const char *>> placed = {
      {Placement::dpad_up, "direction_up"},
      {Placement::dpad_down, "direction_down"},
      {Placement::dpad_left, "direction_left"},
      {Placement::dpad_right, "direction_right"},
      {Placement::action_primary, "face_circle"},
      {Placement::action_secondary, "face_cross"},
      {Placement::action_tertiary, "face_square"},
      {Placement::action_quaternary, "face_triangle"},
      {Placement::shoulder_left, "shoulder_l1"},
      {Placement::shoulder_left_2, "shoulder_l2"},
      {Placement::shoulder_right, "shoulder_r1"},
      {Placement::shoulder_right_2, "shoulder_r2"},
      {Placement::menu_left, "select"},
      {Placement::menu_right, "start"},
      {Placement::top_centre, "pause"}};
  std::uint32_t id = 1;
  for (const auto &[placement, icon] : placed) {
    config.controls.push_back({id, placement, icon, true, 1U << (id - 1U)});
    ++id;
  }
  for (const auto &[width, height] :
       {std::pair{2400, 1080}, std::pair{1920, 1080}, std::pair{1280, 720}}) {
    const auto w = static_cast<float>(width);
    const auto h = static_cast<float>(height);
    const touch_ui::Layout layout =
        touch_ui::make_layout(config, {width, height, 1.0F, touch_ui::Rect{0.0F, 0.0F, w, h}});
    check(layout.visuals.size() == placed.size(), "every controller control draws once");
    for (std::size_t a = 0; a < layout.visuals.size(); ++a) {
      const touch_ui::Rect &first = layout.visuals[a].bounds;
      check(first.left >= 0.0F && first.top >= 0.0F && first.right <= w && first.bottom <= h,
            "a controller control stays on the surface");
      for (std::size_t b = a + 1; b < layout.visuals.size(); ++b) {
        const touch_ui::Rect &second = layout.visuals[b].bounds;
        const bool apart = first.right <= second.left || second.right <= first.left ||
                           first.bottom <= second.top || second.bottom <= first.top;
        check(apart, "two controller controls do not overlap");
      }
    }
  }
}

SDL_Event finger_at(SDL_EventType type, SDL_FingerID finger, float x, float y, std::uint64_t ms) {
  SDL_Event event{};
  event.type = type;
  event.tfinger.fingerID = finger;
  event.tfinger.timestamp = ms * 1'000'000U;
  event.tfinger.x = x / 2400.0F;
  event.tfinger.y = y / 1080.0F;
  return event;
}

void a_shooters_controls_stick_look_latch_and_move() {
  using touch_ui::Anchor;
  touch_ui::Config config;
  config.stick = touch_ui::Spot{Anchor::bottom_left, 1.7F, 1.6F, 2.7F};
  config.look = true;
  touch_ui::Control aim;
  aim.id = 1;
  aim.icon = "target";
  aim.actions = 1U;
  aim.spot = touch_ui::Spot{Anchor::bottom_right, 0.7F, 3.2F, 1.0F};
  aim.look = true;
  aim.latch = true;
  config.controls = {aim};
  std::uint32_t held = 0;
  touch_ui::Point stick;
  touch_ui::Point looked;
  touch_ui::Controls controls(config, [&](std::uint32_t action, bool down) {
    held = down ? held | action : held & ~action;
  });
  controls.set_stick_sink([&](touch_ui::Point deflection) {
    stick = deflection;
  });
  controls.set_look_sink([&](touch_ui::Point drag) {
    looked = {looked.x + drag.x, looked.y + drag.y};
  });
  controls.set_geometry(phone_landscape());

  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 1, 300.0F, 800.0F, 0));
  check(stick.x == 0.0F && stick.y == 0.0F, "the stick is centred where the finger lands");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_MOTION, 1, 1300.0F, 800.0F, 10));
  check(stick.x == 1.0F && stick.y == 0.0F, "a far push is a full one");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 2, 1500.0F, 300.0F, 20));
  controls.handle_event(finger_at(SDL_EVENT_FINGER_MOTION, 2, 1500.0F, 408.0F, 30));
  check(looked.y > 0.099F && looked.y < 0.101F && looked.x == 0.0F, "a drag in the open looks");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_UP, 2, 1500.0F, 408.0F, 40));
  controls.handle_event(finger_at(SDL_EVENT_FINGER_UP, 1, 1300.0F, 800.0F, 50));
  check(stick.x == 0.0F, "the stick centres when let go");

  const touch_ui::Rect at = controls.layout().visuals.front().bounds;
  const float x = (at.left + at.right) * 0.5F;
  const float y = (at.top + at.bottom) * 0.5F;
  const auto press = [&](std::uint64_t from, std::uint64_t to) {
    controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 3, x, y, from));
    const bool down = held != 0U;
    controls.handle_event(finger_at(SDL_EVENT_FINGER_UP, 3, x, y, to));
    return down;
  };
  check(press(100, 200) && held == 1U, "a tap latches");
  press(300, 400);
  check(held == 0U, "the next tap lets go");
  check(press(500, 1500) && held == 0U, "a hold lets go with the finger");

  touch_ui::Control edited;
  controls.begin_edit([&](const touch_ui::Control &control) {
    edited = control;
  });
  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 4, x, y, 2000));
  controls.handle_event(finger_at(SDL_EVENT_FINGER_MOTION, 4, 1300.0F, 300.0F, 2100));
  controls.handle_event(finger_at(SDL_EVENT_FINGER_UP, 4, 1300.0F, 300.0F, 2200));
  const touch_ui::Rect moved = controls.layout().visuals.front().bounds;
  check(held == 0U && edited.id == 1U &&
            std::abs((moved.left + moved.right) * 0.5F - 1300.0F) < 1.0F &&
            std::abs((moved.top + moved.bottom) * 0.5F - 300.0F) < 1.0F,
        "a control goes where it is dragged");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 5, 1300.0F, 300.0F, 2300));
  controls.handle_event(finger_at(SDL_EVENT_FINGER_UP, 5, 1300.0F, 300.0F, 2400));
  check(edited.hidden, "a tap takes it off");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 6, 1200.0F, 100.0F, 2500));
  check(!controls.editing(), "the check mark ends arranging");
  controls.handle_event(finger_at(SDL_EVENT_FINGER_DOWN, 7, 1300.0F, 300.0F, 2600));
  check(held == 0U, "a control taken off answers nothing");
}

int main() {
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "SDL could not start: %s\n", SDL_GetError());
    return 1;
  }
  layout_stays_inside_the_safe_area_and_scales_with_the_surface();
  a_diagonal_cell_asserts_both_directions();
  actions_are_reference_counted_across_two_fingers();
  a_thumb_slides_between_directions();
  withdrawing_a_control_leaves_the_other_fingers_alone();
  a_touch_outside_the_controls_is_not_a_game_click();
  a_full_controller_layout_does_not_overlap();
  the_controls_are_drawn_into_the_frame();
  a_shooters_controls_stick_look_latch_and_move();
  SDL_Quit();

  if (g_failures == 0) {
    std::fputs("all touch-ui tests passed\n", stdout);
    return 0;
  }
  std::fprintf(stderr, "%d failure(s)\n", g_failures);
  return 1;
}
