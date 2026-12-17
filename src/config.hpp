// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktoprules.hpp"

#include <string>
#include <toml++/toml.hpp>
#include <vector>

namespace undershell {

struct VisualizerConfig {
  std::string style = "bars";  // bars split dots segments wave ribbon curtain line frame radial orb spiral
  int bars = 64;
  double thickness = 0.58;
  double reflection = 0.1;
  int segments = 10;
  std::string grow = "up";       // up down center left right
  std::string shape = "rounded";  // rounded square
  std::string colorMode = "theme";  // theme gradient custom
  std::string color = "primary";    // palette role or #hex
  std::string color2 = "tertiary";
  double gain = 1.0;
  double smoothing = 0.5;
  bool peaks = false;
  bool mirror = false;
  bool idleWave = false;
  double spin = 0.0;   // degrees / s, polar looks
  double glow = 0.6;
  int fps = 60;
  double opacity = 1.0;
  std::string theme;  // local theme id ("" = global, "none" = native)

  // reads the visualizer keys of a [[widget]] table (missing keys keep defaults)
  static VisualizerConfig fromTable(const toml::table& t);
};

// The keys every widget shares; type-specific keys stay in `options` and are
// read by the widget itself (so adding a widget type never touches this file).
struct WidgetConfig {
  std::string id;
  std::string type = "visualizer";
  std::string output;  // connector name; empty = first output
  int x = 0, y = 0, width = 800, height = 240;  // logical px on the output
  // the output size the block was laid out on (anchor.hpp); 0 = not recorded yet
  // (the screen it is first shown on, which is then written to the block).
  // x, y, width, height and pin are in that space in the file; at runtime
  // (App's widgets) they are mapped to the actual output
  double spaceW = 0, spaceH = 0;
  bool enabled = true;
  bool depth = true;   // pass behind what stands in front in the wallpaper
  double rotation = 0;  // degrees, clockwise, about the box centre
  // perspective (geom.hpp): the box leans back in 3D and is seen in perspective
  double tiltX = 0, tiltY = 0;  // degrees: + top leans back / + right side leans back
  double skewX = 0;             // degrees: a parallelogram (+ top to the right)
  double perspective = 2.5;     // camera distance, in box sizes (smaller = stronger)
  // corner pin: the box's corners placed on four output points (top-left,
  // top-right, bottom-right, bottom-left), replacing tilt, skew and rotation
  bool pinned = false;
  double pin[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  // mesh warp (mesh.hpp): meshN x meshN output points, row by row from the
  // top-left, the box bent smoothly through them (or flat between them);
  // replaces tilt, skew, rotation and the corner pins
  static constexpr int kMeshMax = 5;
  bool meshed = false;
  int meshN = 3;
  bool meshSmooth = true;
  double mesh[2 * kMeshMax * kMeshMax] = {};
  double depthLevel = 0;  // own depth plane 1..100 (0: the plugin's mask)
  int layer = 0;          // stacking among widgets: higher is in front (then depth decides)
  // the editor's Layers panel: a name to show instead of the id, the group it
  // moves with, and whether it is shown at all (hidden: no surface, nothing
  // drawn or ticked) or can be picked on the desktop (locked)
  std::string name, group;
  bool hidden = false, locked = false;
  toml::table options;  // the whole [[widget]] table
};

// A layout saved on purpose (the editor's "Profiles" panel): [[widget]]
// blocks under a comment header, in saves/<id>.toml next to config.toml.
struct SavedLayout {
  std::string id, name, created, wallpaper;
  std::vector<WidgetConfig> widgets;
  std::string blocks;
};

// The screensaver ([screensaver]): after `idle` seconds without input, a
// look (a visualizer, the whole screen) and optionally a clock over black or
// the darkened wallpaper, on the overlay layer, until the next input.
struct ScreensaverConfig {
  double idle = 0;                   // seconds; 0: off
  std::string background = "black";  // black | wallpaper
  double dim = 0.6;                  // how much the wallpaper darkens (0..1)
  bool whilePlaying = false;         // also while music or a video plays (else it waits for the pause)
  std::string output;                // "" every screen, or one output's name
  toml::table look;                  // [screensaver.look]: a visualizer's keys (style = "none": no look)
  toml::table clock;                 // [screensaver.clock]: a clock's keys (face = "none", the default: no clock)
};

// The widgets the screensaver shows on a `w` x `h` output, bottom to top:
// the wallpaper (darkened), the look over the whole screen, the clock in the middle.
[[nodiscard]] std::vector<WidgetConfig> screensaverWidgets(const ScreensaverConfig& s, int w, int h);

struct Config {
  std::string path;
  std::vector<WidgetConfig> widgets;
  int gridSize = 16;
  bool profiles = true;  // a widget layout per wallpaper (profiles.cpp)
  std::string idle = "show";  // visualizers with nothing playing: show | hide | demo
  std::string language = "system";  // the editor's language: system | en | es (i18n.hpp)
  std::string theme;                // global local theme id from ~/.config/undershell/themes/<id> ("" = native)
  // the wallpaper when no Noctalia or Plasma says which (or over theirs)
  std::string wallpaper, wallpaperFill;
  bool depthModel = true;  // compute depth maps with undershell's model, once fetched (false: no depth)
  // the plane of widgets with depth_level 0 and the softness of every cut,
  // 0-100; negative: not set (Noctalia's wallpaper_depth values, else 30 / 8)
  double depthThreshold = -1, depthFeather = -1;
  // audio analysis
  double noiseReduction = 0.45;  // Ryoku's cava noise_reduction = 45
  bool monstercat = false;
  // performance profile (perf.hpp): auto | eco | balanced | high | ultra, and
  // what running on battery does to it: lower (one step) | eco | keep
  std::string performance = "auto";
  std::string onBattery = "lower";
  std::vector<std::string> wallpaperDirs;  // the gallery's picture folders (empty: guessed)
  ScreensaverConfig screensaver;
  std::vector<SceneRule> sceneRules;

