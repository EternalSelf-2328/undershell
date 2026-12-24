project('undershell', 'cpp', 'c',
  version : '1.10.0',
  license : 'GPL-3.0-or-later',
  default_options : ['cpp_std=c++20', 'warning_level=2', 'buildtype=release', 'b_ndebug=if-release'])

deps = [
  dependency('wayland-client'),
  dependency('wayland-egl'),
  dependency('wayland-cursor'),
  dependency('egl'),
  dependency('glesv2'),
  dependency('libpipewire-0.3'),
  dependency('tomlplusplus'),
  dependency('glib-2.0'),
  dependency('cairo'),
  dependency('pangocairo'),
  dependency('pangofc'),
  dependency('fontconfig'),
  dependency('xkbcommon'),
  dependency('libsystemd'),
  dependency('gdk-pixbuf-2.0'),
  dependency('libcurl'),
  dependency('nlohmann_json'),
  dependency('threads'),
]
# the TV look's videos (GIFs play without it, through gdk-pixbuf)
video_deps = [
  dependency('libavformat', required : get_option('video')),
  dependency('libavcodec', required : get_option('video')),
  dependency('libswscale', required : get_option('video')),
  dependency('libavutil', required : get_option('video')),
]
have_video = true
foreach d : video_deps
  have_video = have_video and d.found()
endforeach
# Evolution's (and GNOME Calendar's) online calendars, read from its SQLite cache
sqlite_dep = dependency('sqlite3', required : get_option('evolution'))
if sqlite_dep.found()
  deps += sqlite_dep
  add_project_arguments('-DUS_HAVE_SQLITE=1', language : 'cpp')
endif
summary({'Evolution calendars (SQLite)' : sqlite_dep.found()}, section : 'Features')

if have_video
  deps += video_deps
  add_project_arguments('-DUS_HAVE_FFMPEG=1', language : 'cpp')
endif
summary({'videos (FFmpeg)' : have_video}, section : 'Features')
# depth without Noctalia's plugin: a helper that runs the depth model (only
# the helper links ONNX Runtime; the service starts it when there is work)
onnx_dep = dependency('libonnxruntime', required : get_option('depth_model'))
summary({'depth model (ONNX Runtime)' : onnx_dep.found()}, section : 'Features')
libexecdir = get_option('prefix') / get_option('libexecdir')
# Wallpaper Engine scenes: undershell-scene unpacks them (binary parsing of
# content from strangers, in its own confined process); undershell reads
# its LZ4-packed textures
lz4_dep = dependency('liblz4', required : get_option('scenes'))
if lz4_dep.found()
  deps += lz4_dep
  add_project_arguments('-DUS_HAVE_LZ4=1', language : 'cpp')
endif
summary({'Wallpaper Engine scenes (LZ4)' : lz4_dep.found()}, section : 'Features')
wayland_protos = dependency('wayland-protocols')

datadir = get_option('prefix') / get_option('datadir') / 'undershell'
add_project_arguments(
  '-DUS_INSTALL_DATA_DIR="' + datadir + '"',
  '-DUS_VERSION="' + meson.project_version() + '"',
  '-DUS_LIBEXEC_DIR="' + libexecdir + '"',
  language : 'cpp')
# running straight from the build tree finds the bundled fonts in the source
# tree; packages turn this off so no build path ends up in the binary
if get_option('dev_paths')
  add_project_arguments('-DUS_SOURCE_DATA_DIR="' + meson.project_source_root() / 'data' + '"', language : 'cpp')
endif
test_args = ['-DUS_SOURCE_DIR="' + meson.project_source_root() + '"']

scanner = find_program('wayland-scanner')
wl_protos_dir = wayland_protos.get_variable('pkgdatadir')
protocols = [
  meson.project_source_root() / 'protocols/wlr-layer-shell-unstable-v1.xml',
  wl_protos_dir / 'stable/xdg-shell/xdg-shell.xml',
  wl_protos_dir / 'unstable/xdg-output/xdg-output-unstable-v1.xml',
  wl_protos_dir / 'staging/fractional-scale/fractional-scale-v1.xml',
  wl_protos_dir / 'stable/viewporter/viewporter.xml',
]
# the screensaver's idle notice (wayland-protocols 1.27+): without it there is no screensaver
idle_xml = wl_protos_dir / 'staging/ext-idle-notify/ext-idle-notify-v1.xml'
if import('fs').exists(idle_xml)
  protocols += idle_xml
  add_project_arguments('-DUS_HAVE_IDLE_NOTIFY=1', language : 'cpp')
endif
relptr_xml = wl_protos_dir / 'unstable/relative-pointer/relative-pointer-unstable-v1.xml'
if import('fs').exists(relptr_xml)
  protocols += relptr_xml
  add_project_arguments('-DUS_HAVE_RELATIVE_POINTER=1', language : 'cpp')
