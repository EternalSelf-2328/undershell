// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.hpp"

#include "video.hpp"
#include "videoframe.hpp"

#include "diorama.hpp"
#include "pet.hpp"

#include "themes.hpp"
#include "visualizer.hpp"
#include "wallset.hpp"

// the generated header names a parameter `namespace`
#define namespace namespace_
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace
#include "xdg-output-unstable-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#ifdef US_HAVE_IDLE_NOTIFY
#include "ext-idle-notify-v1-client-protocol.h"
#endif
#ifdef US_HAVE_RELATIVE_POINTER
#include "relative-pointer-unstable-v1-client-protocol.h"
#endif

#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <cerrno>
#include <cmath>
#include <sstream>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <format>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <regex>
#include <set>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <wayland-egl.h>
#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

namespace undershell {

namespace fs = std::filesystem;
static volatile std::sig_atomic_t g_quit = 0;

// GL_EXT_disjoint_timer_query: GPU time of each widget's frame, read a few
// frames later so nothing waits on the GPU
#ifndef GL_TIME_ELAPSED_EXT
#define GL_TIME_ELAPSED_EXT 0x88BF
#endif
#ifndef GL_GPU_DISJOINT_EXT
#define GL_GPU_DISJOINT_EXT 0x8FBB
#endif
using GetQueryObjectui64v = void (*)(GLuint, GLenum, GLuint64*);
static GetQueryObjectui64v g_queryResult64 = nullptr;

static double threadCpuSeconds() {
  timespec ts{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

// ── listener trampolines ────────────────────────────────────────────────────

static void regGlobal(void* d, wl_registry* r, uint32_t n, const char* i, uint32_t v) {
  static_cast<App*>(d)->onGlobal(r, n, i, v);
}
static void regRemove(void* d, wl_registry*, uint32_t n) { static_cast<App*>(d)->onGlobalRemove(n); }
static const wl_registry_listener kRegistry = {regGlobal, regRemove};

struct OutputCtx {
  App* app;
  Output* out;
};
static void outGeometry(void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {}
static void outMode(void* d, wl_output*, uint32_t flags, int32_t w, int32_t h, int32_t) {
  if (flags & WL_OUTPUT_MODE_CURRENT) {
    auto* c = static_cast<OutputCtx*>(d);
    c->out->modeW = w;
    c->out->modeH = h;
  }
}
static void outDone(void* d, wl_output*) {
  auto* c = static_cast<OutputCtx*>(d);
  c->app->onOutputDone(c->out);
}
static void outScale(void* d, wl_output*, int32_t s) { static_cast<OutputCtx*>(d)->out->scale = std::max(1, s); }
static void outName(void* d, wl_output*, const char* n) { static_cast<OutputCtx*>(d)->out->name = n; }
static void outDesc(void*, wl_output*, const char*) {}
static const wl_output_listener kOutput = {outGeometry, outMode, outDone, outScale, outName, outDesc};

// xdg-output: the output's size in logical (surface) pixels; since v3 it
// lands atomically with wl_output.done
static void xoPosition(void* d, zxdg_output_v1*, int32_t x, int32_t y) {
  auto* o = static_cast<Output*>(d);
  o->logX = x;
  o->logY = y;
}
static void xoSize(void* d, zxdg_output_v1*, int32_t w, int32_t h) {
  auto* o = static_cast<Output*>(d);
  o->logW = w;
  o->logH = h;
}
static void xoDone(void*, zxdg_output_v1*) {}
static void xoName(void*, zxdg_output_v1*, const char*) {}
static void xoDesc(void*, zxdg_output_v1*, const char*) {}
static const zxdg_output_v1_listener kXdgOutput = {xoPosition, xoSize, xoDone, xoName, xoDesc};

static void lsConfigure(void* d, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t w, uint32_t h);
static void lsClosed(void* d, zwlr_layer_surface_v1*);
static const zwlr_layer_surface_v1_listener kLayer = {lsConfigure, lsClosed};

struct WidgetCtx {
  App* app;
  Widget* w;
};
static void lsConfigure(void* d, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t w, uint32_t h) {
  auto* c = static_cast<WidgetCtx*>(d);
  c->app->onLayerConfigure(c->w, ls, serial, w, h);
}
static void lsClosed(void* d, zwlr_layer_surface_v1*) {
  auto* c = static_cast<WidgetCtx*>(d);
  c->app->onLayerClosed(c->w);
}

static void frameDone(void* d, wl_callback* cb, uint32_t) {
  auto* c = static_cast<WidgetCtx*>(d);
  wl_callback_destroy(cb);
  c->w->frameCb = nullptr;
  App* app = c->app;
  Widget* w = c->w;
  delete c;
  app->onFrameDone(w);
}
static const wl_callback_listener kFrame = {frameDone};

static void moveSyncDone(void* d, wl_callback* cb, uint32_t) {
  auto* c = static_cast<WidgetCtx*>(d);
  wl_callback_destroy(cb);
  c->w->moveSync = nullptr;
  App* app = c->app;
  Widget* w = c->w;
  delete c;
  app->onMoveSynced(w);
}
static const wl_callback_listener kMoveSync = {moveSyncDone};



struct EditCtx {
  App* app;
  EditSurface* e;
};

// ── without layer-shell: xdg_toplevel windows ───────────────────────────────
static void wmPing(void*, xdg_wm_base* b, uint32_t serial) { xdg_wm_base_pong(b, serial); }
static const xdg_wm_base_listener kWmBase = {wmPing};
static void widgetXdgConfigure(void* d, xdg_surface* s, uint32_t serial) {
  auto* c = static_cast<WidgetCtx*>(d);
  c->app->onToplevelConfigure(c->w, s, serial);
}
static const xdg_surface_listener kWidgetXdg = {widgetXdgConfigure};
static void editXdgConfigure(void* d, xdg_surface* s, uint32_t serial) {
  auto* c = static_cast<EditCtx*>(d);
  c->app->onEditToplevelConfigure(c->e, s, serial);
}
static const xdg_surface_listener kEditXdg = {editXdgConfigure};
// widgets and the editor keep the size they chose (min = max)
static void topConfigure(void*, xdg_toplevel*, int32_t, int32_t, wl_array*) {}
static void topClose(void*, xdg_toplevel*) {}
static void topBounds(void*, xdg_toplevel*, int32_t, int32_t) {}
static void topCaps(void*, xdg_toplevel*, wl_array*) {}
static const xdg_toplevel_listener kTop = {topConfigure, topClose, topBounds, topCaps};

// fractional-scale: the scale the compositor wants this surface drawn at
static void widgetScale(void* d, wp_fractional_scale_v1*, uint32_t s120) {
  auto* c = static_cast<WidgetCtx*>(d);
  c->app->onPreferredScale(c->w, nullptr, static_cast<float>(s120) / 120.0F);
}
static const wp_fractional_scale_v1_listener kWidgetScale = {widgetScale};
static void editScale(void* d, wp_fractional_scale_v1*, uint32_t s120) {
  auto* c = static_cast<EditCtx*>(d);
  c->app->onPreferredScale(nullptr, c->e, static_cast<float>(s120) / 120.0F);
}
static const wp_fractional_scale_v1_listener kEditScale = {editScale};
static void editConfigure(void* d, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t w, uint32_t h) {
  auto* c = static_cast<EditCtx*>(d);
  c->app->onEditConfigure(c->e, ls, serial, w, h);
}
static void editClosed(void*, zwlr_layer_surface_v1*) {}
static const zwlr_layer_surface_v1_listener kEditLayer = {editConfigure, editClosed};
static void editFrame(void* d, wl_callback* cb, uint32_t) {
  auto* c = static_cast<EditCtx*>(d);
  wl_callback_destroy(cb);
  c->e->frameCb = nullptr;
  App* app = c->app;
  EditSurface* e = c->e;
  delete c;
  app->onEditFrameDone(e);
}
static const wl_callback_listener kEditFrame = {editFrame};

static void kbKeymap(void* d, wl_keyboard*, uint32_t format, int32_t fd, uint32_t size) {
  if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
    static_cast<App*>(d)->onKeymap(fd, size);
  } else {
    close(fd);
  }
}
static void kbEnter(void*, wl_keyboard*, uint32_t, wl_surface*, wl_array*) {}
static void kbLeave(void* d, wl_keyboard*, uint32_t, wl_surface*) { static_cast<App*>(d)->onKeyboardLeave(); }
static void kbKey(void* d, wl_keyboard*, uint32_t, uint32_t, uint32_t key, uint32_t state) {
  static_cast<App*>(d)->onKey(key, state);
}
static void kbMods(void* d, wl_keyboard*, uint32_t, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t group) {
  static_cast<App*>(d)->onModifiers(dep, lat, lock, group);
}
static void kbRepeat(void* d, wl_keyboard*, int32_t rate, int32_t delay) { static_cast<App*>(d)->onRepeatInfo(rate, delay); }
static const wl_keyboard_listener kKeyboard = {kbKeymap, kbEnter, kbLeave, kbKey, kbMods, kbRepeat};

static void ptrEnter(void* d, wl_pointer*, uint32_t serial, wl_surface* s, wl_fixed_t x, wl_fixed_t y) {
  static_cast<App*>(d)->onPointerEnter(s, serial, wl_fixed_to_double(x), wl_fixed_to_double(y));
}
static void ptrLeave(void* d, wl_pointer*, uint32_t, wl_surface* s) { static_cast<App*>(d)->onPointerLeave(s); }
static void ptrMotion(void* d, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y) {
  static_cast<App*>(d)->onPointerMotion(wl_fixed_to_double(x), wl_fixed_to_double(y));
}
static void ptrButton(void* d, wl_pointer*, uint32_t serial, uint32_t, uint32_t button, uint32_t state) {
  static_cast<App*>(d)->onPointerButton(serial, button, state);
}
static void ptrAxis(void* d, wl_pointer*, uint32_t, uint32_t axis, wl_fixed_t value) {
  if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) static_cast<App*>(d)->onScroll(wl_fixed_to_double(value));
}
static void ptrFrame(void*, wl_pointer*) {}
static void ptrAxisSource(void*, wl_pointer*, uint32_t) {}
static void ptrAxisStop(void*, wl_pointer*, uint32_t, uint32_t) {}
static void ptrAxisDiscrete(void*, wl_pointer*, uint32_t, int32_t) {}
static void ptrAxis120(void*, wl_pointer*, uint32_t, int32_t) {}
static void ptrAxisRel(void*, wl_pointer*, uint32_t, uint32_t) {}
#ifdef WL_POINTER_WARP_SINCE_VERSION  // libwayland 1.24+; the seat is bound below 11, so it never comes
static void ptrWarp(void*, wl_pointer*, wl_fixed_t, wl_fixed_t) {}
#endif
static const wl_pointer_listener kPointer = {ptrEnter,      ptrLeave,    ptrMotion,       ptrButton,  ptrAxis,   ptrFrame,
                                             ptrAxisSource, ptrAxisStop, ptrAxisDiscrete, ptrAxis120, ptrAxisRel,
#ifdef WL_POINTER_WARP_SINCE_VERSION
                                              ptrWarp,
#endif
};
#ifdef US_HAVE_RELATIVE_POINTER
static void relPtrMotion(void* d, zwp_relative_pointer_v1*, uint32_t, uint32_t, wl_fixed_t dx, wl_fixed_t dy,
                         wl_fixed_t, wl_fixed_t) {
  static_cast<App*>(d)->onRelativeMotion(wl_fixed_to_double(dx), wl_fixed_to_double(dy));
}
static const zwp_relative_pointer_v1_listener kRelPointer = {relPtrMotion};
#endif

static void seatCaps(void* d, wl_seat* s, uint32_t caps) { static_cast<App*>(d)->setupSeat(s, caps); }
static void seatName(void*, wl_seat*, const char*) {}
static const wl_seat_listener kSeat = {seatCaps, seatName};

// ── lifecycle ───────────────────────────────────────────────────────────────

App::App() = default;

App::~App() {
  m_depthGen.cancel();
  m_depthJobs.stop();
  m_jobs.stop();
  m_sourceJobs.stop();
  stopSaver();
  for (auto& e : m_editSurfaces) destroyEditSurface(*e);
  for (auto& w : m_widgets) destroySurface(*w);
  if (m_egl != EGL_NO_DISPLAY) {
    eglMakeCurrent(m_egl, EGL_NO_SURFACE, EGL_NO_SURFACE, m_eglContext);
    m_depth.releaseGl();
    releaseColorGl();
    eglMakeCurrent(m_egl, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (m_eglContext != EGL_NO_CONTEXT) eglDestroyContext(m_egl, m_eglContext);
    eglTerminate(m_egl);
  }
  if (m_cursorSurface) wl_surface_destroy(m_cursorSurface);
  if (m_cursorTheme) wl_cursor_theme_destroy(m_cursorTheme);
  if (m_inotify >= 0) close(m_inotify);
  if (m_widgetInotify >= 0) close(m_widgetInotify);
  if (m_display) wl_display_disconnect(m_display);
}

bool App::initWayland() {
  m_display = wl_display_connect(nullptr);
  if (!m_display) {
    US_ERROR("cannot connect to the Wayland display");
    return false;
  }
  m_registry = wl_display_get_registry(m_display);
  wl_registry_add_listener(m_registry, &kRegistry, this);
  wl_display_roundtrip(m_display);
  wl_display_roundtrip(m_display);  // output names/modes
  if (!m_compositor || (!m_layerShell && !m_wmBase)) {
    US_ERROR("compositor lacks wl_compositor or zwlr_layer_shell_v1");
    return false;
  }
  if (!m_layerShell) {
    // GNOME: no layer-shell; its extension starts undershell and puts the
    // widget windows on the desktop. Started any other way they would be
    // loose windows, so there is nothing to do.
    const char* host = std::getenv("UNDERSHELL_HOST");
    if (!host || std::string_view(host) != "gnome-shell") {
      US_ERROR("this compositor has no wlr-layer-shell (GNOME?): enable the undershell GNOME Shell extension, which starts undershell "
               "and puts its widgets on the desktop");
      m_noHost = true;
      return false;
    }
    US_INFO("no layer-shell: the widgets are windows the GNOME Shell extension puts on the desktop");
  }
  if (m_shm) {
    const char* size = std::getenv("XCURSOR_SIZE");
    m_cursorTheme = wl_cursor_theme_load(std::getenv("XCURSOR_THEME"), size ? std::atoi(size) : 24, m_shm);
    m_cursorSurface = wl_compositor_create_surface(m_compositor);
  }
  return true;
}

void App::onGlobal(wl_registry* reg, uint32_t name, const char* iface, uint32_t version) {
  std::string_view i(iface);
  if (i == wl_compositor_interface.name) {
    m_compositor = static_cast<wl_compositor*>(wl_registry_bind(reg, name, &wl_compositor_interface, std::min(version, 4u)));
  } else if (i == zwlr_layer_shell_v1_interface.name) {
    m_layerShell = static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, std::min(version, 4u)));
  } else if (i == xdg_wm_base_interface.name) {
    m_wmBase = static_cast<xdg_wm_base*>(wl_registry_bind(reg, name, &xdg_wm_base_interface, std::min(version, 3u)));
    xdg_wm_base_add_listener(m_wmBase, &kWmBase, this);
  } else if (i == wl_shm_interface.name) {
    m_shm = static_cast<wl_shm*>(wl_registry_bind(reg, name, &wl_shm_interface, 1));
  } else if (i == wl_seat_interface.name && !m_seat) {
    m_seat = static_cast<wl_seat*>(wl_registry_bind(reg, name, &wl_seat_interface, std::min(version, 7u)));
    wl_seat_add_listener(m_seat, &kSeat, this);
#ifdef US_HAVE_IDLE_NOTIFY
  } else if (i == ext_idle_notifier_v1_interface.name) {
    m_idleNotifier = static_cast<ext_idle_notifier_v1*>(wl_registry_bind(reg, name, &ext_idle_notifier_v1_interface, 1));
#endif
#ifdef US_HAVE_RELATIVE_POINTER
  } else if (i == zwp_relative_pointer_manager_v1_interface.name) {
    m_relPointerMgr = static_cast<zwp_relative_pointer_manager_v1*>(
        wl_registry_bind(reg, name, &zwp_relative_pointer_manager_v1_interface, 1));
    ensureRelPointer();
#endif
  } else if (i == wp_viewporter_interface.name) {
    m_viewporter = static_cast<wp_viewporter*>(wl_registry_bind(reg, name, &wp_viewporter_interface, 1));
  } else if (i == wp_fractional_scale_manager_v1_interface.name) {
    m_fractional = static_cast<wp_fractional_scale_manager_v1*>(
        wl_registry_bind(reg, name, &wp_fractional_scale_manager_v1_interface, 1));
  } else if (i == zxdg_output_manager_v1_interface.name) {
    m_xdgOutputs = static_cast<zxdg_output_manager_v1*>(
        wl_registry_bind(reg, name, &zxdg_output_manager_v1_interface, std::min(version, 3u)));
    for (auto& o : m_outputs) watchLogicalSize(o.get());
  } else if (i == wl_output_interface.name) {
    auto out = std::make_unique<Output>();
    out->global = name;
    out->wl = static_cast<wl_output*>(wl_registry_bind(reg, name, &wl_output_interface, std::min(version, 4u)));
    auto* ctx = new OutputCtx{this, out.get()};
    wl_output_add_listener(out->wl, &kOutput, ctx);
    watchLogicalSize(out.get());
    m_outputs.push_back(std::move(out));
  }
}

void App::watchLogicalSize(Output* o) {
  if (!m_xdgOutputs || o->xdg) return;
  o->xdg = zxdg_output_manager_v1_get_xdg_output(m_xdgOutputs, o->wl);
  zxdg_output_v1_add_listener(o->xdg, &kXdgOutput, o);
}

void App::onGlobalRemove(uint32_t name) {
  for (auto it = m_outputs.begin(); it != m_outputs.end(); ++it) {
    if ((*it)->global != name) continue;
    const Output* gone = it->get();
    stopSaver();  // its surfaces may be on this output: shown again at the next idle
    // every pointer into this Output has to go before it does: a widget that
    // keeps it is read every frame (and `if (w->output)` does not help, the
    // pointer is not null, it is dead)
    for (auto& w : m_widgets)
      if (w->output == gone) {
        destroySurface(*w);
        w->output = nullptr;
      }
    for (auto e = m_editSurfaces.begin(); e != m_editSurfaces.end();) {
      if ((*e)->output == gone) {
        if (m_pointerEdit == e->get()) m_pointerEdit = nullptr;
        destroyEditSurface(**e);
        e = m_editSurfaces.erase(e);
      } else {
        ++e;
      }
    }
    if (m_uiOutput == gone) m_uiOutput = nullptr;
    if ((*it)->xdg) zxdg_output_v1_destroy((*it)->xdg);
    wl_output_destroy((*it)->wl);
    m_outputs.erase(it);
    syncScreens();
    // the widgets that lost their screen go to one that is still there
    if (m_eglContext != EGL_NO_CONTEXT) {
      m_ruleDirty = true;
      m_ruleCheckAt = 0;
      syncWidgets();
    }
    return;
  }
}

void App::onOutputDone(Output*) {
  // outputs can appear after startup (hotplug): (re)attach widgets
  syncScreens();
  if (m_eglContext != EGL_NO_CONTEXT) {
    m_ruleDirty = true;
    m_ruleCheckAt = 0;
    syncWidgets();
  }
}

Output* App::outputByWl(wl_output* o) {
  for (auto& out : m_outputs)
    if (out->wl == o) return out.get();
  return nullptr;
}

std::vector<std::string> App::outputNames() const {
  std::vector<std::string> v;
  for (auto& o : m_outputs) v.push_back(o->name);
  return v;
}

void App::ensureRelPointer() {
#ifdef US_HAVE_RELATIVE_POINTER
  if (m_relPointerMgr && m_pointer && !m_relPointer) {
    m_relPointer = zwp_relative_pointer_manager_v1_get_relative_pointer(m_relPointerMgr, m_pointer);
    zwp_relative_pointer_v1_add_listener(m_relPointer, &kRelPointer, this);
  }
#endif
}

void App::setupSeat(wl_seat* seat, uint32_t caps) {
  const bool hasPointer = caps & WL_SEAT_CAPABILITY_POINTER;
  if (hasPointer && !m_pointer) {
    m_pointer = wl_seat_get_pointer(seat);
    wl_pointer_add_listener(m_pointer, &kPointer, this);
    ensureRelPointer();
  } else if (!hasPointer && m_pointer) {
#ifdef US_HAVE_RELATIVE_POINTER
    if (m_relPointer) {
      zwp_relative_pointer_v1_destroy(m_relPointer);
      m_relPointer = nullptr;
    }
#endif
    wl_pointer_release(m_pointer);
    m_pointer = nullptr;
  }
  const bool hasKeyboard = caps & WL_SEAT_CAPABILITY_KEYBOARD;
  if (hasKeyboard && !m_keyboard) {
    m_keyboard = wl_seat_get_keyboard(seat);
    wl_keyboard_add_listener(m_keyboard, &kKeyboard, this);
  } else if (!hasKeyboard && m_keyboard) {
    wl_keyboard_release(m_keyboard);
    m_keyboard = nullptr;
  }
}

bool App::initEgl() {
  m_egl = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, m_display, nullptr);
  if (m_egl == EGL_NO_DISPLAY || !eglInitialize(m_egl, nullptr, nullptr)) {
    US_ERROR("EGL initialisation failed");
    return false;
  }
  eglBindAPI(EGL_OPENGL_ES_API);
  const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
  EGLint n = 0;
  if (!eglChooseConfig(m_egl, attrs, &m_eglConfig, 1, &n) || n < 1) {
    US_ERROR("no suitable EGL config");
    return false;
  }
  const EGLint ctxAttrs[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
  m_eglContext = eglCreateContext(m_egl, m_eglConfig, EGL_NO_CONTEXT, ctxAttrs);
  if (m_eglContext == EGL_NO_CONTEXT) {
    US_ERROR("could not create a GLES 3 context");
    return false;
  }
  eglMakeCurrent(m_egl, EGL_NO_SURFACE, EGL_NO_SURFACE, m_eglContext);
  US_INFO("GL: {} / {}", reinterpret_cast<const char*>(glGetString(GL_RENDERER)),
          reinterpret_cast<const char*>(glGetString(GL_VERSION)));
  const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
  if (ext && std::strstr(ext, "GL_EXT_disjoint_timer_query"))
    g_queryResult64 = reinterpret_cast<GetQueryObjectui64v>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
  m_timerQueries = g_queryResult64 != nullptr;
  if (!m_timerQueries) US_INFO("no GPU timer queries: the performance governor goes by CPU time only");
  setPerfKnobs(knobsFor(m_perfLevel));
  return true;
}

// ── config / noctalia / depth ──────────────────────────────────────────────

void App::loadConfig() {
  const bool depthModelWas = m_config.depthModel;
  // two widgets sharing an id would be edited as one (older duplicates did that)
  if (const int n = Config::uniquifyIds(m_configPath); n > 0) US_INFO("renamed {} repeated widget id(s)", n);
  try {
    m_config = Config::load(m_configPath);
    m_ruleDirty = true;
    m_ruleCheckAt = 0;
  } catch (...) {
    US_WARN("keeping the previous configuration");
    return;
  }
  if (m_config.language != uiLanguage()) {
    setUiLanguage(m_config.language);
    markEditDirty();
  }
  themeLibrary().setDefaultTheme(m_config.theme);
  m_audio.setNoiseReduction(static_cast<float>(m_config.noiseReduction));
  m_audio.setMonstercat(m_config.monstercat);
  // a wallpaper named in [general]: over whatever the source says
  const bool manual = m_noctalia.setManual(m_ruleWallpaper.empty() ? m_config.wallpaper : m_ruleWallpaper, m_config.wallpaperFill);
  syncWidgets();
  if (manual && m_eglContext != EGL_NO_CONTEXT) noctaliaChanged();
  if (m_config.depthModel != depthModelWas) m_refreshDepthAt = nowSeconds();
}

void App::syncScreens() {
  std::map<std::string, std::pair<int, int>> screens;
  for (auto& o : m_outputs)
    if (!o->name.empty()) screens[o->name] = {o->modeW, o->modeH};
  if (m_noctalia.setScreens(std::move(screens)) && m_noctalia.state().source == "plasma") m_refreshNoctAt = nowSeconds() + 0.2;
}

// The source is read on a copy, on m_sourceJobs: `noctalia config export`
// and `noctalia theme` took ~200 ms of the main loop at every wallpaper change
// here, and up to their whole deadlines when Noctalia did not answer. A
// refresh asked for while one runs is done once more after it.
void App::refreshNoctalia() {
  if (m_sourceBusy) {
    m_sourceAgain = true;
    return;
  }
  m_sourceBusy = true;
  auto fresh = std::make_shared<Noctalia>(m_noctalia);
  m_sourceJobs.run([this, fresh]() -> Jobs::Done {
    bool changed = false;
    try {
      changed = fresh->refresh();
    } catch (const std::exception& e) {
      US_WARN("reading the wallpaper source failed: {}", e.what());
      return [this] { m_sourceBusy = false; };
    }
    return [this, fresh, changed] {
      m_sourceBusy = false;
      m_noctalia.adoptSource(std::move(*fresh));
      if (changed) noctaliaChanged();
      syncSourceWatches();
      if (m_sourceAgain) {
        m_sourceAgain = false;
        refreshNoctalia();
      }
    };
  });
}

void App::requestAccents() {
  std::vector<AccentRequest> want = takeWantedAccents();
  if (want.empty()) return;
  m_sourceJobs.run([this, want = std::move(want)]() -> Jobs::Done {
    for (const AccentRequest& r : want) {
      Color c;
      wallpaperAccent(r.path, c, r.scheme, r.dark);
    }
    return [this] {  // now in the cache: the clocks that asked take it
      for (auto& w : m_widgets)
        if (w->impl && w->cfg.type == "clock") {
          w->impl->configure(w->cfg, paletteFor(*w));
          w->needsRender = true;
        }
    };
  });
}

// the files a shell or wallpaper tool keeps its wallpaper in (shells.hpp)
void App::syncSourceWatches() {
  if (m_inotify < 0 || m_noctalia.watchDirs() == m_sourceDirs) return;
  for (int wd : m_wdSource) inotify_rm_watch(m_inotify, wd);
  m_wdSource.clear();
  m_sourceDirs = m_noctalia.watchDirs();
  for (const auto& d : m_sourceDirs)
    if (const int wd = inotify_add_watch(m_inotify, d.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE); wd >= 0)
      m_wdSource.push_back(wd);
}

namespace {
fs::path watchedPath(const std::string& name) {
  if (name.empty()) return {};
  std::error_code ec;
  return fs::absolute(name, ec);
}
}  // namespace

// Separate widget watches from config watches, which may use the same paths.
void App::syncFileWatches(bool reattach) {
  if (m_inotify < 0) return;  // run() hasn't set up file monitoring
  std::set<fs::path> dirs;
  for (const auto& w : m_widgets)
    if (w->impl && !w->cfg.hidden)
      for (const auto& name : w->impl->watchedFiles())
        if (const auto path = watchedPath(name); !path.empty()) dirs.insert(path.parent_path());
  if (!reattach && dirs == m_fileDirs) return;

  // A fresh fd prevents queued events on a retired watch from being mistaken
  // for events on a new watch with the same descriptor.
  const int fd = dirs.empty() ? -1 : inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  if (!dirs.empty() && fd < 0) return;
  std::map<int, WidgetFileWatch> watches;
  constexpr uint32_t topology = IN_CREATE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE;
  constexpr uint32_t flags = IN_ONLYDIR | IN_MASK_ADD;
  for (const auto& dir : dirs) {
    if (!m_fileDirs.contains(dir)) {
      std::error_code ec;
      fs::create_directories(dir, ec);  // prepare a newly configured notes or effects directory
    }
    // Watch each ancestor's relevant entry. Reappearing directories can be
    // attached immediately, including when several levels were missing.
    std::vector<fs::path> children;
    for (auto child = dir; child.has_relative_path(); child = child.parent_path()) children.push_back(child);
    for (auto child = children.rbegin(); child != children.rend(); ++child) {
      const auto parent = child->parent_path();
      if (const int wd = inotify_add_watch(fd, parent.c_str(), flags | topology); wd >= 0)
        watches[wd].children[child->filename().string()].insert(dir);
    }
    if (const int wd = inotify_add_watch(fd, dir.c_str(), flags | topology | IN_CLOSE_WRITE | IN_MOVE_SELF | IN_DELETE_SELF); wd >= 0)
      watches[wd].directories.insert(dir);
  }
  if (m_widgetInotify >= 0) close(m_widgetInotify);
  m_widgetInotify = fd;
  m_wdFiles = std::move(watches);
  m_fileDirs = std::move(dirs);
}

bool App::followsCover(const Widget& w) { return w.cfg.options["colors_from"].value_or(std::string("theme")) == "cover"; }

const NoctaliaState& App::paletteFor(const Widget& w) const {
  return !m_coverPalette.empty() && followsCover(w) ? m_coverState : m_noctalia.state();
}

void App::rebuildCoverPalette() {
  m_coverState = m_noctalia.state();
  for (const auto& [role, c] : m_coverPalette) m_coverState.palette[role] = c;
}

void App::noctaliaChanged() {
  rebuildCoverPalette();
  for (auto& w : m_widgets) {
    if (w->impl) w->impl->configure(w->cfg, paletteFor(*w));
    w->needsRender = true;
  }
  updateDepth();
  checkProfile();
  checkWallpaperKind();
  if (anchorKey() != m_anchorKey) syncWidgets();  // another wallpaper or fill: re-anchor the layout
  restack();  // the default plane may have moved
}

// Layer-shell surfaces on one layer stack in the order they were mapped, so
// the widgets are kept bottom-to-top by (layer, depth): a widget nearer the
// viewer is drawn over a farther one where they overlap. Recreating surfaces
// is only done when that order changes.
void App::restack(bool force) {
  auto depthOf = [&](const Widget& w) {
    if (!w.cfg.depth || depthLocked()) return 2.0;  // not behind the scenery at all: in front of every plane
    return w.cfg.depthLevel > 0 ? w.cfg.depthLevel / 100.0 : depthThreshold();
  };
  std::stable_sort(m_widgets.begin(), m_widgets.end(), [&](const auto& a, const auto& b) {
    if (a->cfg.layer != b->cfg.layer) return a->cfg.layer < b->cfg.layer;
    return depthOf(*a) < depthOf(*b);
  });
  std::vector<const Widget*> want;
  for (auto& w : m_widgets)
    if (w->surface && !w->saver) want.push_back(w.get());
  if (want.empty() || (!force && want == m_mapped)) return;
  // the surfaces below the first one out of place keep theirs; the rest are
  // made again in order, each mapped over the one before. When forced (e.g.
  // after another bottom-layer client such as a video wallpaper remaps), all
  // surfaces are recreated so undershell stays above it.
  size_t keep = 0;
  if (!force)
    while (keep < want.size() && keep < m_mapped.size() && want[keep] == m_mapped[keep]) ++keep;
  std::vector<Widget*> again;
  for (size_t i = keep; i < want.size(); ++i) again.push_back(const_cast<Widget*>(want[i]));
  for (Widget* w : again) destroySurface(*w);
  for (Widget* w : again) createSurface(*w);
  US_DEBUG("restacked widgets ({} of {} surfaces made again{})", again.size(), want.size(), force ? ", forced" : "");
}

// undershell's own model gives the depth (once fetched), unless
// [general] depth_model = false or a scene locks depth.
bool App::depthOn() const { return m_config.depthModel && !depthLocked() && m_depthGen.canRun(); }

double App::depthThreshold() const {
  if (m_config.depthThreshold >= 0) return std::clamp(m_config.depthThreshold, 0.0, 100.0) / 100.0;
  return m_noctalia.state().pluginThreshold.value_or(30.0) / 100.0;
}

double App::depthFeather() const {
  if (m_config.depthFeather >= 0) return std::clamp(m_config.depthFeather, 0.0, 100.0) / 100.0;
  return m_noctalia.state().pluginFeather.value_or(8.0) / 100.0;
}

// The plugin used to give the plane of the widgets on depth_level 0: the
// first run without it writes its values into [general], so layouts look the
// same and keep doing so whatever happens to the plugin.
void App::adoptPluginDepthSettings() {
  const NoctaliaState& st = m_noctalia.state();
  auto fmt = [](double v) { return std::format("{:g}", std::round(v * 100) / 100); };
  bool wrote = false;
  if (m_config.depthThreshold < 0 && st.pluginThreshold)
    wrote |= Config::setGeneral(m_configPath, "depth_threshold", fmt(*st.pluginThreshold));
  if (m_config.depthFeather < 0 && st.pluginFeather) wrote |= Config::setGeneral(m_configPath, "depth_feather", fmt(*st.pluginFeather));
  if (wrote) {
    US_INFO("depth: [general] depth_threshold = {}, depth_feather = {} (taken from wallpaper_depth)",
            st.pluginThreshold ? fmt(*st.pluginThreshold) : "-", st.pluginFeather ? fmt(*st.pluginFeather) : "-");
    loadConfig();
  }
}

void App::updateDepth() {
  const bool on = depthOn();
  m_depth.setEnabled(on);
  if (m_depth.update(m_noctalia.state(), outputNames())) {
    for (auto& w : m_widgets) w->needsRender = true;
  }
  if (!on) return;
  // the wallpapers on screen without a map yet: compute them first
  std::vector<std::pair<std::string, std::string>> walls;
  for (auto& o : m_outputs) {
    const std::string wall = m_noctalia.state().wallpaperFor(o->name);
    if (!wall.empty()) walls.emplace_back(wall, m_depth.sha256Of(wall));
  }
  m_depthGen.want(walls);
  queueLayoutDepths();
}

// A profile's first line names its wallpaper and its file is named by the
// image's sha256: enough to compute the map without reading the image here.
void App::queueLayoutDepths() {
  if (!m_config.profiles) return;  // no layout per wallpaper: nothing to get ahead of
  std::error_code ec;
  const auto seen = fs::last_write_time(profileDir(), ec);
  if (ec || seen == m_profilesSeen) return;  // no profile added or removed since
  m_profilesSeen = seen;
  std::set<std::string> keep;
  std::vector<std::pair<std::string, std::string>> walls;
  for (const auto& e : fs::directory_iterator(profileDir(), ec)) {
    if (e.path().extension() != ".toml") continue;
    const std::string sha = e.path().stem().string();
    std::ifstream f(e.path());
    std::string line;
    std::getline(f, line);
    const std::string_view lead = "# undershell layout for ";
    if (sha.size() != 64 || !line.starts_with(lead)) continue;
    keep.insert(sha);
    const std::string wall = line.substr(lead.size());
    if (fs::is_regular_file(wall, ec)) walls.emplace_back(wall, sha);
  }
  m_depthGen.setKeep(keep);
  m_depthGen.want(walls, true);
}

std::string App::depthModelStatus() const {
  if (DepthGen::helperPath().empty()) return "not in this build (built without ONNX Runtime)";
  if (m_depthGen.downloading()) return std::format("downloading the model, {:.0f} %", m_depthGen.progress() * 100);
  if (m_depthGen.model().empty())
    return m_depthGen.error().empty() ? "model not downloaded (undershell msg depth-model)" : "download failed: " + m_depthGen.error();
  if (!m_config.depthModel) return "off ([general] depth_model = false)";
  if (m_depthGen.videoComputing())
    return std::format("computing dynamic video depth for {} ({:.0f} %, {}/{})",
                       fs::path(m_depthGen.videoComputingPath()).filename().string(), m_depthGen.videoProgress() * 100,
                       m_depthGen.videoDone(), m_depthGen.videoTotal());
  if (m_depthGen.computing())
    return "computing " + fs::path(m_depthGen.computingWallpaper()).filename().string() +
           (m_depthGen.queued() ? std::format(" ({} more queued)", m_depthGen.queued()) : std::string());
  return "ready (" + m_depthGen.model() + ")";
}

// Keeps m_widgets in step with the config: reconfigures existing widgets in
// place (so a saved file or an editor drop never flickers), adds new ones and
// drops removed ones.
std::string App::anchorKey() const {
  const NoctaliaState& st = m_noctalia.state();
  std::string k = std::to_string(st.fillMode);
  for (auto& o : m_outputs) k += std::format("|{}:{}x{}:{}", o->name, o->logicalW(), o->logicalH(), st.wallpaperFor(o->name));
  return k;
}

SpaceMap App::spaceMapFor(const WidgetConfig& c, const Output* o) {
  if (!o || o->logicalW() <= 0 || o->logicalH() <= 0) return {};
  const NoctaliaState& st = m_noctalia.state();
  const std::string wall = st.wallpaperFor(o->name);
  auto it = m_imageSizes.find(wall);
  if (it == m_imageSizes.end()) {
    int iw = 0, ih = 0;
    if (!wall.empty() && !gdk_pixbuf_get_file_info(wall.c_str(), &iw, &ih) && !probeVideoSize(wall, iw, ih)) iw = ih = 0;
    it = m_imageSizes.emplace(wall, std::make_pair(iw, ih)).first;
  }
  return spaceMap(blockSpaceW(c, o->logicalW()), blockSpaceH(c, o->logicalH()), o->logicalW(), o->logicalH(),
                  it->second.first, it->second.second, st.fillMode);
}

void App::syncWidgets() {
  m_anchorKey = anchorKey();
  std::vector<std::unique_ptr<Widget>> next;
  bool stamped = false;
  auto& layout = m_ruleActive ? m_ruleWidgets : m_config.widgets;
  int maxBars = 16;
  for (auto& stored : layout) {
    if (stored.enabled && stored.type == "visualizer")
      maxBars = std::max(maxBars, VisualizerConfig::fromTable(stored.options).bars);
    if (!stored.enabled) continue;
    std::unique_ptr<Widget> w;
    for (auto& old : m_widgets) {
      if (old && old->cfg.id == stored.id) {
        w = std::move(old);
        break;
      }
    }
    if (!w) w = std::make_unique<Widget>();
    if (!w->impl || w->cfg.type != stored.type) {
      destroySurface(*w);
      w->impl = createWidget(stored.type);
      if (!w->impl) {
        US_WARN("widget {}: unknown type '{}'", stored.id, stored.type);
        continue;
      }
    }
    Output* out = nullptr;
    for (auto& o : m_outputs)
      if (stored.output.empty() ? true : o->name == stored.output) {
        out = o.get();
        break;
      }
    // a monitor this machine does not have (a layout from another setup, an
    // unplugged screen): show it on the first one, mapped to its size
    if (!out && !m_outputs.empty()) out = m_outputs.front().get();
    if ((stored.spaceW <= 0 || stored.spaceH <= 0) && out && out->logicalW() > 0 && out->logicalH() > 0) {
      // no space recorded (an older or hand-written block): it was made for
      // this screen; write that down so another screen can follow the wallpaper
      stored.spaceW = std::round(out->logicalW());
      stored.spaceH = std::round(out->logicalH());
      if (!m_ruleActive) stamped |= Config::setKey(m_configPath, stored.id, "space",
                                std::format("[{}, {}]", static_cast<int>(stored.spaceW), static_cast<int>(stored.spaceH)));
    }
    // the block's box, moved to where its part of the wallpaper is on this output
    WidgetConfig wc = stored;
    w->toScreen = spaceMapFor(stored, out);
    mapWidget(wc, w->toScreen);
    if (out) clampToOutput(wc, out);
    const bool geomChanged = w->cfg.x != wc.x || w->cfg.y != wc.y || w->cfg.width != wc.width ||
                             w->cfg.height != wc.height || w->cfg.output != wc.output ||
                             std::abs(w->cfg.rotation - wc.rotation) > 1e-6 || std::abs(w->cfg.tiltX - wc.tiltX) > 1e-6 ||
                             std::abs(w->cfg.tiltY - wc.tiltY) > 1e-6 || std::abs(w->cfg.skewX - wc.skewX) > 1e-6 ||
                             std::abs(w->cfg.perspective - wc.perspective) > 1e-6 || w->cfg.pinned != wc.pinned ||
                             w->cfg.meshed != wc.meshed || w->cfg.meshN != wc.meshN || w->cfg.meshSmooth != wc.meshSmooth ||
                             !std::equal(std::begin(wc.mesh), std::end(wc.mesh), std::begin(w->cfg.mesh)) ||
                             !std::equal(std::begin(wc.pin), std::end(wc.pin), std::begin(w->cfg.pin));
    const bool unhidden = w->cfg.hidden && !wc.hidden;
    w->cfg = wc;
    w->impl->configure(w->cfg, paletteFor(*w));
    if (unhidden && !w->impl->watchedFiles().empty()) w->impl->filesChanged();
    w->needsRender = true;
    // a look that switches between boxed and fullscreen (frame) needs a new
    // surface; compare against how the surface was made, not the previous
    // config (the inspector reconfigures the widget before the reload lands)
    if (w->cfg.hidden) {  // in the Layers panel only: no surface at all
      destroySurface(*w);
      w->output = out;
    } else if (out != w->output || !w->surface || w->surfaceFullscreen != w->impl->fullscreen()) {
      destroySurface(*w);
      w->output = out;
      if (out) createSurface(*w);
    } else if (geomChanged && (w->layer || w->top)) {
      if (w->impl->fullscreen()) {
        destroySurface(*w);
        createSurface(*w);
      } else {
        placeLayer(*w);
      }
    }
    next.push_back(std::move(w));
  }
  m_audio.setBandCount(maxBars);
  if (stamped) US_INFO("recorded the screen size of older widget blocks (space = [w, h])");
  for (auto& old : m_widgets)
    if (old) destroySurface(*old);
  m_widgets = std::move(next);
  restack();
  if (!m_pendingSelect.empty())
    for (auto& w : m_widgets)
      if (w->cfg.id == m_pendingSelect) {
        m_selected = w.get();
        m_pendingSelect.clear();
      }
  validateEditPointers();
  syncFileWatches();
}

// ── surfaces ────────────────────────────────────────────────────────────────

void App::createSurface(Widget& w) {
  if (!w.output || w.cfg.hidden) return;
  if (!w.saver) m_mapped.push_back(&w);  // (the screensaver's stack apart, over everything)
  w.surface = wl_compositor_create_surface(m_compositor);
  if (fractional()) {
    // drawn at the output's real pixels and shown 1:1 (a 0.98 scale would
    // otherwise resample every surface, softening text)
    w.scale = initialScale(w.output);
    w.viewport = wp_viewporter_get_viewport(m_viewporter, w.surface);
    w.fraction = wp_fractional_scale_manager_v1_get_fractional_scale(m_fractional, w.surface);
    wp_fractional_scale_v1_add_listener(w.fraction, &kWidgetScale, new WidgetCtx{this, &w});
  } else {
    w.scale = static_cast<float>(w.output->scale);
    wl_surface_set_buffer_scale(w.surface, w.output->scale);
  }
  if (toplevels()) {
    // a window: the GNOME Shell extension reads its place from the title
    // and makes it part of the desktop
    w.surfaceFullscreen = w.impl->fullscreen();
    w.xsurf = xdg_wm_base_get_xdg_surface(m_wmBase, w.surface);
    xdg_surface_add_listener(w.xsurf, &kWidgetXdg, new WidgetCtx{this, &w});
    w.top = xdg_surface_get_toplevel(w.xsurf);
    xdg_toplevel_add_listener(w.top, &kTop, nullptr);
    xdg_toplevel_set_app_id(w.top, "dev.undershell.widget");
    placeLayer(w);
    w.configured = false;
    return;
  }
  // Bottom layer, like Noctalia's own desktop widgets: above the wallpaper,
  // below every window. The screensaver: over everything.
  w.layer = zwlr_layer_shell_v1_get_layer_surface(m_layerShell, w.surface, w.output->wl,
                                                  w.saver || w.impl->overlay() ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM,
                                                  w.saver ? "undershell-screensaver" : "undershell");
  auto* ctx = new WidgetCtx{this, &w};
  zwlr_layer_surface_v1_add_listener(w.layer, &kLayer, ctx);
  w.surfaceFullscreen = w.impl->fullscreen();
  if (w.surfaceFullscreen) {
    zwlr_layer_surface_v1_set_anchor(w.layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                                  ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_size(w.layer, 0, 0);
  } else {
    zwlr_layer_surface_v1_set_anchor(w.layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    const Box b = surfaceBox(w.cfg);
    zwlr_layer_surface_v1_set_size(w.layer, static_cast<uint32_t>(b.w), static_cast<uint32_t>(b.h));
    zwlr_layer_surface_v1_set_margin(w.layer, b.y, 0, 0, b.x);
    w.appliedX = w.compositorX = b.x;
    w.appliedY = w.compositorY = b.y;
  }
  // -1: position against the output edge, ignoring bars' reserved space, so
  // coordinates match the wallpaper (and the depth mask) exactly.
  zwlr_layer_surface_v1_set_exclusive_zone(w.layer, -1);
  zwlr_layer_surface_v1_set_keyboard_interactivity(w.layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
  applyInputRegion(w);
  wl_surface_commit(w.surface);
  w.configured = false;
}

std::string App::toplevelTitle(const Widget& w) const {
  const bool full = w.impl && w.impl->fullscreen();
  const Box b = full || !w.output ? Box{0, 0, w.output ? static_cast<int>(w.output->logicalW()) : 0, w.output ? static_cast<int>(w.output->logicalH()) : 0}
                                  : surfaceBox(w.cfg);
  return std::format("undershell|widget|{}|{}|{}|{}|{}|{}", w.output ? w.output->name : "", b.x, b.y, b.w, b.h, w.cfg.id);
}

void App::placeLayer(Widget& w) {
  if (w.top) {
    const bool full = w.impl && w.impl->fullscreen();
    const Box b = full ? Box{0, 0, static_cast<int>(w.output->logicalW()), static_cast<int>(w.output->logicalH())} : surfaceBox(w.cfg);
    xdg_toplevel_set_title(w.top, toplevelTitle(w).c_str());
    xdg_toplevel_set_min_size(w.top, b.w, b.h);
    xdg_toplevel_set_max_size(w.top, b.w, b.h);
    applyInputRegion(w);
    if (w.configured) sizeBuffer(w, b.w, b.h);
    wl_surface_commit(w.surface);
    w.appliedX = w.compositorX = b.x;
    w.appliedY = w.compositorY = b.y;
    w.needsRender = true;
    w.drewEmpty = false;
    return;
  }
  if (!w.layer || (w.impl && w.impl->fullscreen())) return;
  const Box b = surfaceBox(w.cfg);
  zwlr_layer_surface_v1_set_size(w.layer, static_cast<uint32_t>(b.w), static_cast<uint32_t>(b.h));
  zwlr_layer_surface_v1_set_margin(w.layer, b.y, 0, 0, b.x);
  applyInputRegion(w);
  wl_surface_commit(w.surface);
  w.appliedX = w.compositorX = b.x;
  w.appliedY = w.compositorY = b.y;
  w.moveDirty = false;
  w.needsRender = true;
  w.drewEmpty = false;
}

void App::commitRoamingOffset(Widget& w) {
  if (!w.layer || !w.output || !w.impl || w.impl->fullscreen()) return;
  float dx = 0, dy = 0;
  const Box b = surfaceBox(w.cfg);
  if (!w.impl->offset(dx, dy) && w.appliedX == b.x && w.appliedY == b.y) return;
  const int ow = static_cast<int>(w.output->logicalW()), oh = static_cast<int>(w.output->logicalH());
  const int nx = m_edit ? b.x : std::clamp(b.x + static_cast<int>(std::lround(dx)), 0, std::max(0, ow - b.w));
  const int ny = m_edit ? b.y : std::clamp(b.y + static_cast<int>(std::lround(dy)), 0, std::max(0, oh - b.h));
  if (nx == w.appliedX && ny == w.appliedY) return;
  if (w.moveSync) {
    w.moveDirty = true;
    return;
  }
  zwlr_layer_surface_v1_set_margin(w.layer, ny, 0, 0, nx);
  w.appliedX = w.pendingX = nx;
  w.appliedY = w.pendingY = ny;
  w.moveDirty = false;
  updateInputRegion(w);
  wl_surface_commit(w.surface);
  if (m_display) {
    w.moveSync = wl_display_sync(m_display);
    wl_callback_add_listener(w.moveSync, &kMoveSync, new WidgetCtx{this, &w});
  } else {
    w.compositorX = nx;
    w.compositorY = ny;
  }
}

void App::onMoveSynced(Widget* w) {
  if (!w) return;
  w->compositorX = w->pendingX;
  w->compositorY = w->pendingY;
  if (w->moveDirty) {
    w->moveDirty = false;
    commitRoamingOffset(*w);
  }
}

void App::destroySurface(Widget& w) {
  std::erase(m_mapped, &w);
  if (w.eglSurface != EGL_NO_SURFACE || w.rtFbo || w.gpuQuery[0]) {
    eglMakeCurrent(m_egl, EGL_NO_SURFACE, EGL_NO_SURFACE, m_eglContext);
    if (w.rtFbo) glDeleteFramebuffers(1, &w.rtFbo);
    if (w.rtTex) glDeleteTextures(1, &w.rtTex);
    w.rtFbo = w.rtTex = 0;
    w.rtW = w.rtH = 0;
    if (w.gpuQuery[0]) glDeleteQueries(3, w.gpuQuery);
    for (int i = 0; i < 3; ++i) {
      w.gpuQuery[i] = 0;
      w.gpuPending[i] = false;
    }
  }
  if (w.eglSurface != EGL_NO_SURFACE) {
    eglDestroySurface(m_egl, w.eglSurface);
    w.eglSurface = EGL_NO_SURFACE;
  }
  if (w.eglWindow) wl_egl_window_destroy(w.eglWindow);
  w.eglWindow = nullptr;
  if (w.frameCb) {
    delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w.frameCb)));
    wl_callback_destroy(w.frameCb);
  }
  w.frameCb = nullptr;
  if (w.moveSync) {
    delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w.moveSync)));
    wl_callback_destroy(w.moveSync);
  }
  w.moveSync = nullptr;
  w.moveDirty = false;
  if (w.fraction) {
    delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w.fraction)));
    wp_fractional_scale_v1_destroy(w.fraction);
    w.fraction = nullptr;
  }
  if (w.viewport) wp_viewport_destroy(w.viewport);
  w.viewport = nullptr;
  if (w.layer) zwlr_layer_surface_v1_destroy(w.layer);
  w.layer = nullptr;
  if (w.top) xdg_toplevel_destroy(w.top);
  w.top = nullptr;
  if (w.xsurf) {
    delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w.xsurf)));
    xdg_surface_destroy(w.xsurf);
  }
  w.xsurf = nullptr;
  if (w.surface) wl_surface_destroy(w.surface);
  w.surface = nullptr;
  w.configured = false;
  if (m_pointerWidget == &w) {
    m_pointerWidget = nullptr;
    m_drag = Drag::None;
  }
}

