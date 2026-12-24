// layout.cpp — pure placement of the controls inside the safe area.
//
// The unit comes from the surface rather than from a fraction of the whole
// screen, so a control keeps its physical size on a 20:9 phone and in a desktop
// window; it is then clamped so it is never a speck or a dinner plate. Direction
// controls tile a 3x3 grid: the four cardinal cells draw the arrow art and the
// corners are reachable, so a diagonal press walks and turns at once instead of
// needing a differently shaped hit test.
#include "touch_ui/touch_ui.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace touch_ui {
namespace {

constexpr float kUnitFraction = 0.17F;
constexpr float kMinUnit = 60.0F;
constexpr float kMaxUnit = 170.0F;
//: The ceiling for a surface of so many pixels that kMaxUnit would be a speck.
constexpr float kMaxUnitFraction = 0.13F;
//: A finger starts the stick in this part of the surface, from its lower left corner.
constexpr float kStickAreaWidth = 0.42F;
constexpr float kStickAreaHeight = 0.72F;
constexpr float kPauseScale = 0.9F;
//: The first shoulder sits this many units below the second.
constexpr float kShoulderStep = 1.05F;
//: Units between Select and Start.
constexpr float kMenuGap = 0.4F;
//: Corner cells have no control of their own; their zone ids start here.
constexpr std::uint32_t kCornerIdBase = 0x1000U;

bool is_direction(Placement placement) {
  return placement <= Placement::dpad_up_left;
}

struct Cell {
  int column;
  int row;
  Placement placement;
};

// The eight direction cells. A corner press asserts both directions it sits
// between; a cardinal press asserts only that direction.
constexpr std::array<Cell, 8> kDirectionCells = {{
    {0, 0, Placement::dpad_up_left},
    {1, 0, Placement::dpad_up},
    {2, 0, Placement::dpad_up_right},
    {0, 1, Placement::dpad_left},
    {2, 1, Placement::dpad_right},
    {0, 2, Placement::dpad_down_left},
    {1, 2, Placement::dpad_down},
    {2, 2, Placement::dpad_down_right},
}};

Placement cardinal_for_column(int column) {
  return column == 0 ? Placement::dpad_left : Placement::dpad_right;
}

Placement cardinal_for_row(int row) {
  return row == 0 ? Placement::dpad_up : Placement::dpad_down;
}

bool is_corner(const Cell &cell) {
  return cell.column != 1 && cell.row != 1;
}

Rect rect_at(float left, float top, float size) {
  return {left, top, left + size, top + size};
}

struct ActionSlot {
  float column;
  float row;
};

// The action buttons sit on a diamond a thumb sweeps across: primary at the
// outer right, secondary below, tertiary at the inner left, quaternary above.
ActionSlot action_slot(Placement placement) {
  switch (placement) {
  case Placement::action_primary:
    return {2.1F, 0.72F};
  case Placement::action_secondary:
    return {1.05F, 1.62F};
  case Placement::action_quaternary:
    return {1.05F, -0.18F};
  default:
    return {0.0F, 0.72F};
  }
}

// `spot` inside the thumb margin `inner`, kept on it whole.
Rect rect_of(const Spot &spot, const Rect &inner, float unit) {
  const float size = spot.size * unit;
  const bool left = spot.anchor == Anchor::bottom_left || spot.anchor == Anchor::top_left;
  const bool top = spot.anchor == Anchor::top_left || spot.anchor == Anchor::top_right;
  const float x = (left ? inner.left + spot.x * unit : inner.right - spot.x * unit) - size * 0.5F;
  const float y = (top ? inner.top + spot.y * unit : inner.bottom - spot.y * unit) - size * 0.5F;
  return rect_at(std::clamp(x, inner.left, std::max(inner.left, inner.right - size)),
                 std::clamp(y, inner.top, std::max(inner.top, inner.bottom - size)), size);
}

bool is_action(Placement placement) {
  return placement == Placement::action_primary || placement == Placement::action_secondary ||
         placement == Placement::action_tertiary || placement == Placement::action_quaternary;
}

} // namespace

