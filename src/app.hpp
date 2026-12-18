// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "anchor.hpp"
#include "audio.hpp"
#include "colorpick.hpp"
#include "config.hpp"
#include "depth.hpp"
#include "depthgen.hpp"
#include "filepicker.hpp"
#include "focus.hpp"
#include "geom.hpp"
#include "i18n.hpp"
#include "ipc.hpp"
#include "jobs.hpp"
#include "media.hpp"
#include "weatherfeed.hpp"
#include "noctalia.hpp"
#include "overlay.hpp"
#include "perf.hpp"
#include "wallgallery.hpp"
#include "schema.hpp"
#include "canvas.hpp"
#include "text.hpp"
#include "wallkind.hpp"
#include "windowfeed.hpp"
#include "widget.hpp"

#include <EGL/egl.h>
#include <functional>
#include <GLES3/gl3.h>
#include <map>
#include <filesystem>
#include <set>
#include <memory>
#include <string>
#include <vector>

struct wl_display;
struct wl_registry;
struct wl_compositor;
struct wl_output;
struct wl_seat;
struct wl_pointer;
struct wl_keyboard;
struct xkb_context;
struct xkb_keymap;
struct xkb_state;
struct wl_shm;
struct wl_surface;
struct wl_callback;
struct wl_egl_window;
struct wl_cursor_theme;
struct zwlr_layer_shell_v1;
struct zxdg_output_manager_v1;
struct zxdg_output_v1;
struct wp_viewporter;
struct ext_idle_notifier_v1;
struct ext_idle_notification_v1;
struct zwp_relative_pointer_manager_v1;
struct zwp_relative_pointer_v1;
struct wp_viewport;
struct wp_fractional_scale_manager_v1;
struct wp_fractional_scale_v1;
struct zwlr_layer_surface_v1;
struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;

namespace undershell {


struct Output {
  wl_output* wl = nullptr;
  uint32_t global = 0;
  std::string name;
  int modeW = 0, modeH = 0, scale = 1;
  // the size surfaces and pointers live in, from xdg-output: under a
  // fractional scale (1366x768 at 0.98 is 1393x783) mode / scale is wrong
  zxdg_output_v1* xdg = nullptr;
  int logW = 0, logH = 0;
  int logX = 0, logY = 0;  // where it sits in the layout (xdg-output), logical px
  [[nodiscard]] float logicalW() const { return logW > 0 ? static_cast<float>(logW) : static_cast<float>(modeW) / scale; }
  [[nodiscard]] float logicalH() const { return logH > 0 ? static_cast<float>(logH) : static_cast<float>(modeH) / scale; }
};

struct Widget {
  WidgetConfig cfg;  // geometry mapped to the output (anchor.hpp)
  SpaceMap toScreen;  // the block's space -> this output, through the wallpaper
  std::unique_ptr<WidgetImpl> impl;
  Output* output = nullptr;
  wl_surface* surface = nullptr;
  zwlr_layer_surface_v1* layer = nullptr;
  // without layer-shell (GNOME): a window the GNOME Shell extension puts on the desktop
  xdg_surface* xsurf = nullptr;
  xdg_toplevel* top = nullptr;
  wl_egl_window* eglWindow = nullptr;
  EGLSurface eglSurface = EGL_NO_SURFACE;
  wl_callback* frameCb = nullptr;
  int w = 0, h = 0;  // current logical size
  // the buffer behind it: scale is device px per logical px, fractional when
  // the compositor offers fractional-scale + viewporter (else the output's)
  float scale = 1;
  int bufW = 0, bufH = 0;
  wp_viewport* viewport = nullptr;
  wp_fractional_scale_v1* fraction = nullptr;
  bool configured = false;
  bool needsRender = true;
  bool drewEmpty = false;
  bool surfaceFullscreen = false;  // how the current surface was created
  int idleState = 0;               // 0 normal, 1 hidden, 2 demo (nothing playing)
  double lastTick = 0, lastRender = 0;
  double wakeAt = 0;  // when it must redraw though nothing moves (a clock's next minute), fixed at its last tick
  bool hovered = false;
  // the surface position pointer events are currently relative to: updated
  // only once the compositor has processed our margin change (wl_display.sync)
  int appliedX = 0, appliedY = 0;      // last margin requested via set_margin
  int compositorX = 0, compositorY = 0;  // last margin confirmed by wl_display_sync
  int pendingX = 0, pendingY = 0;      // margin of the in-flight moveSync
  bool moveDirty = false;              // newer position queued while moveSync is in flight
  wl_callback* moveSync = nullptr;
  std::vector<Rect> inputRects;  // last input region set (widget px)
  // off-screen target of a turned widget (its own box, at buffer scale)
  GLuint rtFbo = 0, rtTex = 0;
  int rtW = 0, rtH = 0;
  uint64_t frames = 0;
  uint64_t framesAtMark = 0;
  double markAt = 0;
  double fpsMeasured = 0;
  double frameAskedAt = 0;  // when the pending frame callback was asked for
  // performance (perf.hpp): GPU time of its frames, smoothed and scaled to a
  // full-resolution buffer; a costly widget draws at the profile's
  // renderScale (needs a viewport), everything else at full resolution
  double gpuMs = 0;
  bool heavy = false;
  float renderScale = 1;
  GLuint gpuQuery[3] = {};
  bool gpuPending[3] = {};
  float gpuQueryScale[3] = {1, 1, 1};
  // a screensaver's surface (screensaver.cpp): on the overlay layer, taking the
  // pointer everywhere, cleared to `clear` before drawing
  bool saver = false;
  Color clear{0, 0, 0, 0};
};

// The editor's fullscreen input/canvas surface (overlay layer, one per output).
struct EditSurface {
  Output* output = nullptr;
  wl_surface* surface = nullptr;
  zwlr_layer_surface_v1* layer = nullptr;
  xdg_surface* xsurf = nullptr;  // without layer-shell: a window over the whole output
  xdg_toplevel* top = nullptr;
  wl_egl_window* eglWindow = nullptr;
  EGLSurface eglSurface = EGL_NO_SURFACE;
  wl_callback* frameCb = nullptr;
  int w = 0, h = 0;
  float scale = 1;
  int bufW = 0, bufH = 0;
  wp_viewport* viewport = nullptr;
  wp_fractional_scale_v1* fraction = nullptr;
  bool configured = false;
  bool needsRender = true;
};

class App {
public:
  struct UiControl;
  App();
  ~App();
  int run();

