// touch_ui.h — in-game touch controls for native game ports.
//
// A port that ships on a phone needs on-screen controls. This owns the parts
// every such port shares: where the controls sit (from the window's safe area
// and display scale), which contact belongs to which control, and how they are
// drawn crisply at the output resolution. It never decides what an action
// means: the title supplies a bit for each control and receives transitions.
//
//   touch_ui::Controls controls(config, [&](std::uint32_t action, bool down) {
//     game_apply_action(action, down);
//   });
//   controls.set_geometry({output_width, output_height, scale, safe_area});
//   ...
//   if (controls.handle_event(&event)) continue;   // a claimed touch is not a tap
//   ...
//   controls.present(renderer);                     // over the presented frame
//
// A port that draws without an SDL_Renderer (SDL_GPU, its own UI renderer)
// implements Painter and calls present(painter) instead.
//
// Art comes from the shared port-assets touch-controls set: the SVG bytes are
// embedded at build time and rasterised at the size actually drawn, so the
// buttons stay sharp on any display instead of being upscaled from the game's
// low-resolution frame buffer.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

namespace touch_ui {

struct Rect {
  float left = 0.0F;
  float top = 0.0F;
  float right = 0.0F;
  float bottom = 0.0F;

  [[nodiscard]] float width() const {
    return right - left;
  }
  [[nodiscard]] float height() const {
    return bottom - top;
  }
};

struct Point {
  float x = 0.0F;
  float y = 0.0F;
};

// Where a control sits inside the safe area. Direction placements follow the
// convention every d-pad uses; the action placements are the three buttons a
// thumb rests on, and the two top corners are the reachable places for a
// control a thumb would otherwise cover (pause, and a view toggle).
enum class Placement : std::uint8_t {
  dpad_up,
  dpad_up_right,
  dpad_right,
  dpad_down_right,
  dpad_down,
  dpad_down_left,
  dpad_left,
  dpad_up_left,
  action_primary,
  action_secondary,
  action_tertiary,
  top_right,
  top_left,
  // The fourth face button, above the other three: a controller's diamond.
  action_quaternary,
  // Shoulder buttons down the top corners: the first under the second.
  shoulder_left,
  shoulder_left_2,
  shoulder_right,
  shoulder_right_2,
  // Select and Start, side by side at the bottom centre.
  menu_left,
  menu_right,
  top_centre,
};

// A place of the title's own, or the player's: the control's centre, in control
// units inwards from a corner of the safe area's thumb margin, and its size in units.
enum class Anchor : std::uint8_t { bottom_left, bottom_right, top_left, top_right };
struct Spot {
  Anchor anchor = Anchor::bottom_right;
  float x = 0.0F;
  float y = 0.0F;
  float size = 1.0F;
};

// One control the title asks for.
//   - `id` is the title's own identifier (any value; only uniqueness matters).
//   - `icon` names a glyph in port-assets' touch-controls set.
//   - `disc` draws a generated circular backing behind the glyph. The direction
//     glyphs carry their own button shape; the action glyphs are silhouettes.
//   - `actions` are the title's action bits this control asserts while held.
//   - `spot` places it instead of `placement`.
//   - `look`: the finger that holds it also drags the view (a Config with `look`).
//   - `latch`: a tap holds it until the next tap; a longer press lets go with the finger.
//   - `hidden`: the player took it off; only editing shows it.
struct Control {
  std::uint32_t id = 0;
  Placement placement = Placement::action_primary;
  std::string icon;
  bool disc = true;
  std::uint32_t actions = 0;
  std::optional<Spot> spot{};
  bool look = false;
  bool latch = false;
  bool hidden = false;
};

struct Config {
  std::vector<Control> controls;
  // An analog stick for the left thumb: it centres where the finger lands in the lower left of the
  // surface, and rests drawn here.
  std::optional<Spot> stick{};
  // A finger outside the controls and the stick drags the view instead of being a pointer.
  bool look = false;
  // The player's size for every control.
  float scale = 1.0F;
  // Extra space between a control and the safe-area edge, as a fraction of the
  // control unit. Zero keeps the default thumb margin.
  float edge_fraction = 0.32F;
};

// The geometry of the surface the controls are drawn into, in output pixels.
// `safe` excludes display cutouts and system bars; pass the whole output when
// the platform has none.
struct Geometry {
  int output_width = 0;
  int output_height = 0;
  float display_scale = 1.0F;
  Rect safe{};
};

// A control's hit region and drawn rectangle for one geometry.
struct Zone {
  std::uint32_t id = 0;
  Rect bounds{};
  std::uint32_t actions = 0;
  // One of the d-pad's cells: a finger steers through these without lifting.
  bool direction = false;
};

struct Visual {
  std::uint32_t id = 0;
  Rect bounds{};
  std::string icon;
  bool disc = true;
  std::uint32_t actions = 0;
  bool hidden = false;
};

struct Layout {
  std::vector<Zone> zones;
  std::vector<Visual> visuals;
  // The whole d-pad, its dead centre included; empty without direction controls.
  Rect dpad{};
  // The stick at rest, and where a finger starts it; empty without one.
  Rect stick{};
  Rect stick_area{};
  float unit = 0.0F;
};

// Pure geometry: the same inputs always give the same layout, which is what
// lets a test check that zones and visuals agree.
[[nodiscard]] Layout make_layout(const Config &config, const Geometry &geometry);

// Action transitions the title applies, always one action bit at a time (a
// diagonal is two transitions), and pointer positions it may use for
// drag gestures. `state` is 1 on press, 0 on release, -1 while moving.
using ActionSink = std::function<void(std::uint32_t action, bool down)>;
using PointerSink = std::function<void(Point position, int state)>;
// The stick's deflection, each axis -1..1, right and down positive; zero when let go.
using StickSink = std::function<void(Point deflection)>;
// How far a finger dragged the view, in heights of the surface, right and down positive.
using LookSink = std::function<void(Point drag)>;
// The player moved a control or took it off or put it back.
using EditSink = std::function<void(const Control &control)>;

// One corner of a drawn triangle, in output pixels. Colours are straight
// (not premultiplied) alpha; `uv` addresses the image the triangles sample.
struct Vertex {
  Point position{};
  float red = 1.0F;
  float green = 1.0F;
  float blue = 1.0F;
  float alpha = 1.0F;
  Point uv{};
};

// The surface the controls draw on. Images are uploaded once per glyph and
// size; a handle is the painter's own and never 0. Handles stay valid until
// release() or until the painter itself goes away.
class Painter {
public:
  Painter() = default;
  Painter(const Painter &) = delete;
  Painter &operator=(const Painter &) = delete;
  virtual ~Painter() = default;