void App::applyInputRegion(Widget& w) {
  if (!w.surface) return;
  if (w.saver) {  // the screensaver takes the pointer everywhere: the click that wakes it reaches no window
    wl_surface_set_input_region(w.surface, nullptr);
    return;
  }
  // click-through except where the widget asks for input (buttons, rails)
  wl_region* region = wl_compositor_create_region(m_compositor);
  if (w.impl && !w.impl->fullscreen()) {
    const Box b = surfaceBox(w.cfg);
    for (const Rect& r : w.inputRects) {
      // widget px -> surface px: the bounding box of the turned rect
      double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
      for (auto [lx, ly] : {std::pair{r.x, r.y}, {r.x + r.w, r.y}, {r.x, r.y + r.h}, {r.x + r.w, r.y + r.h}}) {
        double ox = 0, oy = 0;
        toOutput(w.cfg, lx, ly, ox, oy);
        x0 = std::min(x0, ox - b.x), y0 = std::min(y0, oy - b.y);
        x1 = std::max(x1, ox - b.x), y1 = std::max(y1, oy - b.y);
      }
      wl_region_add(region, static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(y0)),
                    static_cast<int>(std::ceil(x1 - x0)), static_cast<int>(std::ceil(y1 - y0)));
    }
  }
  wl_surface_set_input_region(w.surface, region);
  wl_region_destroy(region);
}