  // wayland callbacks (public for the C listener trampolines)
  void onGlobal(wl_registry* reg, uint32_t name, const char* iface, uint32_t version);
  void onGlobalRemove(uint32_t name);
  void onLayerConfigure(Widget* w, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t width, uint32_t height);
  void onLayerClosed(Widget* w);
  void onFrameDone(Widget* w);
  void onMoveSynced(Widget* w);
  void onPointerEnter(wl_surface* s, uint32_t serial, double x, double y);
  void onPointerLeave(wl_surface* s);
  void onPointerMotion(double x, double y);
  void onRelativeMotion(double dx, double dy);
  void onPointerButton(uint32_t serial, uint32_t button, uint32_t state);
  void onOutputDone(Output* o);
  void onMoveApplied(Widget* w, int x, int y);
  void onEditConfigure(EditSurface* e, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t width, uint32_t height);
  // without layer-shell (xdg_toplevel windows, placed by the GNOME Shell extension)
  void onToplevelConfigure(Widget* w, xdg_surface* s, uint32_t serial);
  void onEditToplevelConfigure(EditSurface* e, xdg_surface* s, uint32_t serial);
  [[nodiscard]] bool toplevels() const { return !m_layerShell && m_wmBase; }
  [[nodiscard]] std::string toplevelTitle(const Widget& w) const;
  void onEditFrameDone(EditSurface* e);
  void onKey(uint32_t key, uint32_t state);
  void onScroll(double value);
  void onKeymap(int fd, uint32_t size);
  void onModifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group);
  void onRepeatInfo(int32_t rate, int32_t delay);
  void onKeyboardLeave();
  void setupSeat(wl_seat* seat, uint32_t caps);
  void ensureRelPointer();

