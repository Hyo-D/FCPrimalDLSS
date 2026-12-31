# Far Cry Primal DLAA / DLSS / Frame Generation (beta)

An unofficial mod that replaces the game's SMAA T2x with NVIDIA DLAA or DLSS, and adds frame generation with Reflex.
It is a proxy `dinput8.dll` and changes no game files. Not made or endorsed by Ubisoft or NVIDIA, and not part of Luma.

*[Español más abajo](#español)*

> **Beta.** Tested on one PC only: RTX 5070 Ti, 2560x1440 at 240 Hz and 1920x1080, Windows 11, Steam version, borderless window.
> Reports from RTX 20, 30 and 40 cards, other resolutions and Ubisoft Connect are welcome.

| Card | DLAA / DLSS | Frame generation |
|---|---|---|
| RTX 50 | yes | 2x to 6x |
| RTX 40 | yes | 2x |
| RTX 20 / 30 | yes | no |
| GTX, AMD, Intel | no | no |

## Install
1. Download the ZIP from [Releases](https://github.com/Hyo-D/FCPrimalDLSS/releases) and extract it into the game's folder `bin`, where `FCPrimal.exe` is.
2. Start `get_nvidia_files.bat` there. It downloads NVIDIA's files from NVIDIA, checks them and copies them.

NVIDIA's DLLs are not in this ZIP. If you prefer one that has everything in it and needs no script, get it from
[Nexus Mods](https://www.nexusmods.com/farcryprimal/mods/48); the mod is the same. [What the script does, whether it is safe, and how to do it by hand](SECURITY.md).

In the game, set Anti-Aliasing to **SMAA**, and use the borderless window for frame generation.

**Insert** opens the menu, **F8** compares with the original picture, **F6 / F7** change the sharpness.

![The menu](docs/menu.png)

### DLSS model
The menu can change NVIDIA's model while you play. **Auto** is NVIDIA's own choice (M for Performance, K for the others).

| Model | NVIDIA's description, in short | Time on an RTX 5070 Ti* |
|---|---|---|
| J | like K, less ghosting, more flicker | 0.94 ms |
| K | good picture at a moderate cost | 0.96 ms |
| L | sharpest and most stable, slowest | 1.84 ms |
| M | close to L, but faster | 1.57 ms |

L and M work on every RTX card, but are much slower on RTX 20 and 30.
\* Performance at 2560x1440, sharpening included, measured in the test program.

## Reporting a problem
Open an issue with your graphics card, driver, resolution, Windows version, Steam or Ubisoft Connect, and the file
`bin\primal_dlaa\dlaa.log`. Have a look at the file before you attach it.

## Build
Needs Windows, git and Visual Studio 2022 or newer with the C++ tools.
```
get_dependencies.bat
build.bat
```
The result is `build\dinput8.dll`. The one in `build\test` is only for the tests: it also obeys environment variables. NVIDIA's SDK files are downloaded from NVIDIA and have their own licence. Please do not add
them to this repository.

## How it works
- With SMAA T2x the game moves the camera between two positions. `camera.cpp` replaces them with 16 (Halton).
- `hooks.cpp` recognises the game's passes by the hash of their shaders. `dlaa.cpp` takes the picture before SMAA, the
  depth and the motion vectors, and writes DLSS's result where the game's own would go. If anything does not fit, that frame
  uses the normal SMAA.
- `low_resolution.cpp` makes the game draw fewer pixels for DLSS. For that it adds three settings to `GamerProfile.xml` at the
  start, and removes them with the first frame. `still_picture.cpp` repairs the background of the pause menu.
- `dx12_presenter.cpp` shows the D3D11 frames through D3D12, which `frame_generation.cpp` (Streamline) needs.
- `pacing.cpp` waits before the game reads the mouse, so that frames do not queue up between the game's threads.

## Tests
`test/stand_in.cpp` stands in for the game and measures the picture. It needs shaders captured from your own copy of the game,
which are Ubisoft's and are therefore not here. Without them, only `build\test\cards.exe` can run. The frame generation tests
expect NVIDIA's six files in `third_party\framegen`.

## Licence and credits
MIT, see `LICENSE`. Parts come from [FarCry4-DLSS](https://github.com/s1910238061/FarCry4-DLSS) (MIT, see `LICENSE-FarCry4-DLSS.txt`). The menu uses
[Dear ImGui](https://github.com/ocornut/imgui) (MIT). Built with the NVIDIA DLSS SDK and
[Streamline](https://github.com/NVIDIA-RTX/Streamline); their licences are in `licenses`.
Developed with the help of AI (Claude).

## Español
Mod no oficial que cambia el SMAA T2x del juego por DLAA o DLSS de NVIDIA y añade frame generation con Reflex. **Es una
beta** probada en un solo PC (RTX 5070 Ti, 1440p y 1080p, Steam, sin bordes).

Descarga el ZIP desde [Releases](https://github.com/Hyo-D/FCPrimalDLSS/releases), extráelo en la carpeta `bin` del juego y ejecuta `get_nvidia_files.bat`: baja los
archivos de NVIDIA de sus páginas oficiales y los comprueba. [Qué hace y si es seguro](SECURITY.md#español).
Si prefieres un ZIP con todo incluido y sin script, está en [Nexus Mods](https://www.nexusmods.com/farcryprimal/mods/48); el mod es el mismo. En el juego, pon Anti-Aliasing en **SMAA**. **Insert** abre el menú, donde puedes cambiar el idioma a español
y elegir el modelo de DLSS (**Auto** es la elección de NVIDIA).

Si algo falla, abre un *issue* con tu gráfica, controlador, resolución, versión de Windows, si usas Steam o Ubisoft Connect, y el
archivo `bin\primal_dlaa\dlaa.log`. Revísalo antes de adjuntarlo.