void App::updateInputRegion(Widget& w) {
  if (!w.impl) return;
  std::vector<Rect> rects = w.impl->inputRects();
  auto same = [](const std::vector<Rect>& a, const std::vector<Rect>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (std::abs(a[i].x - b[i].x) > 0.5F || std::abs(a[i].y - b[i].y) > 0.5F || std::abs(a[i].w - b[i].w) > 0.5F ||
          std::abs(a[i].h - b[i].h) > 0.5F)
        return false;
    return true;
  };
  if (same(rects, w.inputRects)) return;
  w.inputRects = std::move(rects);
  applyInputRegion(w);  // double-buffered: lands with the next commit (swap)
}

// Pointer on a widget surface (outside the editor): forwarded to the widget.
bool App::widgetPointer(PointerEvent::Type type, wl_surface* s, double x, double y, uint32_t button) {
  if (saverPointer(type, s)) return true;
  if (type == PointerEvent::Enter) m_hoverWidget = widgetBySurface(s);
  Widget* w = m_hoverWidget;
  if (!w || !w->impl) return false;
  if (type != PointerEvent::Press && type != PointerEvent::Release) {
    const double rawX = x, rawY = y;
    if (!w->impl->fullscreen()) {
      // surface px -> the widget's own coordinates (identity unless turned)
      const Box b = surfaceBox(w->cfg);
      toLocal(w->cfg, x + b.x, y + b.y, x, y);
      m_outPx = static_cast<double>(w->compositorX) + rawX;
      m_outPy = static_cast<double>(w->compositorY) + rawY;
    } else {
      m_outPx = rawX;
      m_outPy = rawY;
    }
    m_px = x;
    m_py = y;
  }
  PointerEvent ev;
  ev.type = type;
  ev.x = static_cast<float>(type == PointerEvent::Press || type == PointerEvent::Release ? m_px : x);
  ev.y = static_cast<float>(type == PointerEvent::Press || type == PointerEvent::Release ? m_py : y);
  ev.outX = static_cast<float>(m_outPx);
  ev.outY = static_cast<float>(m_outPy);
  ev.hasOut = true;
  ev.hasRel = (m_relPointer != nullptr);
  ev.button = button;
  if (w->impl->onPointer(ev)) {
    w->needsRender = true;
    w->drewEmpty = false;
    // Move roaming surfaces (pet) immediately on drag, synchronized via wl_display_sync
    if (!m_edit) commitRoamingOffset(*w);
  }
  if (type == PointerEvent::Leave) {
    m_hoverWidget = nullptr;
  } else {
    const char* want = w->impl->cursor();
    setCursor(std::string_view(want) == "pointer" ? "pointer" : "default");
  }
  return true;
}

void App::onRelativeMotion(double dx, double dy) {
  if (m_edit || !m_hoverWidget || !m_hoverWidget->impl) return;
  PointerEvent ev;
  ev.type = PointerEvent::RelMotion;
  ev.x = static_cast<float>(dx);
  ev.y = static_cast<float>(dy);
  ev.hasRel = true;
  if (m_hoverWidget->impl->onPointer(ev)) {
    m_hoverWidget->needsRender = true;
    m_hoverWidget->drewEmpty = false;
    commitRoamingOffset(*m_hoverWidget);
  }
}

void App::onToplevelConfigure(Widget* w, xdg_surface* s, uint32_t serial) {
  xdg_surface_ack_configure(s, serial);
  const bool full = w->impl && w->impl->fullscreen();
  const Box b = full ? Box{0, 0, static_cast<int>(w->output->logicalW()), static_cast<int>(w->output->logicalH())} : surfaceBox(w->cfg);
  sizeBuffer(*w, b.w, b.h);
  w->configured = true;
  w->needsRender = true;
  w->drewEmpty = false;
}

void App::onLayerConfigure(Widget* w, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t width, uint32_t height) {
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  const int nw = width ? static_cast<int>(width) : w->cfg.width;
  const int nh = height ? static_cast<int>(height) : w->cfg.height;
  sizeBuffer(*w, nw, nh);
  w->configured = true;
  w->needsRender = true;
  w->drewEmpty = false;
}

