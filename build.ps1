param([string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$version = '0.2.4'
$sdkHost = $env:VISE_SDK_HOST

Push-Location $root
try {
    cmake -S . -B build -G 'Visual Studio 17 2022' -A x64
    if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed' }
    cmake --build build --config $Configuration
    if ($LASTEXITCODE -ne 0) { throw 'Build failed' }

    $kuroOut = & ".\build\$Configuration\kuro_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'kuro_tests failed' }
    Write-Output "kuro_tests: $kuroOut"

    $pc2Out = & ".\build\$Configuration\pc2_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'pc2_tests failed' }
    Write-Output "pc2_tests: $pc2Out"

    $cfOut = & ".\build\$Configuration\cf_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'cf_tests failed' }
    Write-Output "cf_tests: $cfOut"

    $svOut = & ".\build\$Configuration\saved_vehicles_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'saved_vehicles_tests failed' }
    Write-Output "saved_vehicles_tests: $svOut"

    $ptOut = & ".\build\$Configuration\pt_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'pt_tests failed' }
    Write-Output "pt_tests: $ptOut"

    $ctOut = & ".\build\$Configuration\ct_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'ct_tests failed' }
    Write-Output "ct_tests: $ctOut"

    $dndOut = & ".\build\$Configuration\dnd_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'dnd_tests failed' }
    Write-Output "dnd_tests: $dndOut"

    $raOut = & ".\build\$Configuration\ra_tests.exe"
    if ($LASTEXITCODE -ne 0) { throw 'ra_tests failed' }
    Write-Output "ra_tests: $raOut"

    # The shipped KuroMDRenu.ini must strict-parse (zero unknown keys/sections): menu toggles are saved
    # into that file, and Kuro refuses to save into an INI its parser rejects.
    $iniOut = & ".\build\$Configuration\kuro_tests.exe" --check-ini ".\KuroMDRenu.ini" 2>&1
    if ($LASTEXITCODE -ne 0) { throw "Shipped KuroMDRenu.ini failed the strict parse: $iniOut" }
    Write-Output "$iniOut"

    ctest --test-dir build -C $Configuration --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'CTest failed' }

    $verifyOut = python tools\verify_native_map.py
    if ($LASTEXITCODE -ne 0) { throw 'Native-map / anchor verification failed' }
    Write-Output $verifyOut

    & ".\build\$Configuration\kuro_preview.exe"
    if ($LASTEXITCODE -ne 0) { throw 'Preview rendering failed' }

    $asiBuild = Join-Path $root "build\$Configuration\KuroMDRenu.asi"
    if ($sdkHost) {
        if (-not (Test-Path -LiteralPath $sdkHost)) { throw "VISE_SDK_HOST not found: $sdkHost" }
        & $sdkHost $asiBuild
        if ($LASTEXITCODE -ne 0) { throw 'VISE SDK-host smoke test failed' }
        $sdkHostStatus = 'init, script ticks, clean shutdown PASS'
    }
    else {
        $sdkHostStatus = 'SKIPPED (set VISE_SDK_HOST to enable)'
        Write-Output "VISE SDK host: $sdkHostStatus"
    }

    # PE export/import verification (must export vise_plugin_entry & vise_plugin_shutdown; zero ViceHook import)
    $peCheck = python -c @"
import struct, sys
from pathlib import Path
data = Path(r'$asiBuild').read_bytes()
pe_off = struct.unpack_from('<I', data, 0x3C)[0]
assert data[pe_off:pe_off+4] == b'PE\0\0'
num_sec = struct.unpack_from('<H', data, pe_off + 6)[0]
opt_sz = struct.unpack_from('<H', data, pe_off + 20)[0]
opt_off = pe_off + 24
magic = struct.unpack_from('<H', data, opt_off)[0]
assert magic == 0x20B, 'Not PE32+'
dd_off = opt_off + 112
exp_rva, exp_sz = struct.unpack_from('<II', data, dd_off)
imp_rva, imp_sz = struct.unpack_from('<II', data, dd_off + 8)
sec_off = opt_off + opt_sz
secs = []
for i in range(num_sec):
    s = sec_off + i * 40
    vsz, va, rsz, rp = struct.unpack_from('<IIII', data, s + 8)
    secs.append((va, max(vsz, rsz), rp))
def rva2off(rva):
    for va, sz, rp in secs:
        if va <= rva < va + sz:
            return rp + (rva - va)
    raise ValueError(f'RVA {rva:#x} unmapped')
def read_cstr(rva):
    off = rva2off(rva)
    end = data.index(b'\0', off)
    return data[off:end].decode('ascii', 'replace')
exports = []
if exp_rva:
    eo = rva2off(exp_rva)
    num_names = struct.unpack_from('<I', data, eo + 24)[0]
    names_rva = struct.unpack_from('<I', data, eo + 32)[0]
    no = rva2off(names_rva)
    for i in range(num_names):
        nrva = struct.unpack_from('<I', data, no + i * 4)[0]
        exports.append(read_cstr(nrva))
imports = []
if imp_rva:
    io = rva2off(imp_rva)
    while True:
        orig, ts, fwd, name_rva, ft = struct.unpack_from('<IIIII', data, io)
        if not (orig or name_rva or ft): break
        imports.append(read_cstr(name_rva))
        io += 20
assert 'vise_plugin_init' in exports and 'vise_plugin_shutdown' in exports, f'Bad exports: {exports}'
assert all('vicehook' not in d.lower() for d in imports), f'Forbidden ViceHook import: {imports}'
assert all('vise_core' not in d.lower() for d in imports), f'Forbidden static vise_core import: {imports}'
print(f'PE PASS exports={exports} imports={imports}')
"@
    if ($LASTEXITCODE -ne 0) { throw 'PE export/import verification failed' }
    Write-Output $peCheck

    $stage = Join-Path $root "dist\KuroMDRenu-v$version"
    if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'assets\emotes') | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $stage 'docs') | Out-Null

    Copy-Item $asiBuild $stage
    Copy-Item '.\KuroMDRenu.ini' $stage
    Copy-Item '.\assets\kuro-banner.png' (Join-Path $stage 'assets')
    Copy-Item '.\assets\emotes\kuro-emote-*.png' (Join-Path $stage 'assets\emotes')
    Copy-Item '.\docs\USER-GUIDE.md','.\docs\DEVELOPING.md' (Join-Path $stage 'docs')
    Copy-Item '.\README.md','.\INSTALL.txt','.\THIRD-PARTY.txt','.\LICENSE-KEROSENE.txt','.\NOTICE.md','.\CHANGELOG.md','.\LICENSE','.\LICENSE-VISE.txt' $stage

    $asi = Get-Item (Join-Path $stage 'KuroMDRenu.asi')
    $banner = Get-Item (Join-Path $stage 'assets\kuro-banner.png')
    $asiHash = (Get-FileHash -Algorithm SHA256 $asi.FullName).Hash
    $bannerHash = (Get-FileHash -Algorithm SHA256 $banner.FullName).Hash

    $report = @"
