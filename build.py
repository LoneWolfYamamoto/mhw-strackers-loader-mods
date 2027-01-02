"""Builds the mods with llvm-mingw.  python build.py --llvm=<folder of llvm-mingw> --imgui=<folder of Dear ImGui> [mod ...]
Instead of the two options, the environment variables LLVM_MINGW and IMGUI_DIR can be set. Without the name of a mod, all are built.
Output: out\\nativePC\\plugins\\<mod>.dll
Dear ImGui and the base are compiled once into obj\\base and linked into every DLL; the linker leaves out what a DLL does not use."""
import os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__))

def folder(option, variable, file):
    given = [a.split('=', 1)[1] for a in sys.argv[1:] if a.startswith(f'--{option}=')]
    path = os.path.abspath(given[-1] if given else os.environ.get(variable, ''))
    if not (given or os.environ.get(variable)) or not os.path.exists(os.path.join(path, file)):
        sys.exit(f'Give the folder that contains {file}: --{option}=<folder> or the environment variable {variable}')
    return path

LLVM = folder('llvm', 'LLVM_MINGW', os.path.join('bin', 'x86_64-w64-mingw32-clang++.exe'))
IMGUI = folder('imgui', 'IMGUI_DIR', 'imgui.h')
BIN = os.path.join(LLVM, 'bin')
CXX = os.path.join(BIN, 'x86_64-w64-mingw32-clang++.exe')
# version and English title
MODS = {
    'AttackFaster': ('1.1.1', 'Attack Faster with Any Weapon'),
    'AttacksWound': ('1.0.1', 'Normal Attacks Wound Monsters'),
    'AutoMeal': ('1.1.0', 'Auto Meal'),
    'DoubleConfirmSkip': ('1.1.1', 'Skip Double Confirmations'),
    'DrawLimitRaise': ('1.0.2', 'Guiding Lands Draw Limit Raise'),
    'DualBladesSpeed': ('1.0.2', 'Dual Blades Speed'),
    'EldersealDragonBoost': ('1.0.1', 'Elderseal Dragon Boost'),
    'FastLoad': ('1.0.1', 'Fast Load'),
    'GuardEverything': ('1.0.2', 'Guard Everything'),
    'HuntInFirstPerson': ('1.1.0', 'Hunt in First Person'),
    'LancePierceFlurry': ('1.0.1', 'Lance Pierce and Flurry'),
    'LbgAutoFire': ('1.0.0', 'Bowgun Auto Fire'),
    'DodgeSlowMo': ('1.0.0', 'Dodge Slow Motion'),
    'PhotoMode': ('1.0.0', 'Photo Mode'),
    'AutoGuard': ('1.0.0', 'Auto Guard'),
    'AutoCarve': ('1.0.0', 'Auto Carve'),
    'StressFree': ('1.0.0', 'Stress Free'),
    'BuffAll': ('1.0.0', 'Seed Combo'),
    'MultiHit': ('1.0.0', 'Multi Hit'),
    'AutoBounty': ('1.0.0', 'Auto Bounties'),
    'AutoSupply': ('1.0.0', 'Auto Supply'),
    'AutoSharpen': ('1.0.0', 'Auto Sharpen'),
    'LongReach': ('1.0.1', 'Long Reach with Any Color Aura'),
    'MeldTicket40': ('1.1.2', 'Meld Ticket 40'),
    'MultiplyingMegaBarrels': ('1.2.3', 'Mutually Multiplying Mega Barrels'),
    'NoMountBuildup': ('1.0.1', 'No Mount Buildup'),
    'PickupAll': ('1.2.4', 'Pickup All'),
    'PouchResetKey': ('1.3.3', 'Pouch Reset Key'),
    'QuestEndAuto': ('1.1.3', 'Quest End Auto'),
    'QuickGuard': ('1.0.1', 'Quick Guard with Any Guard Weapon'),
    'ShinyDropsGalore': ('1.0.2', 'Shiny Drops Galore'),
    'SkipCutscenes': ('1.0.1', 'Skip Unskippable Cutscenes'),
    'SlingerAutoLoad': ('1.0.3', 'Slinger Auto Load'),
    'SlingerMegaBarrel': ('1.0.2', 'Slinger Mega Barrel Bomb'),
    'SnsBurstFirst': ('1.0.4', 'SnS Slinger Burst First'),
    'SnsClawInstant': ('1.0.3', 'SnS Clutch Claw Instant Uppercut'),
    'SnsQuickGuard': ('1.1.3', 'SnS Quick Guard'),
    'SteamAutoPress': ('1.2.3', 'Steamworks Auto Press'),
    'TargetOnlyYou': ('1.0.1', 'Monsters Target Only You'),
    'TravelQuick': ('1.1.3', 'Travel Quick'),
}
FLAGS = ['-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-fno-exceptions', '-fno-rtti', '-static', '-s']
BASE = os.path.join(HERE, 'base'); OBJ = os.path.join(HERE, 'obj', 'base')
SOURCES = sorted(os.path.join('base', f) for f in os.listdir(BASE) if f.startswith('lwy_') and f.endswith('.cpp'))
IMGUI_SOURCES = ['imgui.cpp', 'imgui_draw.cpp', 'imgui_tables.cpp', 'imgui_widgets.cpp'] + [os.path.join('backends', f'imgui_impl_{x}.cpp') for x in ('dx11', 'dx12', 'win32')]
# no place of this computer in the DLL (__FILE__), one section per function so that unused ones can be left out, __try for the menu
COMPILE = ['-ffunction-sections', '-fdata-sections', '-fms-extensions', f'-ffile-prefix-map={IMGUI}=imgui', f'-ffile-prefix-map={HERE}=.',
           '-isystem', IMGUI, '-DIMGUI_USER_CONFIG="lwy_imconfig.h"', '-I', BASE]