endif
summary({'screensaver (ext-idle-notify)' : import('fs').exists(idle_xml)}, section : 'Features')
proto_src = []
foreach p : protocols
  name = p.split('/')[-1].replace('.xml', '')
  proto_src += custom_target(name + '-client-header',
    input : p, output : name + '-client-protocol.h',
    command : [scanner, 'client-header', '@INPUT@', '@OUTPUT@'])
  proto_src += custom_target(name + '-code',
    input : p, output : name + '-protocol.c',
    command : [scanner, 'private-code', '@INPUT@', '@OUTPUT@'])
endforeach

# the pets' sprite atlases, embedded as bytes (the PNGs are the source)
pet_art = custom_target('petart.inc',
  input : files('art/pets/idle.png', 'art/pets/stride.png', 'art/pets/rest.png',
                'art/pets/chibi/idle.png', 'art/pets/chibi/stride.png', 'art/pets/chibi/rest.png',
                'art/pets/chibi/blink.png'),
  output : 'petart.inc',
  command : [find_program('python3'), files('tools/embed-pets.py'), '@OUTPUT@', '@INPUT@'])

# the painted companions' frame atlases (art/pets/frames/<style>/<id>.png, made by
# tools/import-pet-frames.py), pulled in with .incbin; rescanned on every build
pet_frames = custom_target('petframes.inc',
  output : 'petframes.inc',
  build_always_stale : true,
  command : [find_program('python3'), files('tools/embed-pet-frames.py'), '@OUTPUT@',
             meson.current_source_dir() / 'art/pets/frames'])

core = static_library('undershell-core',
  proto_src,
  pet_art,
  pet_frames,
  'src/app.cpp',
  'src/audio.cpp',
  'src/aura.cpp',
  'src/calendar.cpp',
  'src/calsources.cpp',
  'src/canvas.cpp',
  'src/clock.cpp',
  'src/clockornaments.cpp',
  'src/clockparts.cpp',
  'src/config.cpp',
  'src/depth.cpp',
  'src/desktoprules.cpp',
  'src/diorama.cpp',
  'src/sceneautomation.cpp',
  'src/layermotion.cpp',
  'src/scenebundle.cpp',
  'src/sceneeditor.cpp',
  'src/scenepanel.cpp',
  'src/depthfield.cpp',
  'src/depthpaint.cpp',
  'src/docgen.cpp',
  'src/editor.cpp',
  'src/effectchain.cpp',
  'src/effects.cpp',
  'src/electric.cpp',
  'src/filepicker.cpp',
  'src/filter.cpp',
  'src/focus.cpp',
  'src/fireworks.cpp',
  'src/fxwidget.cpp',
  'src/gl.cpp',
  'src/guidepanel.cpp',
  'src/i18n.cpp',
  'src/ics.cpp',
  'src/image.cpp',
  'src/instrument.cpp',
  'src/inspector.cpp',
  'src/layers.cpp',
  'src/ipc.cpp',
  'src/jobs.cpp',
  'src/looks.cpp',
  'src/m3shapes.cpp',
  'src/neon.cpp',
  'src/media.cpp',
  'src/nowplaying.cpp',
  'src/net.cpp',
  'src/noctalia.cpp',
  'src/notes.cpp',
  'src/plasma.cpp',
  'src/shells.cpp',
  'src/gnome.cpp',
  'src/depthgen.cpp',
  'src/colorpick.cpp',
  'src/offscreen.cpp',
  'src/overlay.cpp',
  'src/particles.cpp',
  'src/perf.cpp',
  'src/profiles.cpp',
  'src/rain.cpp',
  'src/pond.cpp',
  'src/ripples.cpp',
  'src/saves.cpp',
  'src/scripthost.cpp',
  'src/scene.cpp',
  'src/sfx.cpp',
  'src/shape.cpp',
  'src/speedlines.cpp',
  'src/stars.cpp',
  'src/lasers.cpp',
  'src/bubbles.cpp',
  'src/pixels.cpp',
  'src/strokes.cpp',
  'src/terminal.cpp',
  'src/textfx.cpp',
  'src/textwidget.cpp',
  'src/lyricswidget.cpp',
  'src/termscreen.cpp',
  'src/tv.cpp',
  'src/text.cpp',
  'src/themes.cpp',
  'src/video.cpp',
  'src/videoframe.cpp',
  'src/visualizer.cpp',
  'src/weather.cpp',
  'src/sysmon.cpp',
  'src/activity.cpp',
  'src/life.cpp',
  'src/lava.cpp',
  'src/globe.cpp',
  'src/pet.cpp',
  'src/petart.cpp',
  'src/petmotion.cpp',
  'src/petrig.cpp',
  'src/petlife.cpp',
  'src/petkinds.cpp',
  'src/petframes.cpp',
  'src/notifywatch.cpp',
  'src/windowfeed.cpp',
  'src/screensaver.cpp',
  'src/weatherfeed.cpp',
  'src/wallkind.cpp',
  'src/wallgallery.cpp',
  'src/wallset.cpp',
  'src/wallstore.cpp',
  'src/wescene.cpp',
  'src/widget.cpp',
  dependencies : deps)