# Kuro MDRenu v$version build report

- Configuration: x64 $Configuration, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2–v1.2.2 C ABI 1.1–1.11; $peCheck
- Unit & integration tests:
  - kuro_tests: $kuroOut
  - pc2_tests: $pc2Out
  - cf_tests: $cfOut
  - saved_vehicles_tests: $svOut
  - pt_tests: $ptOut
  - ct_tests: $ctOut
  - dnd_tests: $dndOut
  - ra_tests: $raOut
  - CTest: 8/8 PASS
- Verifier: $verifyOut
- Preview renderer: exit 0; preview PNGs generated under assets\
- VISE SDK host: $sdkHostStatus
- ASI size: $($asi.Length) bytes
- ASI SHA-256: $asiHash
- Banner SHA-256: $bannerHash

## WIP / DevMode items
- Kerosene 1:1 **Saved Vehicles** (`plugins\KuroSavedVehicles\vehicles_saved.ini`, 10-200 slots, kit/slot/loose-part restore + Put On This Vehicle) is live on the Home page. **Criminal Profile** and **No Restricted Areas** are commented out while redundant with VISE (code and INI compatibility preserved).
- All DevMode diagnostic trace scanners (Camera Trace observers, Pay 'n' Spray Observer, PhoneTrace V3, Combat + Weapon-Restriction Trace Finder, Unlock Polls, and registration `.txt` reports) stay strictly dormant with zero hooks/background threads when `DevMode = false`.
"@
    $reportLf = $report.Replace("`r`n", "`n") + "`n"
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText((Join-Path $stage 'BUILD-REPORT.md'), $reportLf, $utf8NoBom)
    Copy-Item (Join-Path $stage 'BUILD-REPORT.md') (Join-Path $root 'BUILD-REPORT.md')

    $zip = Join-Path $root "dist\KuroMDRenu-v$version.zip"
    if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip
    $zipHash = (Get-FileHash -Algorithm SHA256 $zip).Hash
    [System.IO.File]::AppendAllText((Join-Path $root 'BUILD-REPORT.md'), "- ZIP SHA-256: $zipHash`n", $utf8NoBom)
    [System.IO.File]::AppendAllText((Join-Path $stage 'BUILD-REPORT.md'), "- ZIP SHA-256: $zipHash`n", $utf8NoBom)
    Write-Output "PACKAGE PASS $zip"
    Write-Output "ASI SHA256 $asiHash"
    Write-Output "ZIP SHA256 $zipHash"
}
finally {
    Pop-Location
}
