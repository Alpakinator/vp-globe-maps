#!/usr/bin/env python3
"""Makes the mod folder the VP launcher installs: pack.py PARTS_DIR OUT_DIR

PARTS_DIR holds the built programs of the 64-bit patch. OUT_DIR/<mod folder> is made anew."""
import hashlib, re, shutil, subprocess, sys
from pathlib import Path

MADE_FOR = '0.1b10'
COMMIT = '702d8704cc1eb819b8ff7de647cb22f895df8ecc'
START = '12ce879'  # where the source of COMMIT, unchanged, came into this repository
VERSION = 1
NAME = 'Globe for VP'
MOD_ID = '6a3c1f52-9d0e-4b7a-8c41-2f5be07d93a6'
SOURCE_AT = 'https://github.com/Alpakinator/vp-globe-maps'
PARTS = ('VP64Server.exe', 'CvGameCore_Expansion2.dll', 'shell_composite.dll')

ROOT = Path(__file__).resolve().parents[2]
CP = ROOT / '(1) Community Patch'
SOURCE = ('CvGameCoreDLL_Expansion2/', 'CvGameCoreDLLUtil/', 'CvGameDatabase/', 'CvLocalization/', 'CvWorldBuilderMap/', 'FirePlace/', 'ThirdPartyLibs/')


def git(*args):
    return subprocess.run(['git', '-C', ROOT, '-c', 'core.quotepath=off', *args], check=True, capture_output=True, text=True).stdout