  Output* outputByWl(wl_output* o);

private:
  bool initWayland();
  bool initEgl();
  void loadConfig();
  // the screensaver (screensaver.cpp)
  void updateSaver(double now);   // each turn of the loop: the idle notice, starting and stopping
  void startSaver(bool manual);
  void stopSaver();
  [[nodiscard]] bool saverPointer(PointerEvent::Type type, wl_surface* s);  // true: the event was the screensaver's
  [[nodiscard]] std::string saverStatus() const;
  void refreshNoctalia();
  void requestAccents();  // the wallpaper accents clocks asked for, worked out off the main loop
  void noctaliaChanged();  // the wallpaper, palette or fill moved: retint, re-mask, re-anchor
  // the palette a widget is drawn with: the theme's, or with colors_from =
  // "cover" the playing album's scheme over it (once one is worked out)
  [[nodiscard]] const NoctaliaState& paletteFor(const Widget& w) const;
  [[nodiscard]] static bool followsCover(const Widget& w);
  void rebuildCoverPalette();  // the theme or the album's scheme changed
  void syncScreens();      // tells the wallpaper source the screens' sizes
  void updateDepth();
  // moving wallpapers (wallkind.hpp): scenes lock depth; videos support
  // reference depth by default and optional dynamic tracks (.usvd)
  void checkWallpaperKind(bool raiseAfter = false);
  void setMotion(bool scene, bool video = false);
  [[nodiscard]] bool depthLocked() const;
  [[nodiscard]] bool hasVideoWallpaper() const { return m_videoWall; }
  [[nodiscard]] std::string currentVideoWallpaper(const Output* preferred = nullptr) const;
  // wallpaper profiles (profiles.cpp)
  void checkProfile();
  std::string profileDir() const;
  std::string profileKeyFor(const std::string& wallpaper);
  std::string profileWallpaper() const;
  std::string profileStatus() const;
  // saved layouts (saves.cpp)
  std::string savesDir() const;
  void refreshSaves();
  std::string saveLayout(const std::string& name);  // "" = "Profile N"
  bool overwriteSave(const std::string& id);
  bool deleteSave(const std::string& id);
  // A saved layout. With `output` it goes onto that monitor ("all": a copy
  // on each) and only that monitor's widgets are replaced; without, it
  // replaces the whole layout as saved.
  bool loadSave(const std::string& id, const std::string& output = {});
  // the monitor a widget block shows on (its own if present, else the first)
  [[nodiscard]] std::string blockOutput(const std::string& block) const;
  bool replaceLayout(const std::string& blocks, bool record);
  std::string startSceneBundle(bool importing, const std::string& path);
  void chooseSceneBundle(bool importing);
  void openGuide(int tab = -1);
  void layoutGuide(float W, float H);
  void drawGuide(Canvas& cv, const EditSurface& e, Color plate, Color raised, Color line, Color ink, Color dim,
                 Color accent, Color onAccent, bool es);
  bool guideKey(uint32_t key);
  void openScenes(int tab = 0);
  void layoutScenes(const Rect& anchor);
  bool sceneAction(const UiControl& control);
  bool sceneKey(uint32_t key);
  bool sceneNavigate(uint32_t key, bool backwards);
  bool panelNavigate(uint32_t key, bool shift, bool ctrl);
  void cycleFocusRegion(bool backwards);
  void saveSceneDraft();
  std::string sceneControlText(const UiControl& control) const;
  int m_sceneTab = 0, m_sceneRule = -1, m_sceneScroll = 0, m_sceneVisibleRows = 1;
  int m_sceneKeyboard = -1;
  std::optional<SceneRule> m_sceneDraft;
  std::vector<SceneRule> m_sceneOriginal;
  std::string m_sceneField, m_sceneBuffer, m_sceneNotice;
  bool m_scenePickingProfile = false;
  bool m_sceneDelete = false, m_sceneAnimationInspector = false;
  bool m_sceneBundleBusy = false;
  std::string m_sceneBundleStatus;
  std::string savesJson();
  bool textKey(uint32_t key);  // typing a save's name
  bool fontKey(uint32_t key);  // typing in the font picker's search
  std::vector<std::string> filteredFonts() const;
  // the depth brush (depthpaint.cpp)
  float previewPlane() const;
  bool paintMap(const Output* o, double x, double y, double& fx, double& fy, double& fr);
  void paintDab(double x, double y);
  void paintBegin(double x, double y);
  void paintMove(double x, double y);
  void paintEnd();
  void paintUndo();
  // effect masks: ready to paint (allocated, its texture made), and a box
  // of `sel` (a stroke or selection) laid on the channel from m_maskBefore
  bool maskReady(DepthMask& m, const std::string& output);
  void maskApply(DepthMask& m, const std::vector<float>& sel, PixelBox box);
  void maskRemember(DepthMask& m, PixelBox box);
  void paintClear();
  void setPaintMode(bool on);
  void paintWorld(const Output* o, double sx, double sy, double& wx, double& wy) const;  // screen -> wallpaper view
  void paintScreen(const Output* o, double wx, double wy, double& sx, double& sy) const;
  void paintZoom(double factor, double sx, double sy);  // about a screen point
  void clampPaintView(const Output* o);
  void applySelection(DepthMask& m, std::vector<float>& mask, PixelBox box, float matchValue);
  void wandAt(double wx, double wy);
  void lassoClick(double sx, double sy);
  void lassoClose();
  bool fieldAt(const Output* o, double wx, double wy, int& fx, int& fy);
  void commitRename();
  void syncWidgets();
  void createSurface(Widget& w);
  void destroySurface(Widget& w);
  void placeLayer(Widget& w);
  void commitRoamingOffset(Widget& w);  // layer size + margin from the (turned) box
  void restack(bool force = false);  // surfaces in stacking order: nearer widgets on top
  void applyInputRegion(Widget& w);
  void render(Widget& w);
  void setEditMode(bool on);
  void createEditSurface(Output* o);
  void destroyEditSurface(EditSurface& e);
  void renderEdit(EditSurface& e);
  EditSurface* editBySurface(wl_surface* s);
  Widget* widgetAt(const Output* o, double x, double y);
  void markEditDirty();
  // editor internals (editor.cpp)
public:
  struct EditOp {
    std::string id{};
    int x = 0, y = 0, w = 0, h = 0;
    std::string style{};
    std::string kind = "geom";  // geom | prop | add | remove | layout
    std::string key{}, value{};     // prop: the key and its TOML value before
    std::string block{};            // add/remove: the widget's block text
  };
  EditOp snapshot(const Widget& w) const;
  void pushUndo(const Widget& w, const char* kind);
  void applyOp(const EditOp& op);
  void undo();
  void redo();
  void applyEditOp(const EditOp& op, bool undoing);
  [[nodiscard]] EditOp inverseOf(const EditOp& op) const;
  void nudge(int dx, int dy, bool resize);
  bool keyAction(uint32_t key);
  [[nodiscard]] bool modActive(const char* name) const;
  Widget* target();
  void cycleSelection(int step);
  void snapBox(const Widget& w, int& x, int& y, int& width, int& height, bool moving, int corner = 3);
  void setStyle(Widget& w, const std::string& look);
  void editorTick(double now);
  void validateEditPointers();
  bool widgetPointer(PointerEvent::Type type, wl_surface* s, double x, double y, uint32_t button);
  void updateInputRegion(Widget& w);
  void drawEditorText(EditSurface& e);
  // inspector + gallery (inspector.cpp)
  struct UiControl {
    enum Type { Prev, Next, Slider, Toggle, Swatch, Duplicate, Delete, Plus, GalleryItem, Panel, Undo, Redo, Magnet, Grid, Help,
                Done, Chip, Saves, SaveNew, SaveLoad, SaveOverwrite, SaveRename, SaveDelete, SaveRow, SceneBundle, SceneAction, Paint, PaintTool,
                PaintSize, PaintSmart, PaintUndo, PaintClear, PaintSelect, PaintZoomIn, PaintZoomOut, PaintZoomReset, PaintTarget, Walls, WallTab, WallItem,
                ElemExpand, ElemShow, ElemUp, ElemDown, FontPick, FontItem, FontClose, TextField, ScrollBar, PanelGrab, Language, Perf, Collapse, Action, FileRemove,
                ColorMore, ColorClose, ColorSV, ColorHue, ColorHex, ColorDrop, ColorPreset, Layers, LayerRow, LayerEye,
                LayerLock, LayerFold, LayerGroup, LayerUngroup, LayerUp, LayerDown, AddPick,
                CleanView, PanelResize, SectionToggle, NumberEdit, AlignBtn,
                Guide, GuideTab, GuideWidget, GuideNav, GuideClose, GuideOpenHelp } type = Panel;
    Rect r;       // output coordinates
    int prop = -1;
    std::string value{};  // swatch colour / gallery type
  };

private:
  void layoutUi(const EditSurface& e);
  // m_ui is laid out for whichever editor surface drew last; with several
  // monitors, lay it out again for the one under the pointer before hit-testing
  void uiFor(const EditSurface* e) {
    if (e && m_uiOutput != e->output) layoutUi(*e);
  }
  void layoutGallery(float W, float H);
  void drawUi(EditSurface& e);
  int uiHit(double x, double y) const;
  bool uiPress(int index, double x);
  void uiDrag(double x);
  bool uiScroll(double x, double y, int step);
  void setProp(Widget& w, const std::string& key, const std::string& tomlValue);
  // the TV's files: the desktop's chooser adds to tv_files (inspector.cpp)
  // the TV's files: the desktop's chooser adds to tv_files; key "file": the
  // image widget's one picture
  void pickFiles(Widget& w, bool folders, const std::string& key = "tv_files");
  void setEditorAside(bool aside);  // under the windows while a dialog is open
  void applyProp(Widget& w, const std::string& key, const std::string& tomlValue);
  // stores an option in the widget and the file without an undo step (a
  // value that follows from another change, like a mesh turning custom)
  void setQuietly(Widget& w, const std::string& key, const std::string& tomlValue);
  std::string addWidget(const std::string& type, const std::string& look, int x, int y, bool record);
  bool removeWidget(Widget& w);
  void duplicateWidget(Widget& w);
  void moveWidget(Widget& w, int x, int y);
  void resizeWidget(Widget& w, int width, int height);
  bool inRotateHandle(const Widget& w, double x, double y) const;
  int pinAt(const Widget& w, double x, double y) const;  // a pinned widget's corner under the pointer
  void commitPin(Widget& w);                            // store the points (one undo step) and fit the box
  // the mesh laid again on its corners in a preset shape (flat: reset)
  void reshapeMesh(Widget& w, const std::string& preset, double amount, int gridSize = 0);
  void setRotation(Widget& w, double degrees);  // live, not persisted
  void clampToOutput(WidgetConfig& c, const Output* o) const;
  // wallpaper anchoring (anchor.hpp): the map for a block on an output, and
  // a runtime box back to the block's space for writing
  SpaceMap spaceMapFor(const WidgetConfig& c, const Output* o);
  [[nodiscard]] static WidgetConfig toStored(const Widget& w) {
    WidgetConfig c = w.cfg;
    mapWidget(c, w.toScreen.inverse());
    return c;
  }
  std::map<std::string, std::pair<int, int>> m_imageSizes;  // wallpaper -> size (0: not an image)
  int m_saveRows = 5;  // saved-layout rows that fit the screen
  std::string m_anchorKey;  // what the maps were made from (fill mode + wallpapers)
  std::string anchorKey() const;
  void persist(Widget& w);
  void setCursor(const char* name);
  Widget* widgetBySurface(wl_surface* s);
  int computeTimeout();
  AudioFrame audioFrame(const Widget* w = nullptr);
  std::string idleModeOf(const Widget& w) const;  // show | hide | demo
  void updateIdle(double now);
  void updateFocus(double now);
  void updateDesktopRules(double now);
  bool rulesWantMedia() const;
  bool rulesWantWorkspaces() const;
  std::string sceneRulesCommand(const std::string& args);
  bool m_rulesPaused = false, m_ruleActive = false, m_ruleDirty = true;
  bool m_ruleBattery = false, m_rulePlaying = false, m_ruleFocus = false;
  double m_ruleCheckAt = 0;
  std::string m_ruleProfile, m_ruleWallpaper, m_ruleRequestedProfile, m_ruleRequestedWallpaper;
  std::vector<WidgetConfig> m_ruleWidgets;
  std::string focusCommand(const std::string& args);
  FocusTimer m_focus;
  std::string m_focusText;
  // performance profiles: once a second, the governor, the battery and which
  // widgets are costly; the frame rate a widget is drawn at; whether anything
  // shown needs the audio analysis right now
  void updatePerf(double now);
  void applyPerfLevel(PerfLevel level, const std::string& reason);
  [[nodiscard]] int fpsOf(const Widget& w) const;
  [[nodiscard]] bool audioWanted(double now) const;
  void beginGpuTiming(Widget& w);
  void collectGpuTiming(Widget& w);
  std::string perfStatus() const;
  // the program that draws the wallpaper now, as wallset.hpp names it
  [[nodiscard]] std::string wallpaperSetter() const;
  std::string setWallpaper(const std::string& args);
  void handleInotify();
  std::string handleCommand(const std::string& cmd);
  std::vector<std::string> outputNames() const;

