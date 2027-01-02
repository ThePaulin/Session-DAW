# Desktop installers

The macOS arm64 DMG and Windows x64 MSI include FFmpeg 7.1.6 for picture import. Session DAW launches it as a separate executable. The installed app uses its bundled copy by default. Set `SESSION_DAW_FFMPEG` to the full executable path to override it. Unpackaged builds can also find an installed FFmpeg on `PATH` or in a standard Homebrew location.

## Build the installer

Use CMake 3.25 or later. On macOS, use Xcode and run the FFmpeg build from a terminal on Apple silicon. On Windows, use Visual Studio 2022 and WiX Toolset 3 for the installer. Open the MSYS2 UCRT64 shell and install the FFmpeg build tools. [MSYS2 UCRT64 setup](https://www.mingw-w64.org/getting-started/msys2/)

```sh
# Windows UCRT64 shell only
pacman -S --needed curl diffutils make xz mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-nasm mingw-w64-ucrt-x86_64-pkgconf
```

Run the FFmpeg build from the repository root in a macOS terminal or the Windows UCRT64 shell.

```sh
bash packaging/build-ffmpeg.sh build/ffmpeg-runtime
```

Pass a local FFmpeg source archive as the optional second argument for an offline build. The script checks its SHA-256 against `packaging/ffmpeg-release.txt`. The build enables H.264 decoding in MOV and MP4, the filters used for preview, and the outputs used for indexing and decoding. The test fixture generator uses a separate FFmpeg with `libx264`.

From the repository root, run these commands in a macOS terminal or in Windows PowerShell. Substitute `windows` for `macos` in the first command on Windows.

```sh
cmake --preset macos -B build/desktop -DBUILD_TESTING=OFF -DSESSION_DAW_PACKAGE_DESKTOP=ON -DSESSION_DAW_FFMPEG_STAGE=build/ffmpeg-runtime
cmake --build build/desktop --config Release
cpack --config build/desktop/CPackConfig.cmake -C Release -B build/desktop-installers
```

The installers appear in `build/desktop-installers`. The macOS helper and app are ad hoc signed. The Windows MSI is unsigned. Production signing, macOS notarization, and H.264 distribution review are separate release steps. [FFmpeg legal guidance](https://ffmpeg.org/legal.html)

## Verify picture import from the package

Mount the DMG or install the MSI. Run `packaging/verify-desktop.py` with the full path to the installed Session DAW executable and `--fixture-ffmpeg` followed by the path to an FFmpeg with `libx264`. The verifier checks the installed FFmpeg version, license and source checksum. It checks MOV and MP4 imports with a restricted search path, verifies that Session DAW chose the bundled binary, then exercises the override.

The **Desktop installers** GitHub Actions workflow can also build and verify both installers. A manual run offers an option to retain the verified packages as workflow artifacts.

## FFmpeg source and notices

Both installers carry the corresponding unmodified FFmpeg source archive, LGPL text, upstream license notes, and the build script, source pin and configuration used for the helper. On macOS these files are in `Session DAW.app/Contents/Resources/ThirdParty/FFmpeg`. On Windows they are in `ThirdParty/FFmpeg` under the app’s installation directory. [FFmpeg 7.1.6 source](https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz)

The installers also include `Bravura-OFL.txt` in `ThirdParty` for the bundled score font. The installed-app verifier checks that the notice is present.

## Verification results

Both installer jobs passed for `46692ac`. The mounted macOS app and the installed Windows app used the bundled FFmpeg to import a 25 fps MP4 and a 29.97 drop-frame MOV with embedded timecode. Both also accepted the explicit FFmpeg override. The macOS job checked the nested signatures. The Windows job uninstalled the app and checked that its FFmpeg executable and notices were removed. [Desktop installer checks](https://github.com/ThePaulin/Session-DAW/actions/runs/53009822706)
