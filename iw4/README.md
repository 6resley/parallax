# IW4iris

A movie-making editor for **Call of Duty: Modern Warfare 2 (2009)** demos, on the **IW4x** client (the 64-bit game of
IW4x r5444 and later). It is the MW2 game module of [T6Iris](https://github.com/SonderEnterprises/T6Iris), which is
built on [Iris Studio](https://github.com/yerbisonline/IrisStudio), a fork of
[IWXMVM](https://github.com/reallyluckyy/IWXMVM). GPL-3.0, as they are.

> [!WARNING]
> **Offline only.** Demos, private matches you host yourself, and the menu. Never join a public lobby or someone else's
> server with it loaded. The loader refuses to load while the game is on someone else's server.

> [!NOTE]
> **Test build.** Most of the code was written by an AI (Claude), directed and tested by its maker on one PC. Expect
> rough edges.

## What it does

- **Film:** play a demo with a timeline you can click, pause, skip and rewind.
- **Cam:** free camera, camera paths with keyframes, a camera on a bone (barrel cam, head cam), depth of field.
- **Element:** sun, fog, colour, HUD switches, effects of the map.
- **Cast:** characters you place in the film, with the game's animations, guns, poses, props in their hands, shots
  with muzzle flash, tracers, hits and sound.
- **Rec:** video straight from the game (needs `ffmpeg.exe` in the game's folder), with passes such as green screen.

The characters, guns, animations and effects are the ones already inside your own copy of the game: nothing of the
game's is in this repository or in the download. The pictures in the editor's libraries are taken by the editor on
your own PC and kept in `<game>\iris\thumbs`.

## What you need

- Modern Warfare 2 with **IW4x** (64-bit `iw4x.exe`).
- The **DirectX End-User Runtime (June 2010)** from Microsoft (for `d3dx9_43.dll`).
- The **Microsoft Visual C++ 2015-2022 Redistributable (x64)**.
- For recording: `ffmpeg.exe` copied into the game's folder.

## Using it

1. Start MW2 through IW4x and wait at the main menu.
2. Double-click **Load IW4iris.bat** (it needs `IW4iris.dll` and `iw4-injector.exe` beside it).
3. The editor appears over the menu. **F1** hides and shows it. Pick a demo in the **Film** tab.
4. It has to be loaded again every time the game is started.

To leave a demo: **STOP** next to its name in the Film tab, or hide the editor with F1 and press **Escape**.

### Antivirus

The editor works by loading itself into the running game. Antivirus programs see that as suspicious: Microsoft
Defender has closed the game and removed `iw4x.exe` over it ("Behavior:Win32/DefenseEvasion.A!ml"). Whether to allow
it is your decision. If you do: Windows Security > Virus & threat protection > Protection history > that entry >
Actions > Restore, and Allow on device.

## Building

Visual Studio 2022 Build Tools (C++), the DirectX SDK (June 2010) with `DXSDK_DIR` set, then:

```
MSBuild iw4\iw4.vcxproj /p:Configuration=Release /p:Platform=x64 /p:SolutionDir=<repository>\
MSBuild tools\iw4-injector\iw4-injector.vcxproj /p:Configuration=Release /p:Platform=x64 /p:SolutionDir=<repository>\
```

The addresses in `iw4/src/Addresses.hpp` are those of one `iw4x.exe` (checked when it loads, `iw4/src/Binary.hpp`): a
game update that replaces that file needs them found again.

## Credits

- [IWXMVM](https://github.com/reallyluckyy/IWXMVM) and its contributors
- [Iris Studio](https://github.com/yerbisonline/IrisStudio)
- [T6Iris](https://github.com/SonderEnterprises/T6Iris)
- [IW4x](https://github.com/iw4x/iw4x-client), whose open source documents much of the game