  wl_display* m_display = nullptr;
  wl_registry* m_registry = nullptr;
  wl_compositor* m_compositor = nullptr;
  zwlr_layer_shell_v1* m_layerShell = nullptr;
  xdg_wm_base* m_wmBase = nullptr;
  bool m_noHost = false;  // no layer-shell and not started by the GNOME extension: nothing to do
  zxdg_output_manager_v1* m_xdgOutputs = nullptr;
  wp_viewporter* m_viewporter = nullptr;
  wp_fractional_scale_manager_v1* m_fractional = nullptr;
  [[nodiscard]] bool fractional() const { return m_viewporter && m_fractional; }
  float initialScale(const Output* o) const;
  template <class S> void sizeBuffer(S& s, int nw, int nh);
public:
  void onPreferredScale(Widget* w, EditSurface* e, float scale);
private:
  void watchLogicalSize(Output* o);
  wl_shm* m_shm = nullptr;
  wl_seat* m_seat = nullptr;
  ext_idle_notifier_v1* m_idleNotifier = nullptr;
  ext_idle_notification_v1* m_idleNote = nullptr;
  double m_idleNoteFor = 0;         // the timeout it was made with (s)
  bool m_userIdle = false;          // the compositor said idle and not yet resumed
  ext_idle_notification_v1* m_awayNote = nullptr;  // 90 s without input: the pets notice you are away
  bool m_userAway = false;
  bool m_saverStop = false;         // input came: take it down at the next turn
  bool m_saverHover = false;        // the pointer is over one of its surfaces
  double m_saverSince = 0;
  std::vector<std::unique_ptr<Widget>> m_saver;  // its widgets on every screen, while it shows
  WindowFeed m_windowFeed;    // the windows, for widgets that walk on them (umbriel)
  SkwdEvents m_skwd;          // skwd's (or undershell-wall's) wallpaper changes, as they happen
  bool m_skwdHere = false;    // either is installed: worth connecting to
  wl_pointer* m_pointer = nullptr;
  zwp_relative_pointer_manager_v1* m_relPointerMgr = nullptr;
  zwp_relative_pointer_v1* m_relPointer = nullptr;
  wl_keyboard* m_keyboard = nullptr;
  wl_cursor_theme* m_cursorTheme = nullptr;
  wl_surface* m_cursorSurface = nullptr;
  uint32_t m_pointerSerial = 0;
  std::vector<std::unique_ptr<Output>> m_outputs;