float App::initialScale(const Output* o) const {
  // until the compositor says: the output's pixels per logical px
  if (o && o->logW > 0 && o->modeW > 0) return static_cast<float>(o->modeW) / static_cast<float>(o->logW);
  return o ? static_cast<float>(o->scale) : 1.0F;
}

// device px per logical px of the buffer: a costly widget may draw at the
// performance profile's reduced resolution (the viewport scales it up)
static float bufferScale(const Widget& w) { return w.scale * (w.viewport ? w.renderScale : 1.0F); }
static float bufferScale(const EditSurface& e) { return e.scale; }

// (re)sizes the buffer behind a surface of nw x nh logical px
template <class S> void App::sizeBuffer(S& x, int nw, int nh) {
  const int bw = std::max(1, static_cast<int>(std::lround(nw * bufferScale(x))));
  const int bh = std::max(1, static_cast<int>(std::lround(nh * bufferScale(x))));
  if (x.viewport) wp_viewport_set_destination(x.viewport, nw, nh);
  if (!x.eglWindow) {
    x.eglWindow = wl_egl_window_create(x.surface, bw, bh);
    x.eglSurface = eglCreatePlatformWindowSurface(m_egl, m_eglConfig, x.eglWindow, nullptr);
    eglMakeCurrent(m_egl, x.eglSurface, x.eglSurface, m_eglContext);
    eglSwapInterval(m_egl, 0);  // pacing comes from frame callbacks
  } else if (bw != x.bufW || bh != x.bufH) {
    wl_egl_window_resize(x.eglWindow, bw, bh, 0, 0);
  }
  x.w = nw;
  x.h = nh;
  x.bufW = bw;
  x.bufH = bh;
}

void App::onPreferredScale(Widget* w, EditSurface* e, float scale) {
  if (scale <= 0) return;
  US_DEBUG("preferred scale {:.4f} for {}", scale, w ? w->cfg.id : std::string("editor"));
  if (w && std::abs(w->scale - scale) > 1e-4F) {
    w->scale = scale;
    if (w->eglWindow) sizeBuffer(*w, w->w, w->h);
    w->needsRender = true;
    w->drewEmpty = false;
  }
  if (e && std::abs(e->scale - scale) > 1e-4F) {
    e->scale = scale;
    if (e->eglWindow) sizeBuffer(*e, e->w, e->h);
    e->needsRender = true;
  }
}

void App::onLayerClosed(Widget* w) {
  destroySurface(*w);
  w->output = nullptr;
}

void App::onFrameDone(Widget* w) {
  // keep drawing while the picture moves; otherwise stay asleep
  TickContext ctx;
  ctx.now = nowSeconds();
  ctx.audio = audioFrame();
  ctx.media = &m_media;
  ctx.weather = &m_weather;
  if ((w->impl && w->impl->animating(ctx)) || m_drag != Drag::None) w->needsRender = true;
}

// The shared audio input: analyser bands normalised to 0..1 (or the demo).
AudioFrame App::audioFrame(const Widget* w) {
  static std::vector<float> bands;
  AudioFrame f;
  // while editing in silence the looks move on the demo spectrum; so does a
  // visualizer whose "nothing playing" mode is demo
  const bool audioIdle = !m_audioOk || m_audio.idle();
  const bool idleDemo = w && m_nothingPlaying && idleModeOf(*w) == "demo";
  const bool demo = m_demo || (m_edit && audioIdle) || idleDemo;
  const bool silent = !demo && audioIdle;
  const auto& vals = demo ? m_demoBands : m_audio.values();
  bands.resize(vals.size());
  for (size_t i = 0; i < vals.size(); ++i) bands[i] = silent ? 0.0F : vals[i] / 0.9F;
  f.bands = &bands;
  f.silent = silent;
  if (!demo && m_audioOk && w && w->impl && w->impl->usesStereo())
    f.stereo = m_audio.stereo(nowSeconds());
  f.energy = silent ? 0.0 : (demo ? 0.3 : m_audio.energy());
  if (!demo && m_audioOk) {
    f.onsets = true;
    f.kicks = m_audio.kickCount();
    f.kickStrength = m_audio.kickStrength();
    f.kickAge = m_audio.kickAge();
  }
  return f;
}

// a visualizer's behaviour with nothing playing: its own "idle" option, or
// [general] idle when that is "auto" (or unset)
static constexpr double kIdleGrace = 0.35;

std::string App::idleModeOf(const Widget& w) const {
  if (!w.impl || !w.impl->usesAudio()) return "show";
  const std::string own = w.cfg.options["idle"].value_or(std::string("auto"));
  return own == "show" || own == "hide" || own == "demo" ? own : m_config.idle;
}

// "Nothing playing" = no sound for kIdleGrace; sound brings everything
// back at once. Hidden visualizers fade out and
// stop drawing; editing always shows them.
void App::updateIdle(double now) {
  // silence straight from the level (the analyser itself waits a second
  // before calling itself idle), with a third of a second of grace
  const bool silentNow = !m_audioOk || m_audio.idle() || m_audio.energy() < 0.004;
  if (!silentNow) m_silentSince = -1;
  else if (m_silentSince < 0) m_silentSince = now;
  const bool nothing = silentNow && now - m_silentSince > kIdleGrace;
  if (nothing != m_nothingPlaying) {
    m_nothingPlaying = nothing;
    US_DEBUG("{}", nothing ? "nothing playing" : "music back");
  }
  for (auto& w : m_widgets) {
    if (!w->impl || !w->impl->usesAudio()) continue;
    const std::string mode = idleModeOf(*w);
    const bool hide = m_nothingPlaying && mode == "hide" && !m_edit && !m_demo;
    const int state = hide ? 1 : (m_nothingPlaying && mode == "demo") ? 2 : 0;
    w->impl->setHidden(hide);
    if (state != w->idleState) {
      // a nudge on the change only: the fade (or the demo) then keeps the
      // frames coming by itself, and a faded-out widget stops drawing
      w->idleState = state;
      w->needsRender = true;
      w->drewEmpty = false;
    }
  }
}

// ── performance ─────────────────────────────────────────────────────────────
// [general] performance picks a level (perf.hpp); "auto" lets the governor
// move it by the measured load. Once a second: the battery (every 10 s), the
// load of the last second, the level, and which widgets are costly enough to
// draw at the level's reduced resolution.

int App::fpsOf(const Widget& w) const {
  const int f = std::max(1, w.impl ? w.impl->fps() : 60);
  const int cap = perfKnobs().fpsCap;
  return cap > 0 ? std::min(f, cap) : f;
}

bool App::audioWanted(double now) const {
  if (m_edit) return true;
  for (const auto& w : m_saver)
    if (w->impl && w->impl->usesAudio() && w->surface) return true;
  for (const auto& w : m_widgets) {
    if (!w->impl || !w->impl->usesAudio() || w->cfg.hidden || !w->surface) continue;
    // a frame asked for and not given for a second: the compositor is not
    // showing it (a window covers it)
    if (w->frameCb && now - w->frameAskedAt > 1.0) continue;
    return true;
  }
  return false;
}

void App::beginGpuTiming(Widget& w) {
  if (!m_timerQueries) return;
  if (!w.gpuQuery[0]) glGenQueries(3, w.gpuQuery);
  for (int i = 0; i < 3; ++i)
    if (!w.gpuPending[i]) {
      glBeginQuery(GL_TIME_ELAPSED_EXT, w.gpuQuery[i]);
      w.gpuPending[i] = true;
      // the resolution it is drawn at; negative while the query is still open
      w.gpuQueryScale[i] = -std::max(0.05F, w.viewport ? w.renderScale : 1.0F);
      return;
    }
}

void App::collectGpuTiming(Widget& w) {
  if (!m_timerQueries || !w.gpuQuery[0]) return;
  GLint disjoint = 0;  // the GPU changed clocks or was reset: the times are not trustworthy
  glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
  for (int i = 0; i < 3; ++i) {
    if (!w.gpuPending[i] || w.gpuQueryScale[i] < 0) continue;
    GLuint ready = 0;
    glGetQueryObjectuiv(w.gpuQuery[i], GL_QUERY_RESULT_AVAILABLE, &ready);
    if (!ready) continue;
    GLuint64 ns = 0;
    g_queryResult64(w.gpuQuery[i], GL_QUERY_RESULT, &ns);
    w.gpuPending[i] = false;
    if (disjoint) continue;
    m_perfGpuNs += static_cast<double>(ns);
    const double rs = w.gpuQueryScale[i];
    const double fullMs = static_cast<double>(ns) * 1e-6 / (rs * rs);  // as if drawn at full resolution
    w.gpuMs = w.gpuMs <= 0 ? fullMs : w.gpuMs * 0.9 + fullMs * 0.1;
  }
}

void App::applyPerfLevel(PerfLevel level, const std::string& reason) {
  m_perfReason = reason;
  if (level == m_perfLevel) return;
  US_INFO("performance: {} ({})", perfLevelName(level), reason);
  m_perfLevel = level;
  setPerfKnobs(knobsFor(level));
  for (auto& w : m_widgets) {
    w->needsRender = true;
    w->drewEmpty = false;
  }
}

void App::updatePerf(double now) {
  // the battery: a file read every 10 s (no UPower needed)
  if (now - m_batteryAt >= 10) {
    m_batteryAt = now;
    m_onBattery = onBattery();
  }
  const std::string& mode = m_config.performance;
  const std::string& bat = m_config.onBattery;
  const bool lower = m_onBattery && bat == "lower", eco = m_onBattery && bat == "eco";
  const std::string key = std::format("{}/{}/{}", mode, bat, m_onBattery);
  const bool reconfigured = key != m_perfConfigured;
  if (reconfigured) {
    m_perfConfigured = key;
    // auto: from high down to eco; one step less on battery
    const PerfLevel ceiling = eco ? PerfLevel::Eco : lower ? PerfLevel::Balanced : PerfLevel::High;
    if (m_perfMark == 0) m_governor.reset(ceiling, PerfLevel::Eco, ceiling);
    else m_governor.setCeiling(ceiling);
  }
  if (const auto fixed = parsePerfLevel(mode)) {
    PerfLevel l = *fixed;
    if (eco) l = PerfLevel::Eco;
    else if (lower && l > PerfLevel::Eco) l = static_cast<PerfLevel>(static_cast<int>(l) - 1);
    applyPerfLevel(l, m_onBattery && bat != "keep" ? "chosen, on battery" : "chosen");
  } else if (reconfigured) {
    applyPerfLevel(m_governor.level(), m_onBattery && bat != "keep" ? "auto, on battery" : "auto");
  }
  if (m_perfMark == 0) m_perfMark = now;
  if (now - m_perfMark < 1.0) return;
  const double span = now - m_perfMark;
  m_perfMark = now;
  m_gpuBusy = m_perfGpuNs * 1e-9 / span;
  m_cpuBusy = m_perfCpu / span;
  const bool active = m_perfActive && !m_edit;  // the editor's demo spectrum is not the desktop's load
  m_perfGpuNs = m_perfCpu = 0;
  m_perfActive = false;
  if (!parsePerfLevel(mode)) {
    const PerfLevel before = m_governor.level();
    const PerfLevel l = m_governor.sample(now, m_gpuBusy, m_cpuBusy, active);
    if (l != before)
      applyPerfLevel(l, std::format("auto: GPU {:.0f} %, CPU {:.0f} % of the time", m_gpuBusy * 100, m_cpuBusy * 100));
  }
  // costly widgets (by their own GPU time) draw at the level's resolution
  const float scale = perfKnobs().renderScale;
  for (auto& w : m_widgets) {
    if (w->gpuMs > 1.2) w->heavy = true;
    else if (w->gpuMs < 0.8) w->heavy = false;
    const float want = w->heavy && !(w->impl && w->impl->keepsResolution()) ? scale : 1.0F;
    if (w->viewport && w->eglWindow && std::abs(want - w->renderScale) > 1e-3F) {
      w->renderScale = want;
      sizeBuffer(*w, w->w, w->h);
      w->needsRender = true;
      w->drewEmpty = false;
    }
  }
}

std::string App::perfStatus() const {
  const PerfKnobs& k = perfKnobs();
  std::string s = std::format("performance={} level={} ({}) battery={} on_battery={}\n", m_config.performance, perfLevelName(m_perfLevel),
                              m_perfReason, m_onBattery ? "yes" : "no", m_config.onBattery);
  s += std::format("load: GPU {:.1f} % CPU {:.1f} % (last second{}) audio analysis {}\n", m_gpuBusy * 100, m_cpuBusy * 100,
                   m_timerQueries ? "" : "; no GPU timer queries", m_audioOk ? (m_audioPaused ? "paused" : "on") : "off");
  s += std::format("knobs: fps {} · resolution of costly widgets {:.0f} % · particles {:.0f} % · simulation {} Hz · quality {} · "
                   "trails {:.0f} % · bloom {} · msaa {}\n",
                   k.fpsCap > 0 ? std::to_string(k.fpsCap) : std::string("as asked"), k.renderScale * 100, k.particles * 100, k.simHz,
                   k.quality, k.trails * 100, k.bloom ? "on" : "off", k.msaa);
  for (const auto& w : m_widgets) {
    if (!w->surface) continue;
    // gpu: ms per frame as if drawn at full resolution (what decides "heavy")
    s += std::format("  {} gpu_full={:.2f}ms{} scale={:.2f} fps={}\n", w->cfg.id, w->gpuMs, w->heavy ? " heavy" : "", w->renderScale, fpsOf(*w));
  }
  return s;
}

void App::render(Widget& w) {
  if (!w.configured || w.eglSurface == EGL_NO_SURFACE || w.frameCb || !w.impl) return;
  // the CPU this frame costs (tick + draw), for the performance governor
  struct CpuMeter {
    App& app;
    double t0 = threadCpuSeconds();
    ~CpuMeter() {
      app.m_perfCpu += threadCpuSeconds() - t0;
      app.m_perfActive = true;
    }
  } cpuMeter{*this};
  const double now = nowSeconds();
  const double dt = w.lastTick > 0 ? std::min(0.1, now - w.lastTick) : 1.0 / 60;
  w.lastTick = now;

  TickContext tctx;
  tctx.now = now;
  tctx.dt = dt;
  tctx.audio = audioFrame(&w);
  tctx.media = &m_media;
  tctx.weather = &m_weather;
  tctx.userAway = m_userAway;
  tctx.focus = m_focusText;
  tctx.editing = m_edit;
  for (const auto& o : m_widgets)  // the place the weather widget names
    if (o->cfg.type == "weather")
      if (auto p = o->cfg.options["location"].value<std::string>(); p && !p->empty()) {
        tctx.weatherPlace = *p;
        break;
      }
  {
    const Box hb = surfaceBox(w.cfg);
    tctx.box = {static_cast<float>(hb.x), static_cast<float>(hb.y), static_cast<float>(hb.w), static_cast<float>(hb.h)};
    tctx.outputW = w.output ? w.output->logicalW() : 0;
    tctx.outputH = w.output ? w.output->logicalH() : 0;
  }
  std::vector<Rect> windows;  // its output's windows, in its output's own coordinates
  if (w.impl->wantsWindows() && w.output && m_windowFeed.fd() >= 0) {
    for (const WindowBox& b : m_windowFeed.windows())
      if (b.output == w.output->name)
        windows.push_back({static_cast<float>(b.x - w.output->logX), static_cast<float>(b.y - w.output->logY), static_cast<float>(b.w),
                           static_cast<float>(b.h)});
    tctx.windows = &windows;
  }
  if (!m_edit && w.cfg.type == "pet") {
    const auto shelterId = w.cfg.options["rain_shelter"].value_or(std::string());
    if (!shelterId.empty())
      for (const auto& candidate : m_widgets) {
        if (candidate->cfg.id != shelterId || candidate->output != w.output || candidate->cfg.hidden ||
            candidate->cfg.type != "diorama" || candidate->cfg.options["style"].value_or(std::string()) != "rainy_room")
          continue;
        const auto place = candidate->cfg.options["weather_location"].value_or(tctx.weatherPlace);
        if (dioramaRain(&m_weather, place.empty() ? tctx.weatherPlace : place)) {
          const Box room = surfaceBox(candidate->cfg);
          tctx.rainShelter = {static_cast<float>(room.x), static_cast<float>(room.y), static_cast<float>(room.w),
                              static_cast<float>(room.h)};
        }
        break;
      }
  }
  w.impl->tick(tctx);
  // a widget that roams (the pet): its surface goes where it is, or home while editing
  commitRoamingOffset(w);
  // after the tick: what it just showed is not what it waits for next (an
  // animation's next frame, not the one it has put up)
  w.wakeAt = w.impl->nextWakeup(now);

  const bool show = w.impl->visible();
  if (!show && w.drewEmpty) {
    // nothing to draw, but it keeps ticking at its own rate (no frame
    // callback paces it now): the demo's kicks are read from one tick to the
    // next and are lost at the main loop's pace
    w.lastRender = now;
    w.needsRender = false;
    return;
  }

  eglMakeCurrent(m_egl, w.eglSurface, w.eglSurface, m_eglContext);
  collectGpuTiming(w);
  beginGpuTiming(w);
  // A turned widget draws its own box off-screen, then that picture is laid
  // on the surface at its angle; the depth mask comes after, in output space.
  const bool turn = show && !w.impl->fullscreen() && rotated(w.cfg);
  if (turn) {
    const int tw = std::max(1, static_cast<int>(std::lround(w.cfg.width * bufferScale(w))));
    const int th = std::max(1, static_cast<int>(std::lround(w.cfg.height * bufferScale(w))));
    if (!w.rtFbo || w.rtW != tw || w.rtH != th) {
      if (!w.rtTex) glGenTextures(1, &w.rtTex);
      glBindTexture(GL_TEXTURE_2D, w.rtTex);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      if (!w.rtFbo) glGenFramebuffers(1, &w.rtFbo);
      glBindFramebuffer(GL_FRAMEBUFFER, w.rtFbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, w.rtTex, 0);
      w.rtW = tw;
      w.rtH = th;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, w.rtFbo);
    glViewport(0, 0, tw, th);
  } else {
    glViewport(0, 0, w.bufW, w.bufH);
  }
  glClearColor(w.clear.r * w.clear.a, w.clear.g * w.clear.a, w.clear.b * w.clear.a, w.clear.a);
  glClear(GL_COLOR_BUFFER_BIT);
  const float ow = w.output ? w.output->logicalW() : 1920.0F;
  const float oh = w.output ? w.output->logicalH() : 1080.0F;
  if (show) {
    DrawContext dctx;
    dctx.w = static_cast<float>(turn ? w.cfg.width : w.w);
    dctx.h = static_cast<float>(turn ? w.cfg.height : w.h);
    dctx.outputW = ow;
    dctx.outputH = oh;
    dctx.scale = bufferScale(w);
    dctx.text = &m_text;
    dctx.media = &m_media;
    dctx.now = now;
    if (w.output) dctx.wallpaper = m_noctalia.state().wallpaperFor(w.output->name);
    dctx.fillMode = m_noctalia.state().fillMode;
    // a scene standing for this output's wallpaper moves: nothing still to redraw over it
    dctx.movingWallpaper = m_motion || (w.output && m_noctalia.state().sceneOutputs.contains(w.output->name) && !w.impl->stillWallpaper().size());
    if (w.impl->wantsDepth() && w.output && !depthLocked())
      if (const DepthMask* m = m_depth.get(w.output->name)) {
        dctx.depthField = m->activeField();
        // its own plane (the inspector's "Depth plane"), as the cut of the widget itself
        dctx.depthLevel = static_cast<float>(w.cfg.depthLevel > 0 ? w.cfg.depthLevel / 100.0 : depthThreshold());
        dctx.depthFeather = static_cast<float>(depthFeather());
        dctx.effectMasks = m_depth.effectMasks(w.output->name);
        dctx.effectMasksUsed = dctx.effectMasks ? m_depth.effectMasksUsed(w.output->name) : 0;
      }
    m_media.uploadPending();
    try {
      w.impl->draw(dctx);
    } catch (const std::exception& ex) {
      // a broken look must not take the daemon (and every other widget) down
      US_ERROR("widget {}: draw failed: {}", w.cfg.id, ex.what());
    }
    // what it learnt while drawing (a new wallpaper still decoding) may
    // bring its next wake-up closer
    w.wakeAt = std::min(w.wakeAt, w.impl->nextWakeup(now));
    if (turn) {
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glViewport(0, 0, w.bufW, w.bufH);
      glClear(GL_COLOR_BUFFER_BIT);
      const Box b = surfaceBox(w.cfg);
      try {
        if (w.cfg.meshed) {
          m_meshBlit.draw(w.rtTex, static_cast<float>(w.w), static_cast<float>(w.h), meshVertices(w.cfg, b.x, b.y),
                          meshSteps(w.cfg));
        } else if (warped(w.cfg)) {
          const Homography toUv = surfaceToUv(w.cfg);
          m_warpBlit.draw(w.rtTex, static_cast<float>(w.w), static_cast<float>(w.h), toUv.m);
        } else
        m_blit.draw(w.rtTex, static_cast<float>(w.w), static_cast<float>(w.h),
                    static_cast<float>(w.cfg.x + w.cfg.width / 2.0 - b.x), static_cast<float>(w.cfg.y + w.cfg.height / 2.0 - b.y),
                    static_cast<float>(w.cfg.width), static_cast<float>(w.cfg.height), static_cast<float>(w.cfg.rotation));
      } catch (const std::exception& ex) {
        US_ERROR("widget {}: rotated blit failed: {}", w.cfg.id, ex.what());
      }
    }
    const bool clone = w.cfg.type == "shape" && w.cfg.options["fill"].value_or(std::string()) == "wallpaper_clone";
    if (w.cfg.depth && !clone && w.output && !depthLocked() && !w.impl->overlay()) {  // a scene has no mask that fits (nor a pet that roams)
      if (const DepthMask* m = m_depth.get(w.output->name)) {
        MaskParams mp;
        mp.surfaceW = static_cast<float>(w.w);
        mp.surfaceH = static_cast<float>(w.h);
        const Box b = surfaceBox(w.cfg);
        mp.offsetX = w.impl->fullscreen() ? 0.0F : static_cast<float>(b.x);
        mp.offsetY = w.impl->fullscreen() ? 0.0F : static_cast<float>(b.y);
        mp.outputW = ow;
        mp.outputH = oh;
        mp.imageW = static_cast<float>(m->imageW);
        mp.imageH = static_cast<float>(m->imageH);
        mp.fillMode = m_noctalia.state().fillMode;
        // the refined field (or active dynamic video frame) cut at this widget's plane
        mp.field = m->activeField();
        mp.level = static_cast<float>(w.cfg.depthLevel > 0 ? w.cfg.depthLevel / 100.0 : depthThreshold());
        mp.feather = static_cast<float>(depthFeather());
        try {
          m_maskPass.draw(mp);
        } catch (const std::exception& ex) {
          US_ERROR("depth mask pass failed: {}", ex.what());
        }
      }
    }
  }
  w.drewEmpty = !show;
  for (int i = 0; i < 3; ++i)  // the query begun above ends with the frame's GL work
    if (w.gpuPending[i] && w.gpuQueryScale[i] < 0) {
      glEndQuery(GL_TIME_ELAPSED_EXT);
      w.gpuQueryScale[i] = -w.gpuQueryScale[i];
    }
  updateInputRegion(w);
  w.frameAskedAt = now;
  w.frameCb = wl_surface_frame(w.surface);
  wl_callback_add_listener(w.frameCb, &kFrame, new WidgetCtx{this, &w});
  eglSwapBuffers(m_egl, w.eglSurface);
  w.lastRender = now;
  w.needsRender = false;
  ++w.frames;
  if (now - w.markAt >= 1.0) {
    w.fpsMeasured = (w.frames - w.framesAtMark) / (now - w.markAt);
    w.framesAtMark = w.frames;
    w.markAt = now;
  }
}

