# Native Options for mkw-recomp

Source for the PC Options plugin and 5K runtime changes. Targets the v0.1.21 runtime, plugin API 6 and the 1.8.0 game layout. The plugin exposes Graphics, Sound, Controls, General, Advanced, Hacks and Quit Game. Controls opens with Map Controller. The home screen has a separate Select/Minus quit shortcut beside Free Roam. Its confirmation defaults to Cancel and uses a colored highlight on the active button.

## Update a working Windows installation

Close the game. With Python 3 and Pillow installed, run the following from this repository in PowerShell. The installer uses the Zig compiler already in the game's setup directory, builds the plugin and backs up the active DLL before replacing it.

```powershell
py -3 -m pip install Pillow
py -3 build.py 'C:\PC Games\Mario Kart World\mkw-recomp'
```

This update requires the working GraphicsNative mod, title hooks and menu layout already enabled. For a new machine, restore those prerequisites from your own local working installation. The title hook manifest in the earlier installer contained retail instruction bytes, so this repository does not distribute that bootstrap. The rebuild uses a local bold italic font for the quit labels. Set MKW_UI_FONT to a local TrueType font path to override the default Windows Arial Bold Italic.

## Apply the 5K changes

From a clean adriadam10/mkw-recomp v0.1.21 checkout, apply this repository's patch and build the runtime using that checkout's build instructions.

```powershell
git apply --check 'C:\path\to\mkw-recomp-mods\patches\5k.patch'
git apply 'C:\path\to\mkw-recomp-mods\patches\5k.patch'
```

The patch adds 5120 × 2880 display output and the 2880p internal resolution preset. The upstream 120 fps frame-generation setting is available through the plugin's runtime settings. The simulation rate is separate.

## Layout development

The Python files in layout/ transform local game resources. build_overlay.py accepts the original 1.8.0 title and shortcut archives and a new output directory. It generates the red cog from geometry. Its dependencies are Pillow, astc-encoder-py and zstandard (or Python's compression.zstd). panes.py adds the PC settings text panes to a local layout using the upstream tools/i18n/game_texts.py SARC reader. Layout outputs contain game resources and must stay local. A working installation already has the necessary layouts.

## Source provenance

src/mkw_plugin.h comes from adriadam10/mkw-recomp commit 35f011183598c33396469fec4754e348962b626b under the included MIT license. patches/5k.patch modifies that project's PC runtime. The other sources implement the mod, draw its artwork, or transform user-supplied files locally. The deliverable excludes ROMs, game executables, instruction payload manifests, generated guest code, extracted archives, screenshots, captured glyphs, font files and prebuilt plugins.