  static std::string defaultPath();
  static Config load(const std::string& path);
  // Rewrites only the x/y/width/height lines of widget `id`, keeping the
  // rest of the file (comments, ordering) as the user wrote it.
  static bool saveGeometry(const std::string& path, const WidgetConfig& w);
  // Every edit finds its widget by id, so ids must be unique: renames repeats
  // ("visualizer" twice -> "visualizer", "visualizer-2") in place. Returns
  // how many it renamed.
  static int uniquifyIds(const std::string& path);
  // Every [[widget]] block of a config text, in order (a wallpaper profile).
  static std::string widgetBlocks(const std::string& text);
  // `text` with its [[widget]] blocks swapped for `blocks`; everything else
  // ([general], comments above it) is kept.
  static std::string replaceWidgetBlocks(const std::string& text, const std::string& blocks);
  // Files the widget layout in `path` under profile `fromKey` (in `dir`,
  // labelled `fromLabel`) and, when `toKey` has a saved layout, puts that one
  // in `path`. Returns 1 when a layout was restored, 0 when `toKey` had none
  // (the current layout stays), -1 when saving failed (nothing changed).
  static int switchProfile(const std::string& path, const std::string& dir, const std::string& fromKey,
                           const std::string& fromLabel, const std::string& toKey);
  // Saved layouts. writeSave returns the id (a new one unless `id` is given,
  // which overwrites that save keeping its name when `name` is empty).
  static std::vector<SavedLayout> listSaves(const std::string& dir);  // newest first
  static std::string writeSave(const std::string& dir, const std::string& name, const std::string& wallpaper,
                               const std::string& blocks, const std::string& id = "");
  static bool renameSave(const std::string& dir, const std::string& id, const std::string& name);
  static bool deleteSave(const std::string& dir, const std::string& id);
  // A block's text with its id and position replaced (duplicating a widget).
  // every [[widget]] block of `blocks` set to show on `output` (a layout
  // loaded on another monitor; its `space` maps it to that screen's size)
  static std::string moveToOutput(const std::string& blocks, const std::string& output);
  // the [[widget]] blocks one by one (each ending in a single newline)
  static std::vector<std::string> splitBlocks(const std::string& blocks);
  // sets a key of [general] (made if missing), keeping comments
  static bool setGeneral(const std::string& path, const std::string& key, const std::string& tomlValue);
  static std::string retargetBlock(const std::string& block, const std::string& id, int x, int y);
  // one [[widget]] block's text with `key = value` set (added if missing), or
  // the key's line(s) taken out (value "")
  static std::string setBlockKey(const std::string& block, const std::string& key, const std::string& tomlValue);
  // the id a block's text declares ("" if none)
  static std::string blockId(const std::string& block);
  // Sets `key = value` (value already TOML-formatted) inside widget `id`'s
  // block, adding the line if missing. Comments and layout are preserved.
  static bool setKey(const std::string& path, const std::string& id, const std::string& key, const std::string& tomlValue);
  // The full text of widget `id`'s [[widget]] block (with its header), or "".
  static std::string blockText(const std::string& path, const std::string& id);
  // Removes widget `id`'s block; returns its text through `removed`.
  static bool removeBlock(const std::string& path, const std::string& id, std::string* removed = nullptr);
  // Appends a block (as returned by blockText / defaultBlock).
  static bool appendBlock(const std::string& path, const std::string& block);
  // A commented starter block for a widget type.
  static std::string defaultBlock(const std::string& type, const std::string& id, const std::string& output, int x, int y,
                                  int w, int h, const std::string& look, int spaceW = 0, int spaceH = 0);
  // TOML text of a value (strings quoted), for undo records
  static std::string tomlText(const toml::node& n);
};

}  // namespace undershell