// ── edit mode ───────────────────────────────────────────────────────────────
// While editing, a transparent fullscreen surface on the overlay layer takes
// the pointer and keyboard. Pointer positions on it are output coordinates,
// so dragging never depends on where the (moving) widget surface is.

void App::setEditMode(bool on) {
  if (on == m_edit) return;
  if (on && !m_placesLoaded) loadPanelPlaces();
  m_edit = on;
  if (on && m_ruleActive) updateDesktopRules(nowSeconds());
  m_ruleCheckAt = 0;
  for (auto& widget : m_widgets)
    if (widget->cfg.options["scene_preview"].value_or(-1.0) >= 0) widget->needsRender = true;
  m_drag = Drag::None;
  m_groupMove = false;
  m_cleanPreview = false;
  m_cleanPreviewHold = false;
  commitNumEdit();
  commitField();
  commitLayerRename();
  m_pointerWidget = nullptr;
  m_pointerEdit = nullptr;
  m_repeatKey = 0;
  m_galleryOpen = false;
  m_helpOpen = false;
  m_guideOpen = false;
  m_savesOpen = false;
  if (m_addPicker == "shape") m_addPicker.clear();
  m_sceneDraft.reset();
  m_sceneField.clear();
  m_sceneAnimationInspector = false;
  m_fontPickFor.clear();
  closeColorPick();
  closeWallpaperPatch();
  m_confirmDelete.clear();
  if (!on) {
    endNote();
    commitRename();
    setPaintMode(false);
  }
  m_uiHover = -1;
  m_guidesV.clear();
  m_guidesH.clear();
  if (on && !m_selected)
    for (auto& w : m_widgets)
      if (w->impl && !w->impl->fullscreen()) {
        m_selected = w.get();
        break;
      }
  if (on) {
    for (auto& o : m_outputs) createEditSurface(o.get());
  } else {
    for (auto& e : m_editSurfaces) destroyEditSurface(*e);
    m_editSurfaces.clear();
  }
  US_INFO("edit mode {}", on ? "on" : "off");
}

void App::createEditSurface(Output* o) {
  auto e = std::make_unique<EditSurface>();
  e->output = o;
  e->surface = wl_compositor_create_surface(m_compositor);
  if (fractional()) {
    e->scale = initialScale(o);
    e->viewport = wp_viewporter_get_viewport(m_viewporter, e->surface);
    e->fraction = wp_fractional_scale_manager_v1_get_fractional_scale(m_fractional, e->surface);
    wp_fractional_scale_v1_add_listener(e->fraction, &kEditScale, new EditCtx{this, e.get()});
  } else {
    e->scale = static_cast<float>(o->scale);
    wl_surface_set_buffer_scale(e->surface, o->scale);
  }
  if (toplevels()) {
    // a window the size of its output, which the extension lays over the
    // whole monitor, above the rest (not fullscreen: mutter would paint black
    // under a fullscreen window and hide the desktop the editor is about)
    e->xsurf = xdg_wm_base_get_xdg_surface(m_wmBase, e->surface);
    xdg_surface_add_listener(e->xsurf, &kEditXdg, new EditCtx{this, e.get()});
    e->top = xdg_surface_get_toplevel(e->xsurf);
    xdg_toplevel_add_listener(e->top, &kTop, nullptr);
    xdg_toplevel_set_app_id(e->top, "dev.undershell.editor");
    xdg_toplevel_set_title(e->top, ("undershell|editor|" + o->name).c_str());
    xdg_toplevel_set_min_size(e->top, static_cast<int>(o->logicalW()), static_cast<int>(o->logicalH()));
    xdg_toplevel_set_max_size(e->top, static_cast<int>(o->logicalW()), static_cast<int>(o->logicalH()));
    wl_surface_commit(e->surface);
    m_editSurfaces.push_back(std::move(e));
    return;
  }
  e->layer = zwlr_layer_shell_v1_get_layer_surface(m_layerShell, e->surface, o->wl, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                                   "undershell-editor");
  zwlr_layer_surface_v1_add_listener(e->layer, &kEditLayer, new EditCtx{this, e.get()});
  zwlr_layer_surface_v1_set_anchor(e->layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                                 ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
  zwlr_layer_surface_v1_set_size(e->layer, 0, 0);
  zwlr_layer_surface_v1_set_exclusive_zone(e->layer, -1);
  zwlr_layer_surface_v1_set_keyboard_interactivity(e->layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
  wl_surface_commit(e->surface);
  m_editSurfaces.push_back(std::move(e));
}

// A file chooser is an ordinary window, which the editor (an overlay holding
// the keyboard) would cover and starve of keys: while it is open the editor
// goes down under the windows and lets go of the keyboard.
void App::setEditorAside(bool aside) {
  for (auto& e : m_editSurfaces) {
    if (!e->layer) continue;
    if (zwlr_layer_surface_v1_get_version(e->layer) >= ZWLR_LAYER_SURFACE_V1_SET_LAYER_SINCE_VERSION)
      zwlr_layer_surface_v1_set_layer(e->layer, aside ? ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM : ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY);
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        e->layer, aside ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    wl_surface_commit(e->surface);
  }
}

void App::destroyEditSurface(EditSurface& e) {
  if (e.eglSurface != EGL_NO_SURFACE) {
    eglMakeCurrent(m_egl, EGL_NO_SURFACE, EGL_NO_SURFACE, m_eglContext);
    eglDestroySurface(m_egl, e.eglSurface);
    e.eglSurface = EGL_NO_SURFACE;
  }
  if (e.eglWindow) wl_egl_window_destroy(e.eglWindow);
  e.eglWindow = nullptr;
  if (e.frameCb) {
    delete static_cast<EditCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(e.frameCb)));
    wl_callback_destroy(e.frameCb);
    e.frameCb = nullptr;
  }
  if (e.fraction) {
    delete static_cast<EditCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(e.fraction)));
    wp_fractional_scale_v1_destroy(e.fraction);
    e.fraction = nullptr;
  }
  if (e.viewport) wp_viewport_destroy(e.viewport);
  e.viewport = nullptr;
  if (e.layer) zwlr_layer_surface_v1_destroy(e.layer);
  e.layer = nullptr;
  if (e.top) xdg_toplevel_destroy(e.top);
  e.top = nullptr;
  if (e.xsurf) {
    delete static_cast<EditCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(e.xsurf)));
    xdg_surface_destroy(e.xsurf);
  }
  e.xsurf = nullptr;
  if (e.surface) wl_surface_destroy(e.surface);
  e.surface = nullptr;
}

void App::onEditConfigure(EditSurface* e, zwlr_layer_surface_v1* ls, uint32_t serial, uint32_t width, uint32_t height) {
  zwlr_layer_surface_v1_ack_configure(ls, serial);
  const int nw = width ? static_cast<int>(width) : static_cast<int>(e->output->logicalW());
  const int nh = height ? static_cast<int>(height) : static_cast<int>(e->output->logicalH());
  sizeBuffer(*e, nw, nh);
  e->configured = true;
  e->needsRender = true;
}

void App::onEditToplevelConfigure(EditSurface* e, xdg_surface* s, uint32_t serial) {
  xdg_surface_ack_configure(s, serial);
  // the output's size, whatever the configure suggests
  sizeBuffer(*e, static_cast<int>(e->output->logicalW()), static_cast<int>(e->output->logicalH()));
  e->configured = true;
  e->needsRender = true;
}

void App::onEditFrameDone(EditSurface*) {}  // redraws are driven by markEditDirty()

void App::markEditDirty() {
  for (auto& e : m_editSurfaces) e->needsRender = true;
}

void App::renderEdit(EditSurface& e) {
  if (!e.configured || e.eglSurface == EGL_NO_SURFACE || e.frameCb) return;
  std::vector<EditRect> rects;
  int hover = -1, active = -1, selected = -1, handle = -1;
  Color accent = Color::fromHex("#e2342a");
  const bool multi = multiSelected();
  for (auto& w : m_widgets) {
    if (w->output != e.output || !w->impl || !w->surface) continue;
    if (w->impl->fullscreen()) {
      // a frame owns the screen: outline the whole output when it is selected
      if (w.get() == m_selected) {
        selected = static_cast<int>(rects.size());
        rects.push_back({6, 6, static_cast<float>(e.w) - 12, static_cast<float>(e.h) - 12});
      }
      continue;
    }
    if (warped(w->cfg)) continue;  // drawn as its quad by drawUi (perspective)
    const int idx = static_cast<int>(rects.size());
    if (w.get() == m_pointerWidget) (m_drag != Drag::None ? active : hover) = idx;
    if (w.get() == m_selected) selected = idx;
    if (w.get() == m_selected && !multi && !w->cfg.locked) handle = idx;  // several picked: the group's knob
    rects.push_back({static_cast<float>(w->cfg.x), static_cast<float>(w->cfg.y), static_cast<float>(w->cfg.width),
                     static_cast<float>(w->cfg.height), static_cast<float>(w->cfg.rotation), multi && isSelected(w.get())});
    accent = w->impl->accent();
  }
  eglMakeCurrent(m_egl, e.eglSurface, e.eglSurface, m_eglContext);
  glViewport(0, 0, e.bufW, e.bufH);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  try {
    if (!m_wallPatchPicking && !cleanPreview())
      m_overlay.draw(static_cast<float>(e.w), static_cast<float>(e.h), rects, hover, active, selected, accent,
                     m_gridOn ? static_cast<float>(m_config.gridSize) : 0.0F, m_guidesV, m_guidesH, handle);
    if (m_paintMode && !cleanPreview() && e.output) {
      // depth mode: tint what would cover the selected widget
      m_depth.get(e.output->name);
      if (DepthMask* m = m_depth.paintable(e.output->name); m && m->field) {
        MaskParams mp;
        mp.surfaceW = static_cast<float>(e.w);
        mp.surfaceH = static_cast<float>(e.h);
        mp.outputW = e.output->logicalW();
        mp.outputH = e.output->logicalH();
        mp.imageW = static_cast<float>(m->imageW);
        mp.imageH = static_cast<float>(m->imageH);
        mp.fillMode = m_noctalia.state().fillMode;
        mp.field = m->field;
        mp.level = previewPlane();
        mp.feather = static_cast<float>(depthFeather());
        if (m_zoom > 1.0001) {
          // zoomed: draw the wallpaper ourselves, magnified, under the tint
          mp.viewX = static_cast<float>(m_viewX);
          mp.viewY = static_cast<float>(m_viewY);
          mp.zoom = static_cast<float>(m_zoom);
          m_maskPass.drawWallpaper(mp, m_depth.wallpaperTexture(*m));
        }
        if (m_paintTarget > 0)  // an effect mask: where it is painted
          m_maskPass.drawChannelTint(mp, m_depth.effectMasks(e.output->name), m_paintTarget - 1, Color{accent.r, accent.g, accent.b, 0.5F});
        else
          m_maskPass.drawTint(mp, Color{accent.r, accent.g, accent.b, 0.42F});
      }
    }
    // placing a pinned corner: a loupe of the wallpaper under it
    m_loupe = {};
    if (m_drag == Drag::Pin && m_selected && handPlaced(m_selected->cfg) && m_pinCorner >= 0 && e.output == m_selected->output) {
      m_depth.get(e.output->name);  // uploads the field and image even when no widget uses depth
      if (DepthMask* m = m_depth.paintable(e.output->name); m && m->field) {
        const float cx = static_cast<float>(handlePoints(m_selected->cfg)[2 * m_pinCorner]);
        const float cy = static_cast<float>(handlePoints(m_selected->cfg)[2 * m_pinCorner + 1]);
        const float L = 190;
        // beside the pointer, away from the screen edge
        float lx = cx + 40, ly = cy - 40 - L;
        if (lx + L > e.w - 8) lx = cx - 40 - L;
        if (ly < 8) ly = cy + 40;
        m_loupe = {lx, ly, L, L};
        MaskParams mp;
        mp.surfaceW = static_cast<float>(e.w);
        mp.surfaceH = static_cast<float>(e.h);
        mp.outputW = e.output->logicalW();
        mp.outputH = e.output->logicalH();
        mp.imageW = static_cast<float>(m->imageW);
        mp.imageH = static_cast<float>(m->imageH);
        mp.fillMode = m_noctalia.state().fillMode;
        mp.viewX = cx;
        mp.viewY = cy;
        mp.zoom = 5;
        mp.viewAtX = lx + L / 2;
        mp.viewAtY = ly + L / 2;
        glEnable(GL_SCISSOR_TEST);
        glScissor(static_cast<GLint>(std::lround(lx * e.scale)), static_cast<GLint>(std::lround((e.h - ly - L) * e.scale)),
                  static_cast<GLsizei>(std::lround(L * e.scale)), static_cast<GLsizei>(std::lround(L * e.scale)));
        m_maskPass.drawWallpaper(mp, m_depth.wallpaperTexture(*m));
        glDisable(GL_SCISSOR_TEST);
      }
    }
    drawEditorText(e);
  } catch (const std::exception& ex) {
    US_ERROR("editor canvas failed: {}", ex.what());
  }
  e.frameCb = wl_surface_frame(e.surface);
  wl_callback_add_listener(e.frameCb, &kEditFrame, new EditCtx{this, &e});
  eglSwapBuffers(m_egl, e.eglSurface);
  e.needsRender = false;
}

EditSurface* App::editBySurface(wl_surface* s) {
  for (auto& e : m_editSurfaces)
    if (e->surface == s) return e.get();
  return nullptr;
}

Widget* App::widgetBySurface(wl_surface* s) {
  for (auto& w : m_widgets)
    if (w->surface == s) return w.get();
  return nullptr;
}