  EGLDisplay m_egl = EGL_NO_DISPLAY;
  EGLConfig m_eglConfig = nullptr;
  EGLContext m_eglContext = EGL_NO_CONTEXT;

  std::string m_configPath;
  Config m_config;
  std::vector<std::unique_ptr<Widget>> m_widgets;
  Audio m_audio;
  Jobs m_jobs{2};
  // the wallpaper source and its palette run commands that can take seconds
  // (`noctalia theme`): one at a time, on a thread of their own
  Jobs m_sourceJobs{1};
  // depth model download / ONNX helper runs on its own thread so long builds never stall covers/lyrics/weather
  Jobs m_depthJobs{1};
  bool m_sourceBusy = false, m_sourceAgain = false;
  MediaService m_media{m_jobs};
  WeatherService m_weather{m_jobs};
  uint64_t m_weatherGen = 0;
  uint64_t m_mediaGen = 0;
  NoctaliaState m_coverState;                    // the theme with the album's roles laid over it
  std::map<std::string, Color> m_coverPalette;  // the album's scheme it was made from (empty: none yet)
  Widget* m_hoverWidget = nullptr;  // widget surface under the pointer (not editing)
  bool m_audioOk = false;
  Noctalia m_noctalia;
  DepthMasks m_depth;
  DconfWatch m_dconf;  // GNOME's settings changing (wallpaper, accent)
  DepthGen m_depthGen;  // depth from undershell's own model (no plugin)
  [[nodiscard]] bool depthOn() const;
  [[nodiscard]] std::string depthModelStatus() const;
  // [general] depth_threshold / depth_feather, as 0-1
  [[nodiscard]] double depthThreshold() const;
  [[nodiscard]] double depthFeather() const;
  // the wallpapers with a layout of their own get their depth map ahead of time
  void queueLayoutDepths();
  // once: [general] takes the wallpaper_depth plugin's threshold and feather
  void adoptPluginDepthSettings();
  std::filesystem::file_time_type m_profilesSeen{};
  MaskPass m_maskPass;
  RotatedBlit m_blit;
  PerspectiveBlit m_warpBlit;
  MeshBlit m_meshBlit;
  TextRenderer m_text;
  OverlayPass m_overlay;
  IpcServer m_ipc;
  int m_inotify = -1, m_widgetInotify = -1;
  int m_wdConfig = -1, m_wdNoctState = -1, m_wdNoctConfig = -1, m_wdPlasma = -1;
  struct WidgetFileWatch {
    std::set<std::filesystem::path> directories;
    std::map<std::string, std::set<std::filesystem::path>> children;
  };
  std::set<std::filesystem::path> m_fileDirs;
  std::map<int, WidgetFileWatch> m_wdFiles;
  double m_reloadConfigAt = 0, m_refreshNoctAt = 0, m_refreshDepthAt = 0, m_noctRetryAt = 0;
  double m_depthTick = 0;  // redraws the editor's download progress
  double m_sourcePollAt = 0;  // asks a shell or wallpaper tool again (polls())
  std::vector<int> m_wdSource;  // the source's own directories (watchDirs())
  std::vector<std::string> m_sourceDirs;
  void syncSourceWatches();