LINK = ['-shared', '-static', '-s', '-Wl,--gc-sections', '-Wl,--exclude-all-symbols']
LIBS = ['-lgdi32', '-ldwmapi']      # named by a part of ImGui that no DLL uses; the linker drops them again

def run(*a, cwd=HERE):
    subprocess.run(a, check=True, cwd=cwd)

def compile_one(source, obj, flags, newer_than=()):
    """Compiles when the object file is missing or older than one of its files. The result appears in one step, so two builds can run at once."""
    source = os.path.join(HERE, source)
    if os.path.exists(obj) and all(os.path.getmtime(f) < os.path.getmtime(obj) for f in (source, *newer_than)): return obj
    part = f'{obj}.{os.getpid()}'
    run(CXX, '-c', *flags, *COMPILE, source, '-o', part)
    os.replace(part, obj)
    return obj

def shared_objects():
    os.makedirs(OBJ, exist_ok=True)
    own = [f for f in FLAGS if f not in ('-static', '-s')]; theirs = [f for f in own if not f.startswith('-W')] + ['-w', '-fno-threadsafe-statics']
    headers = [os.path.join(BASE, f) for f in os.listdir(BASE) if f.endswith('.h')] + [os.path.join(HERE, 'build.py')]
    imgui = [os.path.join(IMGUI, f) for f in ('imgui.h', 'imgui_internal.h')] + [os.path.join(BASE, 'lwy_imconfig.h'), os.path.join(HERE, 'build.py')]
    name = lambda s: os.path.join(OBJ, os.path.basename(s)[:-4] + '.o')
    with ThreadPoolExecutor(8) as ex:
        jobs = [ex.submit(compile_one, s, name(s), own, headers) for s in SOURCES] + \
               [ex.submit(compile_one, os.path.join(IMGUI, s), name(s), theirs, imgui) for s in IMGUI_SOURCES]
        return [j.result() for j in jobs]

def link(dll, *objects):
    run(CXX, *LINK, *objects, *LIBS, '-o', dll)
    data = open(dll, 'rb').read()
    for place in (HERE, IMGUI, LLVM):                    # no place of this computer in the DLL
        assert not any(p.encode() in data for p in (place, place.replace(os.sep, '/'))), (dll, 'contains', place)
    return len(data)

def build(mod, shared=None):
    version, title = MODS[mod]
    out = os.path.join(HERE, 'out', 'nativePC', 'plugins'); obj = os.path.join(HERE, 'obj', mod)
    os.makedirs(out, exist_ok=True); os.makedirs(obj, exist_ok=True)
    v = version.replace('.', ',') + ',0'
    with open(os.path.join(obj, 'version.rc'), 'w', encoding='ascii', newline='\n') as f:
        f.write(f'''1 VERSIONINFO
FILEVERSION {v}
PRODUCTVERSION {v}
FILEOS 0x40004
FILETYPE 2
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "CompanyName", "LoneWolfYamamoto"
   VALUE "FileDescription", "{title} (Monster Hunter: World plugin for Stracker's Loader)"
   VALUE "FileVersion", "{version}"
   VALUE "OriginalFilename", "{mod}.dll"
   VALUE "ProductName", "{title}"
   VALUE "ProductVersion", "{version}"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x409, 1200
 END
END
''')
    run(os.path.join(BIN, 'x86_64-w64-mingw32-windres.exe'), 'version.rc', 'version.o', cwd=obj)
    own = [f for f in FLAGS if f not in ('-static', '-s')]
    shared = shared or shared_objects()
    run(CXX, '-c', *own, *COMPILE, f'-DMOD_VERSION="{version}"', os.path.join('mods', mod, 'mod.cpp'), '-o', os.path.join('obj', mod, 'mod.o'))
    size = link(os.path.join(out, mod + '.dll'), *shared, os.path.join(obj, 'mod.o'), os.path.join(obj, 'version.o'))
    print(mod, version, size, 'bytes')

if __name__ == '__main__':
    wanted = [a for a in sys.argv[1:] if not a.startswith('--')] or list(MODS)
    for m in wanted:
        if m not in MODS: sys.exit(f'Not a mod of this repository: {m}')
    shared = shared_objects()
    for m in wanted: build(m, shared)