void App::setCursor(const char* name) {
  if (!m_pointer || !m_cursorTheme || !m_cursorSurface) return;
  wl_cursor* c = wl_cursor_theme_get_cursor(m_cursorTheme, name);
  if (!c) c = wl_cursor_theme_get_cursor(m_cursorTheme, "left_ptr");
  if (!c || c->image_count == 0) return;
  wl_cursor_image* img = c->images[0];
  wl_surface_attach(m_cursorSurface, wl_cursor_image_get_buffer(img), 0, 0);
  wl_surface_damage(m_cursorSurface, 0, 0, static_cast<int>(img->width), static_cast<int>(img->height));
  wl_surface_commit(m_cursorSurface);
  wl_pointer_set_cursor(m_pointer, m_pointerSerial, m_cursorSurface, static_cast<int>(img->hotspot_x),
                        static_cast<int>(img->hotspot_y));
}

// ── commands ────────────────────────────────────────────────────────────────

// ── setting the wallpaper (wallset.hpp) ────────────────────────────────────

namespace {
// this user's processes called `name` (their comm)
std::vector<pid_t> processesNamed(const std::string& name) {
  std::vector<pid_t> pids;
  std::error_code ec;
  const uid_t me = getuid();
  for (const auto& e : fs::directory_iterator("/proc", ec)) {
    const std::string n = e.path().filename().string();
    if (n.empty() || !std::isdigit(static_cast<unsigned char>(n[0]))) continue;
    struct stat st{};
    if (::stat(e.path().c_str(), &st) != 0 || st.st_uid != me) continue;
    std::ifstream f(e.path() / "comm");
    std::string comm;
    std::getline(f, comm);
    if (comm == name) pids.push_back(static_cast<pid_t>(std::stoi(n)));
  }
  return pids;
}
// the comm of a pid right now, "" if it is gone
std::string commOf(pid_t p) {
  std::ifstream f("/proc/" + std::to_string(p) + "/comm");
  std::string comm;
  std::getline(f, comm);
  return comm;
}
}  // namespace

std::string App::wallpaperSetter() const {
  // skwd or its fork draws (or hands the picture on to the shell): their daemon
  if (programRunning("undershell-walld")) return "undershell-wall";
  if (!processesNamed("skwd-walld").empty()) return "skwd";
  return m_noctalia.state().source;
}

// wallpaper-set <path> [output]: the program that draws the wallpaper is told
// to show <path> (on <output>, a connected screen's name, or on all)
std::string App::setWallpaper(const std::string& args) {
  std::string rest = args, output;
  rest.erase(0, rest.find_first_not_of(' '));
  while (!rest.empty() && rest.back() == ' ') rest.pop_back();
  if (const auto sp = rest.rfind(' '); sp != std::string::npos) {
    const std::string last = rest.substr(sp + 1);
    if (std::ranges::any_of(m_outputs, [&](const auto& o) { return o->name == last; })) {
      output = last;
      rest.resize(sp);
    }
  }
  std::string why;
  const std::string path = checkedWallpaperPath(rest, why);
  if (path.empty()) return "error: " + why;
  const std::string source = wallpaperSetter();
  const NoctaliaState& st = m_noctalia.state();
  const WallSet s = wallpaperSetCommands(source, path, output, {st.wallpaperByOutput, st.defaultWallpaper, st.fillMode});
  if (!s.error.empty()) return "error: " + s.error;
  if (!s.replaces.empty()) {
    m_endPids = processesNamed(s.replaces);
    m_endName = s.replaces;
    m_endPidsAt = nowSeconds() + 1.0;  // once the new one has drawn
  }
  for (const auto& a : s.commands) spawnArgv(a);
  US_INFO("wallpaper set through {}: {}{}", source, path, output.empty() ? "" : " on " + output);
  m_refreshNoctAt = nowSeconds() + 0.6;  // read it back (programs without a file to watch)
  return std::format("wallpaper set through {}{}", source, s.allOutputs ? " (it has one wallpaper for every screen)" : "");
}