  // A square RGBA32 image, `side` pixels each way, straight alpha.
  virtual std::uintptr_t upload(std::span<const std::uint8_t> rgba, int side) = 0;
  virtual void release(std::uintptr_t image) = 0;
  // Triangles blended over the frame; image 0 draws them untextured.
  virtual void draw(std::uintptr_t image, std::span<const Vertex> vertices,
                    std::span<const int> indices) = 0;
};

class Controls {
public:
  Controls(Config config, ActionSink actions);
  ~Controls();
  Controls(const Controls &) = delete;
  Controls &operator=(const Controls &) = delete;

  void set_pointer_sink(PointerSink sink);
  void set_stick_sink(StickSink sink);
  void set_look_sink(LookSink sink);
  // Another set of controls (a title change, the player's own places); lets go of everything held.
  void set_config(Config config);
  void set_scale(float scale);

  // The player arranges the controls: a drag moves one, a tap takes it off or puts it back, and the
  // check mark at the top ends it. Nothing reaches the title meanwhile. The d-pad and the stick
  // stay where they are.
  void begin_edit(EditSink sink);
  void end_edit();
  [[nodiscard]] bool editing() const;
  void set_geometry(const Geometry &geometry);
  [[nodiscard]] const Layout &layout() const;

  // True when the event belonged to the controls. A touch that begins inside a
  // control is claimed by it: the same finger can never also reach the game as
  // a tap, and a drag that leaves the button keeps feeding that control.
  // A finger that lands on the d-pad steers until it lifts: sliding changes the
  // direction, the dead centre keeps the last one, and off the pad its angle
  // from the centre decides. It never becomes a button, nor a button's finger a
  // direction.
  bool handle_event(const SDL_Event &event);

  // Actions the controls must not offer: a scheme that has no such input, or a
  // screen where the action does nothing. A finger on a control that stays
  // offered keeps its hold when the set changes.
  void set_unavailable_actions(std::uint32_t actions);

  // Overlay visibility. Disabled controls neither draw nor consume input; the
  // title keeps the setting, the module only obeys it.
  void set_enabled(bool enabled);
  [[nodiscard]] bool enabled() const;

  // Presentation policy: the overlay steps aside while a physical controller is
  // being used and returns on the next touch.
  void note_controller_input();
  void note_touch_input();
  [[nodiscard]] bool visible() const;

  // Release every held action and drop any claimed pointer (focus loss, pause).
  void cancel();

  // Draw over the presented frame at the output resolution. One Controls
  // draws through one painter; a glyph made for another painter is replaced.
  void present(Painter &painter);
  void present(SDL_Renderer *renderer);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace touch_ui