core_dep = declare_dependency(link_with : core, include_directories : include_directories('src'), dependencies : deps)

executable('undershell', 'src/main.cpp', dependencies : core_dep, install : true)
if onnx_dep.found()
  depth_deps = [onnx_dep, dependency('gdk-pixbuf-2.0')]
  if have_video
    depth_deps += video_deps
  endif
  executable('undershell-depth', 'src/depthhelper.cpp', 'src/videoframe.cpp', dependencies : depth_deps,
             install : true, install_dir : libexecdir)
endif
# scene scripts (SceneScript): undershell-script runs them in quickjs-ng,
# in a process of its own with no file access
cxx = meson.get_compiler('cpp')
qjs_dep = cxx.find_library('qjs', required : get_option('scripts'), has_headers : ['quickjs.h'])
summary({'Wallpaper Engine scene scripts (quickjs-ng)' : qjs_dep.found()}, section : 'Features')
if qjs_dep.found()
  executable('undershell-script', 'src/scripthelper.cpp', dependencies : [qjs_dep, dependency('nlohmann_json')], install : true,
             install_dir : libexecdir)
endif
if lz4_dep.found()
  executable('undershell-scene', 'src/scenehelper.cpp', dependencies : [lz4_dep], install : true, install_dir : libexecdir)
endif
install_subdir('data/fonts', install_dir : datadir)
install_subdir('data/dioramas', install_dir : datadir)
# GNOME has no layer-shell: its extension starts undershell and places the widgets
if get_option('gnome_extension')
  install_subdir('integrations/gnome/undershell@eternalself-2328.github.io',
                 install_dir : get_option('prefix') / get_option('datadir') / 'gnome-shell/extensions')
endif

# systemd user unit: /usr/lib/systemd/user for packages, ~/.local/share/systemd/user
# (a directory systemd also searches) for user installs
prefix = get_option('prefix')
unitdir = get_option('systemd_user_unit_dir')
if unitdir == ''
  unitdir = prefix == '/usr' ? '/usr/lib/systemd/user' : prefix / get_option('datadir') / 'systemd/user'
endif
docdir = prefix / get_option('datadir') / 'doc/undershell'
unit_conf = configuration_data()
unit_conf.set('BINDIR', prefix / get_option('bindir'))
unit_conf.set('DOCDIR', docdir)
configure_file(input : 'data/undershell.service.in', output : 'undershell.service',
  configuration : unit_conf, install : true, install_dir : unitdir)
install_data('README.md', 'NOTICE.md', 'docs/OPTIONS.md', 'docs/EFFECTS.md', 'docs/PARTICLES.md', 'docs/PETS.md', 'docs/THEMES.md', install_dir : docdir)
install_data('docs/media/pets-bestiary.png', 'docs/media/pets-chibi.png', 'docs/media/pets-painted.png', 'docs/media/pets-painted-pixel.png', install_dir : docdir / 'media')
install_data('LICENSE', install_dir : prefix / get_option('datadir') / 'licenses/undershell')

foreach t : ['config', 'depth', 'docs', 'editor', 'effects', 'media', 'particles', 'motion', 'perf', 'render', 'system', 'themes', 'wallset', 'pets', 'desktop']
  test_env = ['UNDERSHELL_DATA_DIR=' + meson.project_source_root() / 'data', 'UNDERSHELL_SCENE_SELF=1']
  if t == 'themes'
    # llvmpipe's fast path (Mesa 24-26) reads `u_primary * u_opacity` from the
    # wrong packed-uniform offset in the theme shader check after a sprite draw
    # (red becomes yellow). Hardware drivers and softpipe are correct; only the
    # CI software renderer needs this. Ignored by every other driver.
    test_env += ['LP_DEBUG=no_fastpath']
  endif
  test(t, executable('test_' + t, 'tests/test_' + t + '.cpp', dependencies : core_dep, cpp_args : test_args),
       env : test_env)
endforeach
if lz4_dep.found()
  test('scene', executable('test_scene', 'tests/test_scene.cpp', dependencies : core_dep, cpp_args : test_args),
       env : ['UNDERSHELL_SCENE_HELPER=' + meson.current_build_dir() / 'undershell-scene',
              'UNDERSHELL_SCRIPT_HELPER=' + meson.current_build_dir() / 'undershell-script',
              'UNDERSHELL_SCENE_SELF=1'])  # never hand a test scene to a running undershell-wall
endif
