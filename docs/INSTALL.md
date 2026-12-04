# Installing PARA/POLY-800 0.0.4 alpha

The package contains **PARA/POLY-800** and **PARA/POLY-800EX**. PARA models the original instrument's shared filter. EX adds polyphonic filtering, mono and unison modes, extended modulation, delay and reverb.

## macOS

1. Quit the DAW and open `PARA-POLY-800-0.0.4.pkg`.
2. Select the instruments and formats you want. Choose Audio Unit for Logic Pro. The installer targets `/Library/Audio/Plug-Ins` and includes Apple silicon and Intel binaries. The builds target macOS 11 or later. Administrator approval may be required.
3. If you previously installed the same formats manually in `~/Library/Audio/Plug-Ins`, move those older bundles out of that folder to avoid loading two copies. The system-wide installer uses a different location.
4. Open your DAW. In Logic Pro, choose **AU Instruments → Mtzv**.

This alpha installer has no Developer ID installer signature or Apple notarization. The plug-in bundles are signed ad hoc. If macOS blocks the downloaded installer, verify its source first and follow Apple's instructions for **Privacy & Security → Open Anyway**. [Apple Support](https://support.apple.com/en-us/102445)

## Windows x64

The prebuilt Windows x64 ZIP remains on **0.0.3 alpha** (`PARA-POLY-800-0.0.3-windows-x64.zip`) for this release and will receive the `0.0.4` fixes in the next release. Extract both instrument variants and copy the formats you want to use, or build `0.0.4` from source below.

- VST3 bundles go in `C:\Program Files\Common Files\VST3`.
- CLAP files go in `C:\Program Files\Common Files\CLAP`, or the CLAP folder configured in your DAW.

The editor uses Microsoft Edge WebView2 Runtime. Rescan plug-ins in the DAW after installation.

### Build from source

Use Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, Git, and CMake 3.24 or newer. The first CMake configuration fetches the VST3 SDK and WebView2 SDK from GitHub and NuGet.

Open PowerShell in the extracted source directory and run:

```powershell
cmake -S plugin -B plugin/build -G "Visual Studio 17 2022" -A x64
cmake --build plugin/build --config Release
powershell -ExecutionPolicy Bypass -File plugin\make_zip_win.ps1
```

The last command packages the two CLAP plug-ins and two VST3 bundles and prints the output ZIP path.

## Preset import

Use **Import** in the preset panel and choose a user bank. You can import Poly-800 cassette backups in WAV or AIFF. The MkII SysEx importer reads the shared patch settings. The MkII's digital delay and EQ settings are outside this model.