std::string App::handleCommand(const std::string& cmd) {
  if (cmd == "ping") return "pong";
  if (cmd == "scene-bundle-status") return m_sceneBundleStatus.empty() ? "idle" : m_sceneBundleStatus;
  if (cmd.starts_with("scene-import ") || cmd.starts_with("scene-export "))
    return startSceneBundle(cmd.starts_with("scene-import "), cmd.substr(13));
  if (cmd == "scene-rules" || cmd.starts_with("scene-rules "))
    return sceneRulesCommand(cmd.size() > 12 ? cmd.substr(12) : std::string());
  if (cmd == "focus" || cmd.starts_with("focus ")) return focusCommand(cmd.size() > 6 ? cmd.substr(6) : std::string());
  if (cmd == "perf") return perfStatus();
  if (cmd.rfind("wallpaper-set ", 0) == 0) return setWallpaper(cmd.substr(14));
  if (cmd.rfind("perf ", 0) == 0) {  // perf auto|eco|balanced|high|ultra: [general] performance
    const std::string v = cmd.substr(5);
    if (v != "auto" && !parsePerfLevel(v)) return "error: usage: perf [auto|eco|balanced|high|ultra]";
    if (!Config::setGeneral(m_configPath, "performance", "\"" + v + "\"")) return "error: could not write the config";
    loadConfig();
    updatePerf(nowSeconds());
    return "performance " + v;
  }
  if (cmd == "edit") {
    setEditMode(!m_edit);
    return m_edit ? "edit on" : "edit off";
  }
  if (cmd == "edit-on") {
    setEditMode(true);
    return "edit on";
  }
  if (cmd == "edit-off") {
    setEditMode(false);
    return "edit off";
  }
  if (cmd.rfind("set ", 0) == 0) {
    // set <id|all> <key> <value>
    std::istringstream in(cmd.substr(4));
    std::string id, key, value;
    in >> id >> key;
    std::getline(in, value);
    value.erase(0, value.find_first_not_of(' '));
    if (id.empty() || key.empty() || value.empty()) return "error: usage: set <id|all> <key> <value>";
    // a plain key, and no control characters: nothing else can reach the file
    static const std::regex kKey("^[a-z][a-z0-9_]{0,63}$");
    if (!std::regex_match(key, kKey)) return "error: not an option name: " + key;
    if (std::ranges::any_of(value, [](char ch) { return static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f; }))
      return "error: control characters are not allowed in a value";
    // what a widget is, and the command it may run, change only in the file
    if (key == "id" || key == "type" || key == "music_app") return "error: " + key + " can only be changed in the config file";
    if (depthLocked() && (key == "depth" || key == "depth_level"))
      return "error: depth is locked while a scene is the wallpaper";
    // a number TOML reads as one, true/false, or else a string (quotes optional), escaped
    auto isNumber = [](const std::string& v) {
      try {
        const auto t = toml::parse("v = " + v);
        return t["v"].is_number();
      } catch (const std::exception&) {
        return false;
      }
    };
    std::string text = value;
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') text = text.substr(1, text.size() - 2);
    std::string quoted = "\"";
    for (char ch : text) {
      if (ch == '"' || ch == '\\') quoted += '\\';
      quoted += ch;
    }
    quoted += '"';
    const std::string toml = (value == "true" || value == "false" || isNumber(value)) ? value : quoted;
    int n = 0;
    // shape keys reshape the widget (presets, grid size), like the inspector
    const bool shapeKey = key == "warp" || key == "mesh_preset" || key == "mesh_amount" || key == "mesh_grid" || key == "mesh_between";
    for (auto& c : m_config.widgets) {
      if (id != "all" && c.id != id) continue;
      Widget* live = nullptr;
      if (!m_ruleActive)
        for (auto& w : m_widgets)
          if (w->cfg.id == c.id) live = w.get();
      if (live && (live->cfg.type == "text" || live->cfg.type == "lyrics" || live->cfg.type == "filter") && key == "style" &&
          toml.size() >= 2 && toml.front() == '"') {  // the style's keys reset too
        setTextStyle(*live, toml.substr(1, toml.size() - 2));
        ++n;
      } else if (shapeKey && live) {
        applyProp(*live, key, toml);
        ++n;
      } else {
        n += Config::setKey(m_configPath, c.id, key, toml) ? 1 : 0;
      }
    }
    if (n == 0) return "error: no widget '" + id + "'";
    m_reloadConfigAt = nowSeconds() + 0.05;
    return std::format("set {} = {} on {} widget(s)", key, toml, n);
  }
  if (cmd.rfind("add ", 0) == 0) {
    // add <type> [look]: a new widget centred on the first output
    std::istringstream in(cmd.substr(4));
    std::string type, look;
    in >> type >> look;
    if (!createWidget(type)) return "error: unknown widget type '" + type + "'";
    static const std::regex kLook("^[A-Za-z0-9_-]{0,64}$");
    if (!std::regex_match(look, kLook)) return "error: not a look: " + look;
    const std::string id = addWidget(type, look, INT32_MIN, INT32_MIN, false);
    return id.empty() ? "error: could not write the config" : "added " + id;
  }
  if (cmd.rfind("remove ", 0) == 0) {
    const std::string id = cmd.substr(7);
    for (auto& w : m_widgets)
      if (w->cfg.id == id) {
        if (!m_ruleProfile.empty() || (m_ruleActive && id.starts_with("@scene-wallpaper:")))
          return "error: cannot remove a widget from an automatic scene; pause the rules or open the editor";
        if (!removeWidget(*w)) return "error: could not remove widget '" + id + "'";
        return "removed " + id;
      }
    // disabled widgets have no instance: remove the block directly
    if (!Config::removeBlock(m_configPath, id)) return "error: no widget '" + id + "'";
    m_reloadConfigAt = nowSeconds() + 0.02;
    return "removed " + id;
  }
  if (cmd == "depth-model") {  // fetch the depth model (Depth Anything V2 Small, ~95 MB)
    if (DepthGen::helperPath().empty()) return "error: this build has no depth model support (built without ONNX Runtime)";
    if (!m_depthGen.model().empty()) return "the depth model is already there: " + m_depthGen.model();
    if (!m_depthGen.download()) return "already downloading";
    markEditDirty();
    return "downloading the depth model (~95 MB); `undershell msg status` shows how far";
  }
  if (cmd == "depth-video" || cmd.rfind("depth-video ", 0) == 0) {
    // depth-video [build [fps] [input_size] | clear | status]
    std::istringstream in(cmd.size() > 11 ? cmd.substr(12) : std::string());
    std::string sub;
    in >> sub;
    const std::string wall = currentVideoWallpaper();
    if (sub == "status") {
      if (wall.empty()) return "no video wallpaper on screen";
      const std::string sha = m_depth.sha256Of(wall);
      if (m_depthGen.videoComputing())
        return std::format("computing dynamic depth for {}: {:.0f} % ({}/{})", fs::path(m_depthGen.videoComputingPath()).filename().string(),
                           m_depthGen.videoProgress() * 100, m_depthGen.videoDone(), m_depthGen.videoTotal());
      const std::string usvd = DepthGen::findUsvd(sha);
      if (!usvd.empty()) {
        for (const auto& o : m_outputs)
          if (m_depth.hasVideoTrack(o->name))
            return std::format("dynamic depth active for {}: {}", fs::path(wall).filename().string(), m_depth.videoTrackInfo(o->name));
        return std::format("dynamic depth cached for {}", fs::path(wall).filename().string());
      }
      return std::format("reference depth active for {} (run `undershell msg depth-video` to build dynamic track)",
                         fs::path(wall).filename().string());
    }
    if (sub == "clear") {
      if (wall.empty()) return "error: no video wallpaper on screen";
      const std::string sha = m_depth.sha256Of(wall);
      const bool removed = DepthGen::removeUsvd(sha);
      updateDepth();
      markEditDirty();
      return removed ? "removed dynamic video depth (using reference depth)" : "no dynamic video depth cached for this video";
    }
    if (DepthGen::helperPath().empty()) return "error: this build has no depth model support (built without ONNX Runtime)";
    if (!VideoSource::videoSupport()) return "error: this build has no FFmpeg video support";
    if (m_depthGen.model().empty()) return "error: depth model not downloaded (`undershell msg depth-model`)";
    if (wall.empty()) return "error: no video wallpaper on screen";
    if (m_depthGen.videoComputing())
      return std::format("already computing dynamic video depth ({:.0f} %, {}/{})", m_depthGen.videoProgress() * 100,
                         m_depthGen.videoDone(), m_depthGen.videoTotal());
    int fps = 6, inputSize = 252;
    if (!sub.empty() && sub != "build") {
      try {
        fps = std::stoi(sub);
      } catch (const std::exception&) {
        return "error: usage: depth-video [build [fps] [input_size] | clear | status]";
      }
      int sz = 0;
      if (in >> sz) inputSize = sz;
    } else if (in >> fps) {
      int sz = 0;
      if (in >> sz) inputSize = sz;
    }
    const std::string sha = m_depth.sha256Of(wall);
    if (!m_depthGen.computeVideo(wall, sha, fps, inputSize)) return "error: could not start dynamic video depth";
    markEditDirty();
    return std::format("computing dynamic video depth for {} ({} fps, {} px); `undershell msg status` shows progress",
                       fs::path(wall).filename().string(), std::clamp(fps, 1, 24), std::clamp(inputSize, 140, 518));
  }
  if (cmd.rfind("pick-files ", 0) == 0) {  // the TV's "+ Files" / "+ Folder", an image's picture: pick-files <id> [folder]
    std::istringstream in(cmd.substr(11));
    std::string id, what;
    in >> id >> what;
    for (auto& w : m_widgets)
      if (w->cfg.id == id) {
        if (m_picker.busy()) return "error: a file chooser is already open";
        if (w->cfg.type == "text") pickFiles(*w, false, "data_file");
        else if (w->cfg.type == "image") pickFiles(*w, what == "folder", what == "folder" ? "photo_folder" : "file");
        else pickFiles(*w, what == "folder");
        return "choosing";
      }
    return "error: no widget " + id;
  }
  if (cmd.rfind("select ", 0) == 0) {  // select <id> [<id>…]: several are picked together
    std::istringstream in(cmd.substr(7));
    std::vector<std::string> ids;
    for (std::string id; in >> id;) {
      bool found = false;
      for (auto& w : m_widgets) found = found || w->cfg.id == id;
      if (!found) return "error: no widget '" + id + "'";
      ids.push_back(id);
    }
    if (ids.empty()) return "error: usage: select <id> [<id>…]";
    if (!m_edit) setEditMode(true);  // selecting is for editing
    selectIds(ids);
    return std::format("selected {}", selection().size() == 1 ? ids.front() : std::to_string(selection().size()) + " widgets");
  }
  // the Layers panel's actions, from a script: layer <id> up|down|front|back,
  // group <id> <id>…, ungroup <id> (its whole group)
  if (cmd.rfind("layer ", 0) == 0 || cmd.rfind("group ", 0) == 0 || cmd.rfind("ungroup ", 0) == 0) {
    std::istringstream in(cmd);
    std::string verb, id, arg;
    in >> verb;
    std::vector<std::string> ids;
    for (std::string x; in >> x;) ids.push_back(x);
    if (verb == "layer") {
      if (ids.size() != 2) return "error: usage: layer <id> up|down|front|back";
      arg = ids.back();
      ids.pop_back();
    }
    if (ids.empty()) return "error: usage: " + verb + " <id>…";
    for (const auto& x : ids) {
      bool found = false;
      for (auto& w : m_widgets) found = found || w->cfg.id == x;
      if (!found) return "error: no widget '" + x + "'";
    }
    if (!m_edit) setEditMode(true);
    if (verb == "group") {
      selectIds(ids);
      const std::string name = groupSelection();
      return name.empty() ? "error: a group needs two widgets on one screen" : "grouped as \"" + name + "\"";
    }
    for (auto& w : m_widgets)
      if (w->cfg.id == ids.front()) (verb == "ungroup" ? selectGroup(w.get()) : selectOnly(w.get()));
    if (verb == "ungroup") {
      ungroupSelection();
      return "ungrouped";
    }
    const int step = arg == "up" ? 1 : arg == "down" ? -1 : arg == "front" ? 2 : arg == "back" ? -2 : 0;
    if (!step) return "error: usage: layer <id> up|down|front|back";
    raiseSelection(step);
    return "moved " + ids.front() + " " + arg;
  }
  if (cmd == "card fold inspector" || cmd == "card fold paint" || cmd == "card fold layers") {  // fold a panel to its title, or unfold it
    const std::string panel = cmd.substr(10);
    if (!m_collapsed.erase(panel)) m_collapsed.insert(panel);
    markEditDirty();
    return panel + (m_collapsed.count(panel) ? " folded" : " unfolded");
  }
  if (cmd.starts_with("card color ")) {  // the colour picker for an option of the selected widget
    if (!m_edit) setEditMode(true);
    if (!m_selected) return "error: nothing selected";
    if (m_inspSchema.empty())
      for (const auto& e : m_editSurfaces)
        if (!m_uiOutput || e->output == m_uiOutput) {
          layoutUi(*e);
          break;
        }
    for (const auto& p : m_inspSchema)
      if (p.kind == PropSpec::Color && p.key == cmd.substr(11)) {
        openColorPick(*m_selected, p);
        return m_colorPickFor.empty() ? "colour picker closed" : "colour picker open";
      }
    return "error: no colour option '" + cmd.substr(11) + "'";
  }
  if (cmd.starts_with("card pick ")) {  // the eyedropper at an output point of the selected widget's monitor
    double x = 0, y = 0;
    Color c;
    if (!m_selected || m_colorPickFor.empty() || std::sscanf(cmd.c_str() + 10, "%lf %lf", &x, &y) != 2) return "error: open the picker first";
    if (!eyedropAt(m_selected->output, x, y, c)) return "error: no wallpaper picture yet";
    m_cp = toHsv(c);
    applyPickedColor(true);
    return "picked " + toHex(c);
  }
  if (cmd == "card help" || cmd == "card guide" || cmd.starts_with("card guide ") || cmd == "card saves" || cmd == "card scenes" || cmd == "card paint" || cmd == "card layers") {  // the editor's cards, from a script
    // ("saves" alone is the saved-layout list the bar plugin reads)
    if (!m_edit) setEditMode(true);
    const std::string card = cmd.substr(5);
    if (card == "help") {
      m_helpOpen = !m_helpOpen;
      if (m_helpOpen) m_guideOpen = false;
    } else if (card == "guide" || card.starts_with("guide ")) {
      int tab = -1;
      if (card.size() > 6 && card[6] >= '0' && card[6] <= '5') tab = card[6] - '0';
      if (tab >= 0) openGuide(tab);
      else if (m_guideOpen) m_guideOpen = false;
      else openGuide();
    } else if (card == "saves" || card == "scenes") {
      const int tab = card == "saves" ? 2 : 0;
      if (m_savesOpen && m_sceneTab == tab) {
        m_savesOpen = false;
        m_sceneDraft.reset();
        m_sceneField.clear();
      } else openScenes(tab);
    }
    else if (card == "layers") m_layersOpen = !m_layersOpen;
    else setPaintMode(!m_paintMode);
    markEditDirty();
    return card + " toggled";
  }
  if (cmd == "gallery") {
    if (!m_edit) setEditMode(true);
    m_galleryOpen = !m_galleryOpen;
    m_helpOpen = m_guideOpen = m_savesOpen = false;
    m_focusRegion = m_galleryOpen ? UiFocusRegion::Gallery : UiFocusRegion::Canvas;
    m_panelFocus = -1;
    markEditDirty();
    return m_galleryOpen ? "gallery open" : "gallery closed";
  }
  if (cmd.starts_with("ui-focus ")) {
    const std::string reg = cmd.substr(9);
    if (reg == "inspector" && m_selected) {
      m_focusRegion = UiFocusRegion::Inspector;
      m_inspFocusRow = m_inspSchema.size() > 1 && m_inspSchema[0].kind == PropSpec::Header ? 1 : 0;
    } else if (reg == "layers" && m_layersOpen) {
      m_focusRegion = UiFocusRegion::Layers;
      m_panelFocus = -1;
    } else if (reg == "gallery" && m_galleryOpen) {
      m_focusRegion = UiFocusRegion::Gallery;
      m_panelFocus = -1;
    } else {
      m_focusRegion = UiFocusRegion::Canvas;
      m_panelFocus = -1;
      m_inspFocusRow = -1;
    }
    markEditDirty();
    return "focus " + reg;
  }
  if (cmd == "reset") {
    // bring every widget back to the bottom-centre of its output
    for (auto& w : m_widgets) {
      if (!w->output || w->impl->fullscreen()) continue;
      const int ow = static_cast<int>(w->output->logicalW()), oh = static_cast<int>(w->output->logicalH());
      w->cfg.width = std::min(w->cfg.width, ow);
      w->cfg.height = std::min(w->cfg.height, oh);
      moveWidget(*w, (ow - w->cfg.width) / 2, oh - w->cfg.height - 64);
      placeLayer(*w);
      persist(*w);
      w->needsRender = true;
    }
    return "reset";
  }
  if (cmd == "reload") {
    themeLibrary().refresh();
    loadConfig();
    m_refreshNoctAt = nowSeconds();
    return "reloaded";
  }
  if (cmd == "themes") {
    auto& lib = themeLibrary();
    lib.refresh();
    auto q = [](const std::string& v) {
      std::string o = "\"";
      for (char c : v) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
          o += std::format("\\u{:04x}", static_cast<int>(c));
          continue;
        }
        o += c;
      }
      return o + "\"";
    };
    std::string out = std::format("{{\"dir\":{},\"default\":{},\"themes\":[", q(lib.dir()), q(lib.defaultTheme()));
    for (size_t i = 0; i < lib.all().size(); ++i) {
      const ThemeSpec& t = lib.all()[i];
      const std::string why = lib.brokenWhy(t);
      if (i > 0) out += ",";
      out += std::format("{{\"id\":{},\"name\":{},\"name_es\":{},\"ok\":{},\"error\":{}}}", q(t.id),
                         q(t.name), q(t.nameEs), why.empty() ? "true" : "false", q(why));
    }
    out += "]}";
    return out;
  }
  if (cmd == "screensaver") {  // now, without waiting (a mouse move takes it down)
    startSaver(true);
    return m_saver.empty() ? "no screensaver: no screen to show it on" : saverStatus();
  }
  if (cmd == "screensaver-stop") {
    stopSaver();
    return "screensaver: off";
  }
  if (cmd == "demo" || cmd == "demo-on" || cmd == "demo-off") {
    m_demo = cmd == "demo" ? !m_demo : cmd == "demo-on";
    for (auto& w : m_widgets) w->needsRender = true;
    return m_demo ? "demo on" : "demo off";
  }
  if (cmd.rfind("pet ", 0) == 0) {
    // the pets, from a script: `pet say <words>`, `pet react <alert|happy|dance|jump|sleep|wake>`,
    // `pet notify <words>` (as if a notification had come)
    const std::string rest = cmd.substr(4);
    const size_t sp = rest.find(' ');
    const std::string verb = rest.substr(0, sp), arg = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
    int heard = 0;
    for (auto& w : m_widgets)
      if (w->cfg.type == "pet" && w->impl && w->impl->command(verb, arg)) {
        ++heard;
        w->needsRender = true;
      }
    return heard ? std::format("pet: {} ({} heard it)", verb, heard) : "pet: none heard it (no pet, or not one of say, react, notify)";
  }
  if (cmd == "quit") {
    m_running = false;
    return "bye";
  }
  if (cmd == "saves") return savesJson();
  if (cmd == "raise") {
    if (m_layerShell && !m_edit) restack(true);
    return "raised";
  }
  if (cmd == "wallpaper-check") {  // skwd's hooks call this after each change
    checkWallpaperKind(true);
    return "checking";
  }
  if (cmd == "save" || cmd.rfind("save ", 0) == 0) {
    const std::string id = saveLayout(cmd.size() > 5 ? cmd.substr(5) : std::string());
    return id.empty() ? "error: could not save" : "saved " + id;
  }
  if (cmd.rfind("save-load ", 0) == 0) {  // save-load <id> [output]
    std::istringstream in(cmd.substr(10));
    std::string id, output;
    in >> id >> output;
    if (!output.empty() && output != "all" &&
        std::none_of(m_outputs.begin(), m_outputs.end(), [&](auto& o) { return o->name == output; }))
      return "error: no output '" + output + "'";
    return loadSave(id, output) ? "loaded" : "error: no such save";
  }
  if (cmd.rfind("save-overwrite ", 0) == 0) return overwriteSave(cmd.substr(15)) ? "overwritten" : "error: no such save";
  if (cmd.rfind("save-delete ", 0) == 0) return deleteSave(cmd.substr(12)) ? "deleted" : "error: no such save";
  if (cmd.rfind("save-rename ", 0) == 0) {
    const std::string rest = cmd.substr(12);
    const size_t sp = rest.find(' ');
    const bool ok = sp != std::string::npos && Config::renameSave(savesDir(), rest.substr(0, sp), rest.substr(sp + 1));
    refreshSaves();
    markEditDirty();
    return ok ? "renamed" : "error: usage save-rename <id> <name>";
  }
  if (cmd == "json") {
    // machine-readable state for front ends (the Noctalia bar plugin)
    auto q = [](const std::string& v) {
      std::string o = "\"";
      for (char c : v) {
        if (c == '"' || c == '\\') o += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
          o += std::format("\\u{:04x}", static_cast<int>(c));
          continue;
        }
        o += c;
      }
      return o + "\"";
    };
    std::error_code ec;
    size_t saved = 0;
    for (const auto& e : fs::directory_iterator(profileDir(), ec))
      if (e.path().extension() == ".toml" && e.path().stem() != m_profileKey) ++saved;
    bool field = false;
    for (auto& o : m_outputs)
      if (const DepthMask* m = m_depth.get(o->name)) field = field || m->field != 0;
    // "mask" and "plugin_threshold" stay for panels from before undershell
    // computed its own depth (no masks any more; the threshold is its own)
    std::string s = std::format(
        "{{\"motion\":{},\"edit\":{},\"demo\":{},\"profiles\":{},\"profile\":{{\"key\":{},\"wallpaper\":{},\"saved\":{}}},"
        "\"depth\":{{\"mask\":false,\"field\":{},\"computing\":{},\"threshold\":{:.0f},\"plugin_threshold\":{:.0f}}},"
        "\"source\":{},\"wallpaper_set\":{{\"through\":{},\"supported\":{}}},\"performance\":{{\"mode\":{},\"level\":{},\"battery\":{},\"gpu\":{:.3f},\"cpu\":{:.3f}}},"
        "\"outputs\":[",
        m_motion, m_edit, m_demo, m_config.profiles, q(m_profileKey), q(fs::path(m_profileWall).filename().string()), saved, field,
        m_depthGen.computing(), depthThreshold() * 100, depthThreshold() * 100, q(m_noctalia.state().source), q(wallpaperSetter()), wallpaperSetSupported(wallpaperSetter()), q(m_config.performance),
        q(perfLevelName(m_perfLevel)), m_onBattery, m_gpuBusy, m_cpuBusy);
    // the monitors (logical size), and how many widgets each shows
    for (size_t i = 0; i < m_outputs.size(); ++i) {
      const Output& o = *m_outputs[i];
      const auto n = std::count_if(m_widgets.begin(), m_widgets.end(), [&](auto& w) { return w->output == &o; });
      s += std::format("{}{{\"name\":{},\"width\":{:.0f},\"height\":{:.0f},\"widgets\":{}}}", i ? "," : "", q(o.name),
                       o.logicalW(), o.logicalH(), n);
    }
    s += std::format("],\"focus\":{{\"state\":{},\"seconds\":{}}},\"widgets\":[",
                     q(std::string(m_focus.state())), m_focus.seconds(nowSeconds()));
    bool first = true;
    for (auto& w : m_widgets) {
      const std::string look = w->cfg.type == "visualizer" ? w->cfg.options["style"].value_or(std::string("bars"))
                               : w->cfg.type == "diorama" ? w->cfg.options["style"].value_or(std::string("aquarium"))
                               : w->cfg.type == "instrument" ? w->cfg.options["style"].value_or(std::string("scope"))
                               : w->cfg.type == "clock"    ? w->cfg.options["face"].value_or(std::string("digital"))
                               : w->cfg.type == "shape"    ? w->cfg.options["shape"].value_or(std::string("rect"))
                               : w->cfg.type == "text"     ? w->cfg.options["style"].value_or(std::string("plain"))
                               : w->cfg.type == "lyrics"   ? w->cfg.options["layout"].value_or(std::string("lines"))
                               : w->cfg.type == "calendar" ? w->cfg.options["layout"].value_or(std::string("month"))
                               : w->cfg.type == "notes"    ? w->cfg.options["plate"].value_or(std::string("paper"))
                               : w->cfg.type == "weather"  ? w->cfg.options["layout"].value_or(std::string("now"))
                               : w->cfg.type == "system"   ? w->cfg.options["layout"].value_or(std::string("rings"))
                               : w->cfg.type == "activity" ? w->cfg.options["layout"].value_or(std::string("grid"))
                               : w->cfg.type == "pet"      ? w->cfg.options["species"].value_or(std::string("sprout"))
                               : w->cfg.type == "filter"   ? w->cfg.options["style"].value_or(std::string("warm"))
                               : w->cfg.type == "scene"    ? w->cfg.options["scene"].value_or(std::string())
                                                           : w->cfg.type;
      s += std::format("{}{{\"id\":{},\"type\":{},\"look\":{},\"output\":{},\"x\":{},\"y\":{},\"width\":{},\"height\":{},"
                       "\"rotation\":{:.1f},\"depth\":{},\"depth_level\":{:.0f},\"fps\":{:.0f},\"name\":{},\"group\":{},"
                       "\"layer\":{},\"hidden\":{},\"locked\":{},\"selected\":{}}}",
                       first ? "" : ",", q(w->cfg.id), q(w->cfg.type), q(look), q(w->output ? w->output->name : ""), w->cfg.x,
                       w->cfg.y, w->cfg.width, w->cfg.height,
                       w->cfg.rotation, w->cfg.depth, w->cfg.depthLevel, nowSeconds() - w->markAt > 1.5 ? 0.0 : w->fpsMeasured,
                       q(layerName(*w)), q(w->cfg.group), w->cfg.layer, w->cfg.hidden, w->cfg.locked, m_edit && isSelected(w.get()));
      first = false;
    }
    return s + "]}";
  }
  if (cmd == "status") {
    const MediaState& ms = m_media.state();
    std::string s = std::format("media: {}{}{}\n", ms.present ? (ms.playing ? "playing " : "paused ") : "none",
                                ms.present ? ms.title + " — " + ms.artist : std::string(),
                                ms.present ? std::format(" (cover {}x{}, lyrics {})", ms.coverW, ms.coverH,
                                                         ms.lyrics == MediaState::Lyrics::Synced && !ms.lines.empty()
                                                             ? std::format("synced ({})", ms.lines.size())
                                                         : ms.lyrics == MediaState::Lyrics::Plain && !ms.plain.empty() ? std::string("plain")
                                                         : ms.lyrics == MediaState::Lyrics::Searching                  ? std::string("searching")
                                                                                                                       : std::string("none"))
                                           : std::string());
    s += std::format("widgets={} edit={} audio={} palette_roles={} fill_mode={} source={}{}\n", m_widgets.size(),
                                m_edit, m_audioOk ? (m_audio.idle() ? "idle" : "active") : "off",
                                m_noctalia.state().palette.size(), m_noctalia.state().fillMode, m_noctalia.state().source,
                                m_noctalia.state().manualWallpaper ? "+manual" : "");
    s += profileStatus() + "\n";
    s += "depth: " + depthModelStatus() + "\n";
    s += saverStatus() + "\n";
    if (depthLocked()) {
      s += "wallpaper: moving (scene) — depth off and locked\n";
    } else if (m_videoWall) {
      std::string vinfo;
      for (const auto& o : m_outputs)
        if (m_depth.hasVideoTrack(o->name)) {
          vinfo = m_depth.videoTrackInfo(o->name);
          break;
        }
      if (!vinfo.empty())
        s += std::format("wallpaper: video — dynamic depth active ({})\n", vinfo);
      else
        s += "wallpaper: video — reference depth active (`undershell msg depth-video` for dynamic)\n";
    }
    for (auto& w : m_widgets) {
      const DepthMask* m = w->output ? m_depth.get(w->output->name) : nullptr;
      const bool stale = nowSeconds() - w->markAt > 1.5;
      const std::string look = w->cfg.type == "visualizer" ? w->cfg.options["style"].value_or(std::string("bars"))
                                     : w->cfg.type == "clock" ? "clock:" + w->cfg.options["face"].value_or(std::string("digital"))
                                                              : w->cfg.type;
      std::string layers = std::format(" layer={}", w->cfg.layer);  // the Layers panel's state
      if (!w->cfg.group.empty()) layers += " group=\"" + w->cfg.group + "\"";
      if (w->cfg.hidden) layers += " hidden";
      if (w->cfg.locked) layers += " locked";
      const std::string depthTag = !m            ? std::string("none")
                                   : m->videoTex ? "video:" + fs::path(m->videoTrackPath).filename().string().substr(0, 12)
                                                 : fs::path(m->fieldNpy).filename().string().substr(0, 12);
      s += std::format("  {} {} on {} at {},{} {}x{} buffer={}x{}@{:.3f} depth={} frames={} fps={:.0f}{}\n", w->cfg.id, look,
                       w->output ? w->output->name : "-", w->cfg.x, w->cfg.y, w->cfg.width, w->cfg.height, w->bufW,
                       w->bufH, w->scale, depthTag,
                       w->frames, stale ? 0.0 : w->fpsMeasured, layers);
    }
    // titles and names come from other programs: no escape sequences reach the terminal
    std::erase_if(s, [](char ch) { return (static_cast<unsigned char>(ch) < 0x20 && ch != '\n') || ch == 0x7f; });
    return s;
  }
  return "error: unknown command (edit, edit-on, edit-off, demo, set, add, remove, select, layer, group, ungroup, pick-files, depth-model, depth-video, gallery, reset, reload, themes, status, json, saves, save, save-load, save-overwrite, save-rename, save-delete, quit)";
}

// ── file watching ───────────────────────────────────────────────────────────

void App::handleInotify() {
  alignas(inotify_event) char buf[8192];
  for (;;) {
    const ssize_t n = read(m_inotify, buf, sizeof(buf));
    if (n <= 0) break;
    for (const char* p = buf; p < buf + n;) {
      const auto* ev = reinterpret_cast<const inotify_event*>(p);
      const std::string name = ev->len ? ev->name : "";
      const double now = nowSeconds();
      if (ev->wd == m_wdConfig && name == fs::path(m_configPath).filename().string()) m_reloadConfigAt = now + 0.15;
      if (ev->wd == m_wdNoctState && name == "settings.toml") m_refreshNoctAt = now + 0.5;
      if (ev->wd == m_wdNoctConfig && name.ends_with(".toml")) m_refreshNoctAt = now + 0.5;
      if (ev->wd == m_wdPlasma && Plasma::watches(name)) m_refreshNoctAt = now + 0.5;
      if (std::ranges::find(m_wdSource, ev->wd) != m_wdSource.end()) m_refreshNoctAt = now + 0.3;
      p += sizeof(inotify_event) + ev->len;
    }
  }
}

void App::handleWidgetInotify() {
  std::set<fs::path> reattach;
  std::map<fs::path, std::set<std::string>> changed;
  alignas(inotify_event) char buf[8192];
  for (;;) {
    const ssize_t n = read(m_widgetInotify, buf, sizeof(buf));
    if (n <= 0) break;
    for (const char* p = buf; p < buf + n;) {
      const auto* ev = reinterpret_cast<const inotify_event*>(p);
      p += sizeof(inotify_event) + ev->len;
      if (ev->mask & IN_Q_OVERFLOW) {
        reattach.insert(m_fileDirs.begin(), m_fileDirs.end());
        continue;
      }
      const auto found = m_wdFiles.find(ev->wd);
      if (found == m_wdFiles.end()) continue;
      const auto& [directories, children] = found->second;
      if (ev->mask & (IN_IGNORED | IN_MOVE_SELF | IN_DELETE_SELF)) {
        reattach.insert(directories.begin(), directories.end());
        for (const auto& [name, affected] : children) reattach.insert(affected.begin(), affected.end());
      } else if (ev->len && *ev->name) {
        const std::string name = ev->name;
        for (const auto& dir : directories) changed[dir].insert(name);
        if (ev->mask & (IN_CREATE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE))
          if (const auto child = children.find(name); child != children.end())
            reattach.insert(child->second.begin(), child->second.end());
      }
    }
  }

  if (!reattach.empty()) syncFileWatches(true);
  if (changed.empty() && reattach.empty()) return;
  for (auto& w : m_widgets) {
    if (!w->impl || w->cfg.hidden) continue;
    bool refresh = false;
    std::set<fs::path> paths;
    for (const auto& name : w->impl->watchedFiles()) {
      const auto path = watchedPath(name);
      if (path.empty()) continue;
      const auto dir = path.parent_path();
      if (reattach.contains(dir)) {
        refresh = true;
        break;
      }
      const auto entries = changed.find(dir);
      if (entries == changed.end()) continue;
      if (path.filename().empty()) {
        for (const auto& entry : entries->second) paths.insert(dir / entry);
      } else if (entries->second.contains(path.filename().string())) {
        paths.insert(path);
      }
    }
    if (refresh) w->impl->filesChanged();
    else if (!paths.empty()) {
      for (const auto& path : paths) w->impl->fileChanged(path.string());
    } else {
      continue;
    }
    w->needsRender = true;
    w->drewEmpty = false;
  }
}

