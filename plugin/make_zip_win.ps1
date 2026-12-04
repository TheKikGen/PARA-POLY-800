# SPDX-License-Identifier: GPL-3.0-or-later
# (from PRO8)
# Builds plugin\build\PARA-POLY-800-<version>-windows-x64.zip from a finished Release build (see README.md):
#   PARA-POLY-800(.vst3 / .clap) and PARA-POLY-800EX(.vst3 / .clap), licenses, install notes.
#   powershell -ExecutionPolicy Bypass -File plugin\make_zip_win.ps1
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$V = "0.0.4"
$build = Join-Path $here "build"
$out = Join-Path $build "out"

function Find-One($pattern) {
    $search = {
        param($root)
        $all = Get-ChildItem -Path $root -Recurse -Filter $pattern -ErrorAction SilentlyContinue |
               Where-Object { $_.FullName -notmatch "\\_deps\\|\\CMakeFiles\\|\\zip\\" }
        $rel = $all | Where-Object { $_.FullName -match "\\Release\\" } | Select-Object -First 1
        if ($rel) { return $rel }
        return ($all | Where-Object { $_.FullName -notmatch "\\Debug\\" } | Select-Object -First 1)
    }
    $hit = & $search $out
    if (-not $hit) { $hit = & $search $build }
    if (-not $hit) { throw "not found: $pattern (build the Release configuration first)" }
    return $hit
}
$stage = Join-Path $build "zip\PARA-POLY-800-$V-windows-x64"
if (Test-Path (Join-Path $build "zip")) { Remove-Item -Recurse -Force (Join-Path $build "zip") }
New-Item -ItemType Directory -Force -Path $stage | Out-Null
foreach ($n in @("PARA-POLY-800", "PARA-POLY-800EX")) {
    $vst3 = Find-One "$n.vst3"   # the bundle folder (Contents\x86_64-win\<name>.vst3 inside)
    $clap = Find-One "$n.clap"
    if ($vst3.PSIsContainer -eq $false) { throw "$n.vst3 should be a bundle folder, found a file: $($vst3.FullName)" }
    Copy-Item -Recurse $vst3.FullName (Join-Path $stage "$n.vst3")
    Copy-Item $clap.FullName (Join-Path $stage "$n.clap")
}
Copy-Item (Join-Path $here "..\LICENSE") (Join-Path $stage "LICENSE.txt")

# third-party licenses + the WebView2 SDK loader (statically linked on Windows)
$tpl = Get-Content -Raw (Join-Path $here "resources\THIRD_PARTY_LICENSES.txt")
$wv = Get-ChildItem -Path (Join-Path $build "_deps") -Recurse -Filter "LICENSE.txt" -ErrorAction SilentlyContinue | Where-Object { $_.FullName -match "webview2" } | Select-Object -First 1
if ($tpl -match "WebView2") { }   # already in resources\THIRD_PARTY_LICENSES.txt
elseif ($wv) {
    $sep = "=" * 80
    $tpl += "`r`n`r`n$sep`r`nMicrosoft Edge WebView2 SDK (WebView2LoaderStatic, Windows build only)`r`n$sep`r`n`r`n" + (Get-Content -Raw $wv.FullName)
} else { Write-Warning "WebView2 SDK LICENSE.txt not found under build\_deps: add it to THIRD_PARTY_LICENSES.txt by hand" }
Set-Content -Path (Join-Path $stage "THIRD_PARTY_LICENSES.txt") -Value $tpl -Encoding UTF8

@"
PARA/POLY-800 $V (alpha) for Windows (x64) - Poly-800 model built from measurements of a real unit, VST3 + CLAP
  PARA-POLY-800    the original instrument
  PARA-POLY-800EX  with extensions (poly VCFs, unison, MG1, delay, reverb)
DSP by mtzvfilm - ig: mtzv_film

Install
  VST3: copy the folders PARA-POLY-800.vst3 and PARA-POLY-800EX.vst3 to
        C:\Program Files\Common Files\VST3
  CLAP: copy PARA-POLY-800.clap and PARA-POLY-800EX.clap to
        C:\Program Files\Common Files\CLAP
  Then rescan plugins in your DAW.

The panel uses the Microsoft Edge WebView2 Runtime (built into Windows 10 / 11).
If the panel stays empty, install it: https://developer.microsoft.com/microsoft-edge/webview2/

User banks live in %APPDATA%\PARA-POLY-800 and %APPDATA%\PARA-POLY-800EX (user_presets.json); settings in
%APPDATA%\PARA-POLY-800\settings.json.

PARA/POLY-800 is free software under the GNU GPL v3.0 (LICENSE.txt); third-party licenses in THIRD_PARTY_LICENSES.txt.
Not affiliated with or endorsed by Korg Inc.; Korg and Poly-800 are trademarks of Korg Inc.
"@ | Set-Content -Path (Join-Path $stage "README.txt") -Encoding UTF8

$zip = Join-Path $build "PARA-POLY-800-$V-windows-x64.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
# zip with forward slashes (Compress-Archive in Windows PowerShell 5 writes backslashes, which other unzip tools turn
# into file names instead of folders): Windows 10+ tar (bsdtar), else .NET with explicit entry names
$tar = Get-Command tar.exe -ErrorAction SilentlyContinue
if ($tar) {
    Push-Location (Split-Path -Parent $stage)
    try {
        & $tar.Source -a -c -f $zip (Split-Path -Leaf $stage)
        if ($LASTEXITCODE -ne 0) { throw "tar.exe failed with exit code $LASTEXITCODE" }
    } finally {
        Pop-Location
    }
}
else {
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    $root = Split-Path -Parent $stage
    $za = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
    Get-ChildItem -Path $stage -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($root.Length + 1).Replace('\', '/')
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($za, $_.FullName, $rel) | Out-Null
    }
    $za.Dispose()
}
Write-Host "built $zip"