  std::vector<const Widget*> m_mapped;    // widget surfaces, bottom to top, in the order they were made
  bool m_motion = false;          // a video or scene is on screen (moving wallpaper)
  bool m_sceneMotion = false;     // a Wallpaper Engine scene is on screen: depth off and locked
  bool m_videoWall = false;       // a video wallpaper is on screen
  std::map<std::string, bool> m_videoPaused;  // output -> paused (from undershell-wall/skwd)
  bool m_motionCheckBusy = false, m_motionCheckAgain = false, m_raiseAfterMotionCheck = false;
  std::string m_profileKey, m_profileWall;  // the wallpaper config.toml's layout belongs to
  bool m_edit = false;
  std::vector<std::unique_ptr<EditSurface>> m_editSurfaces;
  EditSurface* m_pointerEdit = nullptr;  // editor surface under the pointer
  Widget* m_pointerWidget = nullptr;     // widget hovered / being dragged
  double m_px = 0, m_py = 0;             // pointer, output/local coordinates
  double m_outPx = 0, m_outPy = 0;       // pointer, output coordinates on widget surface
  enum class Drag { None, Move, Resize, Slider, Rotate, Panel, PanelResize, Pin, Layer, GroupResize, GroupRotate, Scroll, BoxSelect } m_drag = Drag::None;
  // a panel's scroll bar (by panel: the controls are laid out again every
  // frame): its track, how much there is, how much shows, where it is
  struct ScrollInfo {
    Rect track;
    float total = 0, visible = 0, pos = 0;
  };
  std::map<std::string, ScrollInfo> m_scrollInfo;
  // the toolbar: top or bottom per output (it steps aside from widgets), and
  // the band left for the panels this frame
  std::map<std::string, bool> m_barBottom;
  float m_barY = 50, m_areaTop = 110, m_areaBottom = 0, m_areaLeft = 12, m_areaRight = 0;
  int m_barSide = 0;        // where the user stood the toolbar up: -1 left, 1 right, 0 a row
  bool m_placesLoaded = false;
  void loadPanelPlaces();   // where the user left the toolbar and the panels (kept between sessions)
  void savePanelPlaces() const;
  bool m_barBelow = false;  // a row in the screen's lower half: popovers open above it
  Rect m_barRect;
  std::string m_scrollDrag;      // the panel whose bar is being dragged
  float m_scrollGrab = 0;        // where on the thumb it was taken
  void addScrollBar(const std::string& panel, Rect track, float total, float visible, float pos);
  void scrollDragTo(double y);
  int m_pinCorner = -1;          // corner pin: the corner being moved (or last moved, for the arrows)
  double m_pinStart[2 * WidgetConfig::kMeshMax * WidgetConfig::kMeshMax] = {};  // the points when the drag began
  Rect m_loupe;                  // the magnifier while placing a corner (output px)
  std::map<std::string, std::pair<float, float>> m_panelPos;  // panels the user moved (top-left)
  std::map<std::string, std::pair<float, float>> m_panelSize; // panels the user resized (w, h; 0 = auto)
  std::set<std::string> m_collapsed;  // panels folded to their title (inspector, paint)
  std::set<std::string> m_foldedSections;  // folded inspector sections ("<type>:<HeaderEn>")
  bool m_cleanPreview = false, m_cleanPreviewHold = false;
  [[nodiscard]] bool cleanPreview() const { return m_cleanPreview || m_cleanPreviewHold; }
  std::string m_panelDrag;                                    // the panel being dragged
  float m_panelGrabX = 0, m_panelGrabY = 0;
  double m_panelClickAt = 0;
  std::string m_panelResizeName;
  int m_panelResizeEdge = 0;  // 1 right, 2 bottom, 3 corner
  float m_panelResizeW = 0, m_panelResizeH = 0;
  double m_panelResizeClickAt = 0;
  // click-to-type numeric editing (sliders and X/Y/W/H)
  std::string m_numEditFor, m_numEditKey, m_numEditText;
  bool m_numEditReplace = false;
  bool numEditKey(uint32_t key);
  void commitNumEdit();
  void alignWidgets(const std::string& mode);
  // brief subtle feedback pill in the editor (Undo, Redo, Align, Clean preview)
  std::string m_toastText;
  double m_toastUntil = 0;
  void showToast(std::string msg, double secs = 1.3);
  // rubber-band marquee selection (Drag::BoxSelect)
  double m_boxX0 = 0, m_boxY0 = 0, m_boxX1 = 0, m_boxY1 = 0;
  double m_rotStart = 0, m_rotLast = 0, m_rotAcc = 0;  // rotate drag
  double m_sliderX = 0, m_sliderStart = 0;              // slider drag (Shift: fine)
  bool m_sliderFine = false;
  double m_anchorX = 0, m_anchorY = 0;         // resize: the corner that stays put
  int m_gripCorner = 3;                        // resize: 0 TL, 1 TR, 2 BL, 3 BR
  double m_pressX = 0, m_pressY = 0;     // pointer at press, output coordinates
  int m_startX = 0, m_startY = 0, m_dragW = 0, m_dragH = 0;
  double m_scrollAcc = 0;
  Widget* m_selected = nullptr;
  std::vector<EditOp> m_undo, m_redo;
  std::string m_lastOpKind, m_lastOpId;
  double m_lastOpAt = 0;
  std::vector<float> m_guidesV, m_guidesH;  // output coordinates
  xkb_context* m_xkb = nullptr;
  xkb_keymap* m_keymap = nullptr;
  xkb_state* m_xkbState = nullptr;
  int m_repeatRate = 25, m_repeatDelay = 600;
  uint32_t m_repeatKey = 0;
  double m_repeatNext = 0;
  std::vector<UiControl> m_ui;
  const Output* m_uiOutput = nullptr;
  bool m_galleryOpen = false;
  // "+ Add effect" / "+ Add particles": "fx" or "pt", a picker beside the
  // inspector of m_addPickerFor (a widget id), grouped by kind
  std::string m_addPicker, m_addPickerFor;
  int m_shapePickerScroll = 0, m_shapePickerFocus = -1, m_shapePickerRows = 1;
  bool shapePickerKey(uint32_t key);
  bool m_helpOpen = false;
  bool m_guideOpen = false;
  int m_guideTab = 0;
  int m_guideWidget = 0;
  float m_guideScroll = 0;
  float m_guideContentH = 0;
  std::string m_guideSeenVersion;
  bool m_savesOpen = false;
  // the wallpaper gallery (wallgallery.hpp)
  bool m_wallsOpen = false;
  int m_wallsTab = 0;      // 0 pictures, 1 Workshop
  int m_wallsScroll = 0;   // first row shown
  int m_wallRows = 3;      // rows that fit
  std::vector<GalleryItem> m_wallPics, m_wallWork;
  std::string m_wallsNote; // what the last pick did
  std::unique_ptr<ThumbCache> m_thumbs;
  void openWalls();
  void pickWall(size_t index);
  std::vector<SavedLayout> m_saves;
  std::string m_saveCurrent;              // the save that matches the screen
  std::string m_renaming, m_renameText;   // save whose name is being typed
  std::string m_confirmDelete;            // save armed for deletion (second click)
  int m_saveScroll = 0;                   // first row shown
  std::vector<PropSpec> m_inspSchema;     // the inspector's rows (generated for clock structures)
  std::string m_elExpanded;               // clock element whose options are open
  std::string m_fontPickFor, m_fontFilter;  // the font picker: key being set, search text
  // a Text row being typed in: the widget, the key, what is typed, what it was
  std::string m_fieldFor, m_fieldKey, m_fieldText, m_fieldOrig;
  // the colour picker (colorui.cpp): the key being set, its colour as HSV
  // (the hue survives greys), the hex being typed, the eyedropper
  std::string m_colorPickFor;
  Hsv m_cp;
  std::string m_cpHex;
  bool m_cpTyping = false, m_eyedrop = false;
  std::shared_ptr<WallpaperSample> m_wallSample;  // the wallpaper, for the eyedropper and its colours
  std::string m_wallSampleWanted;
  bool m_wallSampleBusy = false;
  std::vector<std::string> m_recentColors;
  bool m_recentLoaded = false;
  GLuint m_svTex = 0, m_hueTex = 0, m_loupeTex = 0;
  double m_svTexHue = -1;
  void openColorPick(Widget& w, const PropSpec& p);
  void closeColorPick();
  void applyPickedColor(bool remember);
  bool colorKey(uint32_t key);
  void requestWallSample();
  bool m_wallPatchPicking = false;
  std::string m_wallPatchPath;
  int m_wallPatchW = 0, m_wallPatchH = 0;
  double m_wallPatchRetryAt = 0;
  std::string wallpaperPatchPath(const Output* output) const;
  void closeWallpaperPatch();
  void pickWallpaperPatch();
  // the wallpaper's colour under an output point (the eyedropper)
  bool eyedropAt(const Output* o, double x, double y, Color& out, double* u = nullptr, double* v = nullptr) const;
  void releaseColorGl();
  // ── layers and groups (layers.cpp) ──
  // A row of the Layers panel: a widget, or a group's header (w == nullptr)
  struct LayerItem {
    Widget* w = nullptr;
    std::string group;   // the group the widget is in, or the header's
    bool child = false;  // listed under its group's header
  };
  [[nodiscard]] std::vector<Widget*> stackOf(const Output* o) const;         // a monitor's widgets, bottom to top
  [[nodiscard]] std::vector<LayerItem> layerItems(const Output* o) const;    // front to back, as the panel lists them
  [[nodiscard]] std::vector<Widget*> groupMembers(const Output* o, const std::string& group) const;
  [[nodiscard]] std::string layerName(const Widget& w) const { return w.cfg.name.empty() ? w.cfg.id : w.cfg.name; }
  [[nodiscard]] std::string displayLayerName(const Widget& w) const;
  // the selection: m_selected (the inspector's), then the others picked with it
  std::vector<Widget*> selection();
  bool isSelected(const Widget* w);
  bool multiSelected() { return selection().size() > 1; }
  void selectOnly(Widget* w);
  void selectGroup(Widget* w);     // with the rest of its group (w stays the inspector's)
  void toggleSelected(Widget* w);  // Shift+click: it (and its group) in or out
  void selectIds(const std::vector<std::string>& ids);
  // rewrites the blocks of the layout through `edit(id, block)` (return the
  // block changed, "" to drop it, or more blocks after it) as one undo step,
  // then selects `select` (default: what was selected)
  void editBlocks(const std::function<std::string(const std::string& id, const std::string& block)>& edit,
                  std::vector<std::string> select = {});
  // the stack of a monitor in this order (bottom to top), and the groups given
  void restackAs(const Output* o, const std::vector<Widget*>& bottomToTop,
                 const std::map<std::string, std::string>& groupOf = {});
  void raiseSelection(int step);  // +1 up a step, -1 down, +2 to the front, -2 to the back
  void dropLayer(int slot);       // the row being dragged put before visible row `slot`
  std::string groupSelection();   // the new group's name
  void ungroupSelection();
  void setHidden(const std::vector<Widget*>& ws, bool hidden);
  void setLocked(const std::vector<Widget*>& ws, bool locked);
  void deleteSelection();
  void duplicateSelection();
  void commitLayerRename();
  void syncFileWatches(bool reattach = false);
  void handleWidgetInotify();
  // typing on a widget (a note): its id, the draft and the caret (bytes)
  std::string m_noteFor, m_noteText;
  size_t m_noteCaret = 0;
  void beginNote(Widget& w);
  void endNote(bool keep = true);
  bool noteKey(uint32_t key);
  void setTextStyle(Widget& w, const std::string& style);
  bool fieldKey(uint32_t key);
  void previewField();
  void commitField(bool keep = true);
  bool layerKey(uint32_t key);  // typing a layer's or group's name
  // the selected widgets as one: their box, and moving, scaling or turning them together
  [[nodiscard]] Box selectionBox();
  int groupGripAt(double x, double y);    // a corner of the selection's box, -1 none
  bool inGroupKnob(double x, double y);
  void groupDragBegin(Drag kind);
  void groupDragTo(double x, double y);
  void groupDragEnd();
  void writeGeometry(const std::vector<Widget*>& ws);  // their boxes, turns and points, in one write
  bool m_layersOpen = false;
  int m_layersScroll = 0, m_layerRows = 12;  // first row shown, rows that fit
  std::vector<std::string> m_multi;   // also selected, with m_selected (ids)
  std::string m_multiFor;             // the m_selected those belong to
  std::set<std::string> m_foldedGroups;
  std::string m_layerRenaming, m_layerRenameText;  // "w:<id>" or "g:<group>" being named
  std::string m_layerPress;                        // the row pressed ("w:<id>" / "g:<group>")
  double m_layerPressY = 0, m_layerClickAt = 0;
  bool m_layerMoved = false;
  int m_layerDrop = -1;                            // the slot a dragged row would go to
  double m_lastWidgetClickAt = 0;
  std::string m_lastWidgetClick;                   // double click: into a group
  struct GroupStart {
    std::string id;
    WidgetConfig cfg;
  };
  std::vector<GroupStart> m_groupStart;  // the selection as the drag began
  Box m_groupBox0;
  bool m_groupMove = false;  // Drag::Move of several widgets at once
  double m_groupAngle0 = 0, m_groupAnchorX = 0, m_groupAnchorY = 0;
  FilePicker m_picker;
  std::string m_pickNote;                 // why the last pick added nothing
  int m_fontScroll = 0;
  std::vector<std::string> m_fontList;    // installed families (loaded once)
  bool m_paintMode = false, m_painting = false, m_smartBrush = true, m_confirmClear = false;
  int m_paintTool = 0;                    // DepthTool (what a stroke does)
  int m_selectTool = 0;                   // 0 brush, 1 wand, 2 lasso, 3 hand
  float m_wandTolerance = 0.25F;
  double m_zoom = 1, m_viewX = 0, m_viewY = 0;  // brush view: output point at the centre
  bool m_panning = false;
  double m_panX = 0, m_panY = 0, m_panViewX = 0, m_panViewY = 0;
  std::vector<std::pair<double, double>> m_lasso;  // wallpaper-view points
  double m_lastClickAt = 0;
  std::vector<float> m_smoothTarget;      // Smooth: the blurred depth under the stroke
  double m_brush = 60;                    // brush radius, output px
  float m_matchValue = 0;
  double m_lastDabX = 0, m_lastDabY = 0;
  std::string m_paintOutput;
  std::vector<float> m_stroke;            // the stroke being painted (field size)
  PixelBox m_strokeBox;
  std::vector<std::pair<std::string, DepthEdits>> m_editsUndo;
  // the same brush on the effect masks (depthpaint.cpp)
  int m_paintTarget = 0;  // 0 the depth, 1..4 an effect mask
  int m_maskTool = 0;     // 0 add, 1 erase
  struct MaskUndo {
    std::string output;
    int channel = 0;
    PixelBox box;
    std::vector<std::uint8_t> before;  // the channel inside box
  };
  std::vector<MaskUndo> m_maskUndo;
  std::vector<std::uint8_t> m_maskBefore;  // the channel as the stroke began (field size)
  bool m_snapOn = true;   // magnet (Shift inverts)
  bool m_gridOn = true;   // grid drawn + snapping on release
  enum class UiFocusRegion { Canvas, Inspector, Gallery, Layers };
  UiFocusRegion m_focusRegion = UiFocusRegion::Canvas;
  int m_panelFocus = -1;
  int m_inspFocusRow = -1;
  int m_uiHover = -1;
  int m_uiPress = -1;
  std::string m_panelAnimKey;
  double m_panelAnimStart = 0.0;
  Canvas m_editCanvas;
  float m_inspScroll = 0;
  int m_sliderControl = -1;
  std::string m_pendingSelect;  // select this id once the reload creates it
  bool m_running = true;
  bool m_demo = false;
  bool m_nothingPlaying = false;  // silent for longer than the grace period
  double m_silentSince = -1;
  double m_demoT = 0;
  std::vector<float> m_demoBands;
  // performance
  PerfGovernor m_governor;
  PerfLevel m_perfLevel = PerfLevel::High;
  std::string m_perfReason = "start";
  std::string m_perfConfigured;  // [general] performance + on_battery the governor was set up for
  bool m_timerQueries = false;   // GL_EXT_disjoint_timer_query
  bool m_onBattery = false;
  double m_batteryAt = -1e9, m_perfMark = 0;
  double m_perfGpuNs = 0, m_perfCpu = 0;  // this second's GPU and render-CPU time
  bool m_perfActive = false;              // something was drawn this second
  double m_gpuBusy = 0, m_cpuBusy = 0;    // last second's share of wall time
  bool m_audioPaused = false;
  // a wallpaper daemon started again (swaybg): the old ones end a moment later
  std::vector<pid_t> m_endPids;
  std::string m_endName;  // the comm those pids had: a pid can be reused in a second
  double m_endPidsAt = 0;
};


}  // namespace undershell
