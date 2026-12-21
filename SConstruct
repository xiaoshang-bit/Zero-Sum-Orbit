#!/usr/bin/env python
import os
import shutil
from pathlib import Path

ARGUMENTS.setdefault('platform', 'windows')
ARGUMENTS.setdefault('arch', 'x86_64')
ARGUMENTS.setdefault('api_version', '4.7')
ARGUMENTS.setdefault('custom_api_file', str(Path('build/extension_api.json').resolve()))
ARGUMENTS.setdefault('build_profile', str(Path('tools/build_profile.json').resolve()))
ARGUMENTS.setdefault('disable_exceptions', 'no')
ARGUMENTS.setdefault('use_static_cpp', 'yes')
ARGUMENTS.setdefault('precision', 'single')
# Keep MSVC diagnostics direct during clean offline builds. The optional
# stdout-capture wrapper is unnecessary for this project's build logs.
ARGUMENTS.setdefault('silence_msvc', 'no')
env = SConscript('third_party/godot-cpp/SConstruct')
env.Append(CPPPATH=['src','third_party'])
env.Append(CPPDEFINES=['NOMINMAX','WIN32_LEAN_AND_MEAN'])
if env.get('is_msvc', False):
    # Use the explicit VS 2022 / SDK environment prepared by build.py.
    env['ENV']={key.upper():value for key,value in os.environ.items()}
    for variable,program in [('CC','cl.exe'),('CXX','cl.exe')]:
        executable=shutil.which(program,path=env['ENV'].get('PATH',''))
        if not executable:raise RuntimeError('Run tools/build.py with the VS 2022 x64 tools installed')
        env[variable]='"'+executable+'"'
    # SCons' archive/link response-file builders quote their command themselves.
    # Resolve these names through the normalized, vcvars64-only search order.
    for variable,program in [('LINK','link'),('AR','lib')]:
        if not shutil.which(program+'.exe',path=env['ENV']['PATH']):raise RuntimeError('Missing VS 2022 '+program)
        env[variable]=program
    env.Append(CCFLAGS=['/std:c++17','/utf-8','/EHsc','/fp:precise'])
    if env['target'] == 'template_release':
        # Optimize across the native adapter/core boundary while retaining
        # precise floating-point semantics for the double-precision model.
        env.Append(CCFLAGS=['/GL','/Ob3','/Gw'])
        env.Append(LINKFLAGS=['/LTCG'])
sources = Glob('src/core/*.cpp') + Glob('src/godot/*.cpp') + [source for source in Glob('src/ui/*.cpp') if Path(str(source)).as_posix()!='src/ui/shadow_union_backend.cpp']
# Keep the third-party include path private to this pure geometry backend.
# The app and godot-cpp bindings retain their existing compile environment.
geometry_env=env.Clone()
geometry_env.Append(CPPPATH=['third_party/clipper2/include'])
sources += geometry_env.SharedObject(['src/ui/shadow_union_backend.cpp','third_party/clipper2/src/clipper.engine.cpp','third_party/polypartition/polypartition.cpp'])
# Only the loader is linked. The animation itself lives in the offline PCK.
if env['platform'] == 'windows':
    env.Append(LIBS=[env.File('third_party/webview2/WebView2LoaderStatic.lib'),
                     'ole32', 'oleaut32', 'shlwapi', 'version', 'user32'])
library = env.SharedLibrary('godot/bin/moonflight' + env['suffix'] + env['SHLIBSUFFIX'], source=sources)
Default(library)