def main():
    parts, out = Path(sys.argv[1]), Path(sys.argv[2]) / f'{NAME} (v {VERSION})'
    if out.exists():
        assert (out / 'DllSource/dll-mod.txt').exists(), f'{out} is not a folder this script made'
        shutil.rmtree(out)
    assert not git('status', '--porcelain', '--untracked-files=no').strip(), 'commit first: the mod is made from the last commit'
    source = out / 'DllSource'
    deleted = []
    for line in git('diff', '--name-status', '--no-renames', START, 'HEAD').splitlines():
        how, path = line.split('\t', 1)
        if not (path.startswith(SOURCE) or path == 'build_vp_clang.py'):
            continue
        if how == 'D':
            deleted.append(path)
            continue
        (source / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / path, source / path)
    lines = ['format = 1', f'made-for = {MADE_FOR}', f'commit = {COMMIT}', 'needs-64-bit = yes', *(f'delete = {p}' for p in deleted)]
    (source / 'parts').mkdir()
    for part in PARTS:
        shutil.copyfile(parts / part, source / 'parts' / part)
        lines.append(f'part = {part} ' + hashlib.sha256((parts / part).read_bytes()).hexdigest())
    (source / 'dll-mod.txt').write_text('\n'.join(lines) + '\n')

    files = []  # (path in the mod, in the game's file system)
    for path, vfs in (('Core Files/New Lua/GlobeView.lua', 0), ('Core Files/New Lua/GlobeCamera.lua', 0), ('Core Files/New Lua/GlobeCamera.xml', 0), ('Assets/UI/DC45_GlobeCamera.dds', 1),
                      ('Core Files/New Lua/MinimapShape.lua', 0), ('Core Files/New Lua/MinimapShape.xml', 0),
                      ('Core Files/Overrides/Includes/GlobeMaps.lua', 1), ('Core Files/Overrides/Includes/MapGenerator.lua', 1),
                      ('Core Files/Overrides/SetCivNames.lua', 1), ('Core Files/New Lua/WorldShape.lua', 1), ('Core Files/New Lua/WorldShape.xml', 1),
                      ('Core Files/New Lua/WorldShapeScript.lua', 1), ('Core Files/New Lua/WorldShapeScript.xml', 1)):
        name = 'Lua/' + Path(path).name
        (out / 'Lua').mkdir(exist_ok=True)
        if name.endswith('.dds'):  # an uncompressed picture shorter than its header says: the game draws other memory for the rest (a button's hover)
            data = (CP / path).read_bytes()
            height, width = (int.from_bytes(data[i:i + 4], 'little') for i in (12, 16))
            assert len(data) == 128 + width * height * 4, f'{path}: {len(data)} bytes for {width}x{height}'
        shutil.copyfile(CP / path, out / name)
        files.append((name, vfs))
    changes = CP / 'Database Changes'
    rows = re.findall(r'<Row>\s*<Type>GAMEOPTION_GLOBE(?:_VIEW)?</Type>.*?</Row>', (changes / 'CoreNewGameOptions.xml').read_text('utf-8'), re.S)
    text = re.findall(r'<Row Tag="TXT_KEY_(?:GAME_OPTION_GLOBE|WORLD_SHAPE|GLOBE_NO_DLL).*?</Row>', (changes / 'Text/en_US/CoreNewGameOptionText.xml').read_text('utf-8'), re.S)
    text += re.findall(r'<Row Tag="TXT_KEY_(?:MINIMAP_(?:SHOW|WHOLE)|GLOBE_CAMERA)_.*?</Row>', (changes / 'Text/en_US/UI/CoreNewUIText.xml').read_text('utf-8'), re.S)
    assert len(rows) == 2 and len(text) == 34
    (out / 'GlobeOption.xml').write_text('<?xml version="1.0" encoding="utf-8"?>\n<GameData>\n\t<GameOptions>\n\t\t' + '\n\t\t'.join(rows) + '\n\t</GameOptions>\n\t<Language_en_US>\n\t\t' + '\n\t\t'.join(text) + '\n\t</Language_en_US>\n</GameData>\n', 'utf-8')
    files.append(('GlobeOption.xml', 0))
    # the texts a player sees beside the mod; DllSource takes none
    notice = (ROOT / 'tools/globe/notice/NOTICE.txt').read_text('utf-8')
    for key, value in (('VERSION', VERSION), ('HEAD', git('rev-parse', 'HEAD').strip()), ('DATE', git('log', '-1', '--format=%cs').strip()),
                       ('MADE_FOR', MADE_FOR), ('SOURCE', SOURCE_AT)):
        assert '{' + key + '}' in notice, key
        notice = notice.replace('{' + key + '}', str(value))
    (out / 'NOTICE.txt').write_text(notice, 'utf-8')
    shutil.copyfile(ROOT / '64bit/LICENSE', out / 'VP64-LICENSE.txt')
    shutil.copyfile(ROOT / 'License.rtf', out / 'VoxPopuli-License.rtf')
    listed = ''.join(f'    <File md5="{hashlib.md5((out / p).read_bytes()).hexdigest().upper()}" import="{v}">{p}</File>\n' for p, v in files)
    (out / f'{NAME} (v {VERSION}).modinfo').write_text(f'''<?xml version="1.0" encoding="utf-8"?>
<Mod id="{MOD_ID}" version="{VERSION}">
  <Properties>
    <Name>{NAME}</Name>
    <Stability>Beta</Stability>
    <Teaser>Play on a globe of hexes and twelve pentagons</Teaser>
    <Description>Adds World Shape, Flat or Globe, to the setup of a game. Every random map that wraps from east to west can then be a globe. Needs Vox Populi with the 64-bit patch, installed by the VP launcher.</Description>
    <Authors>Alpakinator</Authors>
    <HideSetupGame>0</HideSetupGame>
    <AffectsSavedGames>1</AffectsSavedGames>
    <MinCompatibleSaveVersion>1</MinCompatibleSaveVersion>
    <SupportsSinglePlayer>1</SupportsSinglePlayer>
    <SupportsMultiplayer>0</SupportsMultiplayer>
    <SupportsHotSeat>1</SupportsHotSeat>
    <SupportsMac>0</SupportsMac>
    <ReloadAudioSystem>0</ReloadAudioSystem>
    <ReloadLandmarkSystem>0</ReloadLandmarkSystem>
    <ReloadStrategicViewSystem>0</ReloadStrategicViewSystem>
    <ReloadUnitSystem>0</ReloadUnitSystem>
  </Properties>
  <Dependencies>
    <Mod id="d1b6328c-ff44-4b0d-aad7-c657f83610cd" minversion="152" maxversion="999" title="(1) Community Patch" />
  </Dependencies>
  <References>
    <Mod id="8411a7a8-dad3-4622-a18e-fcc18324c799" minversion="17" maxversion="999" title="(2) Vox Populi" />
  </References>
  <Blocks />
  <Files>
{listed}  </Files>
  <Actions>
    <OnModActivated>
      <UpdateDatabase>GlobeOption.xml</UpdateDatabase>
    </OnModActivated>
  </Actions>
  <EntryPoints>
    <EntryPoint type="InGameUIAddin" file="Lua/GlobeView.lua">
      <Name>GlobeView</Name>
      <Description>Outlines and arcs on the globe</Description>
    </EntryPoint>
    <EntryPoint type="InGameUIAddin" file="Lua/GlobeCamera.xml">
      <Name>GlobeCamera</Name>
      <Description>The camera's angle on the globe</Description>
    </EntryPoint>
    <EntryPoint type="InGameUIAddin" file="Lua/MinimapShape.lua">
      <Name>MinimapShape</Name>
      <Description>The minimap in the shape of the map</Description>
    </EntryPoint>
  </EntryPoints>
</Mod>
''', 'utf-8')
    print(out)


main()