Layout make_layout(const Config &config, const Geometry &geometry) {
  Layout layout;
  const float surface_width = static_cast<float>(std::max(1, geometry.output_width));
  const float surface_height = static_cast<float>(std::max(1, geometry.output_height));
  /* A stale or unset safe area must never push a control off the surface: the
   * layout clamps it to what is actually drawn. */
  Rect safe = geometry.safe;
  if (safe.width() <= 0.0F || safe.height() <= 0.0F) {
    safe = Rect{0.0F, 0.0F, surface_width, surface_height};
  }
  safe.left = std::clamp(safe.left, 0.0F, surface_width);
  safe.top = std::clamp(safe.top, 0.0F, surface_height);
  safe.right = std::clamp(safe.right, safe.left, surface_width);
  safe.bottom = std::clamp(safe.bottom, safe.top, surface_height);
  const float safe_width = std::max(1.0F, safe.width());
  const float safe_height = std::max(1.0F, safe.height());
  const float shorter = std::min(safe_width, safe_height);
  layout.unit = std::clamp(shorter * kUnitFraction, kMinUnit,
                           std::max(kMaxUnit, shorter * kMaxUnitFraction)) *
                std::max(0.1F, config.scale);
  const float unit = layout.unit;
  const float edge = std::max(16.0F, unit * std::max(0.0F, config.edge_fraction));

  const Rect inner{safe.left + edge, safe.top + edge, safe.right - edge, safe.bottom - edge};
  if (config.stick) {
    layout.stick = rect_of(*config.stick, inner, unit);
    layout.stick_area = Rect{0.0F, surface_height * (1.0F - kStickAreaHeight),
                             surface_width * kStickAreaWidth, surface_height};
  }

  const auto actions_for = [&config](Placement placement) {
    std::uint32_t actions = 0;
    for (const Control &control : config.controls) {
      if (!control.spot && control.placement == placement) {
        actions |= control.actions;
      }
    }
    return actions;
  };

  const float dpad_left = safe.left + edge;
  const float dpad_top = safe.bottom - edge - unit * 3.0F;
  for (const Cell &cell : kDirectionCells) {
    std::uint32_t actions = actions_for(cell.placement);
    if (is_corner(cell)) {
      actions |= actions_for(cardinal_for_column(cell.column));
      actions |= actions_for(cardinal_for_row(cell.row));
    }
    if (actions == 0) {
      continue;
    }
    /* A cardinal cell carries its control's own id, so pressed feedback in the
     * presentation matches the arrow drawn there. A corner cell is hit-only and
     * gets an id of its own. */
    const Control *owning = nullptr;
    for (const Control &control : config.controls) {
      if (!control.spot && control.placement == cell.placement) {
        owning = &control;
      }
    }
    const std::uint32_t id =
        owning != nullptr ? owning->id
                          : static_cast<std::uint32_t>(kCornerIdBase + cell.row * 3 + cell.column);
    const Rect bounds = rect_at(dpad_left + static_cast<float>(cell.column) * unit,
                                dpad_top + static_cast<float>(cell.row) * unit, unit);
    layout.zones.push_back(Zone{id, bounds, actions, true});
    layout.dpad = rect_at(dpad_left, dpad_top, unit * 3.0F);
  }

  const float buttons_width = unit * 3.2F;
  const float buttons_left = safe.right - edge - buttons_width;
  const float buttons_top = safe.bottom - edge - unit * 2.65F;
  for (const Control &control : config.controls) {
    Rect bounds{};
    if (control.spot) {
      bounds = rect_of(*control.spot, inner, unit);
      layout.zones.push_back(Zone{control.id, bounds, control.actions, false});
      layout.visuals.push_back(
          Visual{control.id, bounds, control.icon, control.disc, control.actions, control.hidden});
      continue;
    }
    if (is_direction(control.placement)) {
      // The arrow art is centred in the cell that names this placement; the cell
      // itself is already a hit region from the pass above.
      const auto cell = std::find_if(kDirectionCells.begin(), kDirectionCells.end(),
                                     [&control](const Cell &candidate) {
                                       return candidate.placement == control.placement;
                                     });
      const int column = cell == kDirectionCells.end() ? 1 : cell->column;
      const int row = cell == kDirectionCells.end() ? 1 : cell->row;
      bounds = rect_at(dpad_left + static_cast<float>(column) * unit,
                       dpad_top + static_cast<float>(row) * unit, unit);
      layout.visuals.push_back(
          Visual{control.id, bounds, control.icon, control.disc, control.actions});
      continue;
    }
    const float small = unit * kPauseScale;
    const float centre = (safe.left + safe.right) * 0.5F;
    switch (control.placement) {
    case Placement::top_right:
    case Placement::shoulder_right_2:
      bounds = rect_at(safe.right - edge - small, safe.top + edge, small);
      break;
    case Placement::top_left:
    case Placement::shoulder_left_2:
      bounds = rect_at(safe.left + edge, safe.top + edge, small);
      break;
    case Placement::shoulder_right:
      bounds = rect_at(safe.right - edge - small, safe.top + edge + unit * kShoulderStep, small);
      break;
    case Placement::shoulder_left:
      bounds = rect_at(safe.left + edge, safe.top + edge + unit * kShoulderStep, small);
      break;
    case Placement::top_centre:
      bounds = rect_at(centre - small * 0.5F, safe.top + edge, small);
      break;
    case Placement::menu_left:
      bounds = rect_at(centre - unit * kMenuGap * 0.5F - small, safe.bottom - edge - small, small);
      break;
    case Placement::menu_right:
      bounds = rect_at(centre + unit * kMenuGap * 0.5F, safe.bottom - edge - small, small);
      break;
    default: {
      const ActionSlot slot = action_slot(
          is_action(control.placement) ? control.placement : Placement::action_tertiary);
      bounds = rect_at(buttons_left + slot.column * unit, buttons_top + slot.row * unit, unit);
      break;
    }
    }
    layout.zones.push_back(Zone{control.id, bounds, control.actions, false});
    layout.visuals.push_back(
        Visual{control.id, bounds, control.icon, control.disc, control.actions, control.hidden});
  }

  return layout;
}

} // namespace touch_ui