int App::computeTimeout() {
  const double now = nowSeconds();
  double next = std::min(1e9, m_focus.next(now));
  if (!m_config.sceneRules.empty() && !m_rulesPaused && !m_edit) next = std::min(next, m_ruleCheckAt);
  for (double t : {m_reloadConfigAt, m_refreshNoctAt, m_refreshDepthAt, m_endPidsAt, m_toastUntil})
    if (t > 0) next = std::min(next, t);
  if (!m_noctalia.ready()) next = std::min(next, m_noctRetryAt);
  if (m_noctalia.polls()) next = std::min(next, m_sourcePollAt);
  // wake when the silence becomes "nothing playing", if a visualizer cares
  if (m_silentSince >= 0 && !m_nothingPlaying)
    for (auto& w : m_widgets)
      if (idleModeOf(*w) != "show") {
        next = std::min(next, m_silentSince + kIdleGrace + 0.01);
        break;
      }
  for (auto& w : m_widgets) {
    if (!w->configured || !w->impl) continue;
    if (!w->needsRender) {
      next = std::min(next, w->wakeAt);
      continue;
    }
    if (w->frameCb) {
      // Scheduled wall-clock widgets (clock, calendar, {time} text) must not
      // stall forever if a compositor withholds frame.done while occluded/VFR.
      if (w->wakeAt < 1e8) next = std::min(next, std::max(w->wakeAt, w->frameAskedAt + 2.0));
      continue;
    }
    const double due = w->lastRender + 1.0 / fpsOf(*w);
    next = std::min(next, due);
  }
  for (auto& w : m_saver) {
    if (!w->configured || !w->impl) continue;
    if (w->frameCb) {
      if (w->wakeAt < 1e8) next = std::min(next, std::max(w->wakeAt, w->frameAskedAt + 2.0));
      continue;
    }
    next = std::min(next, w->needsRender ? w->lastRender + 1.0 / fpsOf(*w) : w->wakeAt);
  }
  if (m_userIdle && m_saver.empty()) next = std::min(next, now + 1.0);  // waiting for the music to stop
  for (auto& e : m_editSurfaces)
    if (e->needsRender && !e->frameCb) next = now;
  if (m_edit && m_repeatKey) next = std::min(next, m_repeatNext);
  if (m_wallPatchRetryAt > 0) next = std::min(next, m_wallPatchRetryAt);
  if (m_edit && (m_depthGen.downloading() || m_depthGen.videoComputing())) next = std::min(next, m_depthTick);
  if (!depthLocked()) next = std::min(next, m_depth.nextVideoWakeup(now, m_videoPaused));
  if (m_skwdHere && m_skwd.fd() < 0) next = std::min(next, now + 10);  // its daemon may start later
  int timeout = next >= 1e8 ? -1 : std::max(0, static_cast<int>(std::ceil((next - now) * 1000)));
  bool idleDemo = false;
  if (m_nothingPlaying)
    for (auto& w : m_widgets) idleDemo = idleDemo || idleModeOf(*w) == "demo";
  if (m_demo || idleDemo || (m_edit && (!m_audioOk || m_audio.idle()))) timeout = timeout < 0 ? 16 : std::min(timeout, 16);
  if (const int mt = m_media.pollTimeoutMs(now); mt >= 0) timeout = timeout < 0 ? mt : std::min(timeout, mt);
  if (m_audioOk && !m_audioPaused) {
    int a = m_audio.pollTimeoutMs();
    if (a >= 0) timeout = timeout < 0 ? a : std::min(timeout, a);
  }
  return timeout;
}

// ── main loop ───────────────────────────────────────────────────────────────

int App::run() {
  std::signal(SIGINT, [](int) { g_quit = 1; });
  std::signal(SIGTERM, [](int) { g_quit = 1; });
  // Wayland first: without layer-shell and without the GNOME extension
  // there is nothing to do, and a clean exit keeps systemd from retrying
  if (!initWayland()) return m_noHost ? 0 : 1;
  // skwd or its fork installed: follow its wallpaper changes on its socket
  m_skwdHere = !findProgram("skwd-helm").empty() || !findProgram("undershell-wallctl").empty();
  if (!m_ipc.listen([this](const std::string& c) {
        // a bad command is an error for its sender, never the end of the daemon
        try {
          return handleCommand(c);
        } catch (const std::exception& e) {
          return std::string("error: ") + e.what();
        }
      }))
    return 1;
  if (!initEgl()) return 1;

  m_configPath = Config::defaultPath();
  m_depth.setEditsDir((fs::path(m_configPath).parent_path() / "depth-edits").string());
  m_depth.setMasksDir((fs::path(m_configPath).parent_path() / "effect-masks").string());
  m_depth.setJobs(&m_jobs, [this] {
    for (auto& w : m_widgets) w->needsRender = true;
  });
  // a map computed or the model fetched: look again
  m_depthGen.setJobs(&m_depthJobs, [this] {
    m_refreshDepthAt = nowSeconds();
    markEditDirty();
  });
  // the wallpaper named in [general] (if any) before the first look at the source
  try {
    const Config c = Config::load(m_configPath);
    m_noctalia.setManual(c.wallpaper, c.wallpaperFill);
  } catch (...) {
  }
  syncScreens();
  m_noctalia.refresh();
  US_INFO("wallpaper source: {}{}", m_noctalia.state().source, m_noctalia.state().manualWallpaper ? " (wallpaper from [general])" : "");
  m_depth.update(m_noctalia.state(), outputNames());
  loadConfig();
  checkProfile();  // the wallpaper may have changed while undershell was not running
  checkWallpaperKind();
  adoptPluginDepthSettings();
  updateDepth();  // with the config read: depth on or off, and which maps to compute
  m_audioOk = m_audio.start();
  m_media.start();

  m_inotify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
  const uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE;
  m_wdConfig = inotify_add_watch(m_inotify, fs::path(m_configPath).parent_path().c_str(), mask);
  m_wdNoctState = inotify_add_watch(m_inotify, fs::path(Noctalia::settingsPath()).parent_path().c_str(), mask);
  m_wdNoctConfig = inotify_add_watch(m_inotify, Noctalia::configDir().c_str(), mask);
  syncSourceWatches();
  syncFileWatches();
  // KDE Plasma's desktop, colour and activity files (written by rename)
  if (Plasma::present() || Plasma::session()) m_wdPlasma = inotify_add_watch(m_inotify, Plasma::configDir().c_str(), mask);
  if (Gnome::session()) m_dconf.start();

  auto wallNow = [] {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
  };
  double lastMono = nowSeconds(), lastWall = wallNow();

  while (m_running && !g_quit) {
    while (wl_display_prepare_read(m_display) != 0) wl_display_dispatch_pending(m_display);
    wl_display_flush(m_display);

    if (m_skwdHere) {
      const bool was = m_skwd.fd() >= 0;
      m_skwd.tick(nowSeconds());
      if (!was && m_skwd.fd() >= 0) checkWallpaperKind(true);  // it (re)started: what does it show?
    }
    {  // the windows, while a widget walks on them
      bool want = false;
      for (auto& w : m_widgets) want = want || (w->impl && !w->cfg.hidden && w->impl->wantsWindows());
      m_windowFeed.want(want, rulesWantWorkspaces());
    }
    pollfd fds[] = {{wl_display_get_fd(m_display), POLLIN, 0},
                     {m_audioOk ? m_audio.fd() : -1, POLLIN, 0},
                     {m_inotify, POLLIN, 0},
                     {m_ipc.fd(), POLLIN, 0},
                     {m_media.fd(), POLLIN, 0},
                     {m_jobs.fd(), POLLIN, 0},
                     {m_picker.fd(), POLLIN, 0},
                     {m_dconf.fd(), POLLIN, 0},
                     {m_sourceJobs.fd(), POLLIN, 0},
                     {m_skwd.fd(), POLLIN, 0},
                     {m_windowFeed.fd(), POLLIN, 0},
                     {m_widgetInotify, POLLIN, 0},
                     {m_depthJobs.fd(), POLLIN, 0}};
    int r = poll(fds, std::size(fds), computeTimeout());
    if (r < 0 && errno != EINTR) {
      wl_display_cancel_read(m_display);
      break;
    }
    if (r > 0 && (fds[0].revents & POLLIN)) {
      if (wl_display_read_events(m_display) < 0) break;
    } else {
      wl_display_cancel_read(m_display);
    }
    if (fds[0].revents & (POLLERR | POLLHUP)) break;
    wl_display_dispatch_pending(m_display);

    if (r > 0 && (fds[1].revents & POLLIN)) m_audio.dispatch();
    if (r > 0 && (fds[9].revents & (POLLIN | POLLHUP | POLLERR)) && m_skwd.dispatch()) checkWallpaperKind(true);
    if (r > 0 && (fds[10].revents & (POLLIN | POLLHUP | POLLERR)) && m_windowFeed.dispatch()) {
      if (rulesWantWorkspaces()) m_ruleCheckAt = 0;
      for (auto& w : m_widgets)
        if (w->impl && w->impl->wantsWindows()) w->needsRender = true;
    }
    if (r > 0 && (fds[2].revents & POLLIN)) handleInotify();
    if (r > 0 && (fds[11].revents & POLLIN)) handleWidgetInotify();
    if (r > 0 && (fds[3].revents & POLLIN)) m_ipc.dispatch();
    if (r > 0 && (fds[4].revents & POLLIN)) m_media.dispatch();
    if (r > 0 && (fds[5].revents & POLLIN)) {
      m_jobs.dispatch();
      if (m_weather.generation() != m_weatherGen) {  // a weather report landed
        m_weatherGen = m_weather.generation();
        for (auto& w : m_widgets)
          if (w->impl && w->impl->wantsWeather()) {
            w->needsRender = true;
            w->drewEmpty = false;
          }
      }
    }
    if (r > 0 && (fds[6].revents & (POLLIN | POLLHUP))) m_picker.dispatch();
    if (r > 0 && (fds[7].revents & POLLIN)) {
      m_dconf.dispatch();
      if (m_dconf.changed()) m_refreshNoctAt = nowSeconds() + 0.3;
    }
    if (r > 0 && (fds[8].revents & POLLIN)) m_sourceJobs.dispatch();
    if (r > 0 && (fds[12].revents & POLLIN)) m_depthJobs.dispatch();

    const double now = nowSeconds();
    if (m_toastUntil > 0 && now >= m_toastUntil) {
      m_toastUntil = 0;
      m_toastText.clear();
      if (m_edit) markEditDirty();
    }
    if (m_endPidsAt > 0 && now >= m_endPidsAt) {
      for (const pid_t p : m_endPids)
        if (commOf(p) == m_endName) kill(p, SIGTERM);  // not whatever reused the pid
      m_endPids.clear();
      m_endName.clear();
      m_endPidsAt = 0;
    }
    if (m_reloadConfigAt > 0 && now >= m_reloadConfigAt) {
      m_reloadConfigAt = 0;
      loadConfig();
    }
    if (m_refreshNoctAt > 0 && now >= m_refreshNoctAt) {
      m_refreshNoctAt = 0;
      refreshNoctalia();
    }
    // scenes standing for their outputs' wallpapers (their stills)
    {
      std::map<std::string, std::string> stills;
      for (auto& w : m_widgets)
        if (w->impl && w->output && !w->cfg.hidden)
          if (std::string s = w->impl->stillWallpaper(); !s.empty()) stills[w->output->name] = std::move(s);
      if (m_noctalia.setSceneStills(std::move(stills))) {
        noctaliaChanged();
        m_refreshDepthAt = now;
      }
    }
    if (m_refreshDepthAt > 0 && now >= m_refreshDepthAt) {
      m_refreshDepthAt = 0;
      updateDepth();
    }
    // a daemon with nothing to watch (swaybg, hyprpaper's IPC), or a shell
    // that may start later: ask again every few seconds
    if (m_noctalia.polls() && now >= m_sourcePollAt) {
      m_sourcePollAt = now + 5;
      refreshNoctalia();
    }
    // until Noctalia's config has been read once, retry every few seconds
    if (!m_noctalia.ready() && now >= m_noctRetryAt) {
      m_noctRetryAt = now + 3;
      refreshNoctalia();
    }
    requestAccents();  // clocks configured since the last turn may have asked for one
    if (m_edit && (m_depthGen.downloading() || m_depthGen.videoComputing()) && now >= m_depthTick) {
      m_depthTick = now + 0.25;
      markEditDirty();
    }
    if (!depthLocked()) {
      std::vector<std::string> dirtyOuts;
      if (m_depth.advanceVideo(now, m_videoPaused, dirtyOuts)) {
        for (auto& w : m_widgets)
          if (w->output && w->impl && (w->cfg.depth || w->impl->wantsDepth()) &&
              std::ranges::find(dirtyOuts, w->output->name) != dirtyOuts.end())
            w->needsRender = true;
      }
    }

    // nothing shown uses the spectrum (no visualizer, or every one covered
    // by a window): the samples keep arriving, the analysis waits
    m_audioPaused = !audioWanted(now);
    m_audio.setStereoWanted(!m_audioPaused && std::ranges::any_of(m_widgets, [](const auto& w) {
      return w->impl && w->surface && !w->cfg.hidden && w->impl->usesStereo();
    }));
    if (m_audioOk && !m_audioPaused && m_audio.tick()) {
      for (auto& w : m_widgets)
        if (w->impl && w->impl->usesAudio()) w->needsRender = true;
    }
    // the media feed runs only while a widget shows it
    bool wantMedia = false, wantLyrics = false, wantPalette = false;
    for (auto& w : m_widgets)
      if (w->impl && !w->cfg.hidden) {
        wantMedia = wantMedia || w->impl->wantsMedia();
        wantLyrics = wantLyrics || w->impl->wantsLyrics();
        wantPalette = wantPalette || followsCover(*w);
      }
    // the screensaver waits for the music to stop: it has to know
    const bool saverWaits = m_config.screensaver.idle > 0 && !m_config.screensaver.whilePlaying;
    m_media.setWanted(wantMedia || wantPalette || saverWaits || !m_saver.empty() || rulesWantMedia(), wantLyrics);
    m_media.setPaletteWanted(wantPalette, m_noctalia.state().themeMode != "light", m_noctalia.state().themeScheme);
    m_media.poll(now);
    m_media.dispatch();
    if (m_media.generation() != m_mediaGen) {
      m_mediaGen = m_media.generation();
      // another album's colours: the widgets that follow the cover take them
      if (m_media.state().palette != m_coverPalette) {
        m_coverPalette = m_media.state().palette;
        rebuildCoverPalette();
        for (auto& w : m_widgets)
          if (w->impl && followsCover(*w)) {
            w->impl->configure(w->cfg, paletteFor(*w));
            w->needsRender = true;
          }
      }
      for (auto& w : m_widgets)
        if (w->impl && w->impl->wantsMedia()) {
          w->needsRender = true;
          w->drewEmpty = false;
        }
    }
    updateFocus(now);
    updateIdle(now);
    updatePerf(now);
    updateDesktopRules(now);
    bool idleDemo = false;
    if (m_nothingPlaying)
      for (auto& w : m_widgets) idleDemo = idleDemo || idleModeOf(*w) == "demo";
    if (m_demo || m_edit || idleDemo) {
      // a synthetic spectrum: a bass beat under drifting mids and a little noise
      m_demoT = now;
      const int n = 64;
      m_demoBands.resize(n);
      const double beat = std::pow(std::max(0.0, std::sin(now * 2 * M_PI * 2.0)), 8.0);
      for (int i = 0; i < n; ++i) {
        const double x = i / double(n - 1);
        double v = 0.55 * std::exp(-x * 2.2) * (0.6 + 0.4 * beat) +
                   0.25 * (0.5 + 0.5 * std::sin(now * 3 + i * 0.35)) * (1 - x * 0.5) +
                   0.05 * (0.5 + 0.5 * std::sin(now * 17.0 + i * 2.1));
        m_demoBands[static_cast<size_t>(i)] = static_cast<float>(std::clamp(v, 0.0, 1.0) * 0.9);
      }
      // only the widgets that are playing the demo (a still shape or clock
      // stays asleep, however many there are)
      for (auto& w : m_widgets)
        if ((m_demo || m_edit || w->idleState == 2) && w->impl && (w->impl->usesAudio() || w->impl->wantsMedia())) w->needsRender = true;
    }
    // System suspend/resume or NTP clock jump: monotonic time paused while
    // wall-clock time moved on, so re-arm every scheduled widget right away.
    {
      const double wNow = wallNow();
      if (std::abs((wNow - lastWall) - (now - lastMono)) > 1.5) {
        m_ruleCheckAt = 0;
        for (auto& w : m_widgets) {
          if (!w->impl) continue;
          w->wakeAt = now;
          w->needsRender = true;
        }
      }
      lastMono = now;
      lastWall = wNow;
    }
    for (auto& w : m_widgets) {
      // a live option change (inspector) may turn a boxed look fullscreen
      if (w->impl && w->surface && w->surfaceFullscreen != w->impl->fullscreen()) {
        destroySurface(*w);
        createSurface(*w);
      }
      // nextWakeup(now) is always ahead of `now` (a clock's next minute, from
      // now): compare with the time fixed at the last tick, or it never comes
      if (w->impl && !w->needsRender && now >= w->wakeAt) w->needsRender = true;
      if (w->impl && w->frameCb && w->wakeAt < 1e8 && now >= w->wakeAt && now - w->frameAskedAt >= 2.0) {
        // Stale frame callback on a scheduled widget (e.g. compositor withheld
        // frame.done after DPMS/occlusion/VFR): cancel it so the clock updates.
        delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w->frameCb)));
        wl_callback_destroy(w->frameCb);
        w->frameCb = nullptr;
      }
      if (!w->needsRender) continue;
      if (now + 0.0005 < w->lastRender + 1.0 / fpsOf(*w)) continue;
      render(*w);
    }
    updateSaver(now);
    for (auto& w : m_saver) {
      if (w->impl && !w->needsRender && now >= w->wakeAt) w->needsRender = true;
      if (w->impl && w->frameCb && w->wakeAt < 1e8 && now >= w->wakeAt && now - w->frameAskedAt >= 2.0) {
        delete static_cast<WidgetCtx*>(wl_proxy_get_user_data(reinterpret_cast<wl_proxy*>(w->frameCb)));
        wl_callback_destroy(w->frameCb);
        w->frameCb = nullptr;
      }
      if (w->impl && w->impl->usesAudio() && m_audioOk && !m_audio.idle()) w->needsRender = true;
      if (!w->needsRender || now + 0.0005 < w->lastRender + 1.0 / fpsOf(*w)) continue;
      render(*w);
    }
    if (m_edit) editorTick(now);
    for (auto& e : m_editSurfaces)
      if (e->needsRender) renderEdit(*e);
  }
  US_INFO("exiting");
  return 0;
}

}  // namespace undershell
