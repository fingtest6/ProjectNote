param(
    [string]$ProjectRoot = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$ReleaseExe = "",
    [string]$Version = "0.1.0",
    [string]$QtBinDir = "D:\Qt\6.12.0\mingw_64\bin",
    [string]$MingwBinDir = "D:\Qt\Tools\mingw1310_64\bin"
)

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

function Invoke-Checked {
    param(
        [Parameter(Mandatory = $true)][string]$Exe,
        [Parameter(Mandatory = $true)][string[]]$Args,
        [Parameter(Mandatory = $true)][string]$Label
    )
    Write-Host "==> $Label"
    & $Exe @Args
    if ($LASTEXITCODE -ne 0) {
        throw "$Label failed with exit code $LASTEXITCODE"
    }
}

if ([string]::IsNullOrWhiteSpace($ReleaseExe)) {
    $ReleaseExe = Join-Path $ProjectRoot "build\Desktop_Qt_6_12_0_MinGW_64_bit_Release\ProjectNote.exe"
}

if (-not (Test-Path $ReleaseExe)) {
    throw "Release executable not found: $ReleaseExe"
}

$GppExe = Join-Path $MingwBinDir "g++.exe"
$WindresExe = Join-Path $MingwBinDir "windres.exe"
$WinDeployQtExe = Join-Path $QtBinDir "windeployqt.exe"
$IconPath = Join-Path $ProjectRoot "resources\icons\app_icon.ico"
$MascotPngPath = Join-Path $ProjectRoot "resources\icons\app_icon_256.png"
$ManifestPath = Join-Path $PSScriptRoot "setup_manifest.xml"

foreach ($required in @($GppExe, $WindresExe, $WinDeployQtExe, $IconPath, $MascotPngPath, $ManifestPath)) {
    if (-not (Test-Path $required)) {
        throw "Required build file not found: $required"
    }
}

$env:PATH = "$MingwBinDir;$QtBinDir;$env:PATH"

$BuildWorkDir = Join-Path $ProjectRoot "build\installer_win64"
$StageDir = Join-Path $BuildWorkDir "stage"
$PortableStageDir = Join-Path $BuildWorkDir "stage_portable"
$OutputDir = Join-Path $ProjectRoot "build\Release_Packages"

if (Test-Path $BuildWorkDir) {
    Remove-Item -Recurse -Force $BuildWorkDir
}
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
New-Item -ItemType Directory -Force -Path $PortableStageDir | Out-Null
New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null

# 1. Stage clean ProjectNote.exe and run windeployqt
$StagedExe = Join-Path $StageDir "ProjectNote.exe"
Copy-Item -Force $ReleaseExe $StagedExe
Invoke-Checked -Exe $WinDeployQtExe -Args @("--release", "--no-system-d3d-compiler", $StagedExe) -Label "Deploying Qt runtime via windeployqt"

# Verify stage directory is clean of CMake/build junk
$junk = Get-ChildItem -Path $StageDir -Recurse -File | Where-Object {
    $_.Extension -in @(".cmake", ".o", ".a", ".obj", ".pdb", ".lib") -or $_.Name -eq "Makefile"
}
if ($junk) {
    $junkList = ($junk | Select-Object -ExpandProperty FullName) -join "; "
    throw "Unexpected build artifacts detected in staging dir: $junkList"
}

# 2. Build Portable ZIP BEFORE adding Uninstall.exe
Copy-Item -Recurse -Force (Join-Path $StageDir "*") $PortableStageDir
$PortableZip = Join-Path $OutputDir ("ProjectNote-Portable-{0}-win64.zip" -f $Version)
if (Test-Path $PortableZip) {
    Remove-Item -Force $PortableZip
}
Write-Host "==> Creating portable archive: $PortableZip"
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($PortableStageDir, $PortableZip, [System.IO.Compression.CompressionLevel]::Optimal, $false)

# 3. Generate .rc and compile Uninstall.exe into staging directory
$utf8NoBom = New-Object System.Text.UTF8Encoding $false
$IconRc = $IconPath.Replace('\', '/')
$MascotPngRc = $MascotPngPath.Replace('\', '/')
$ManifestRc = $ManifestPath.Replace('\', '/')
$verParts = $Version.Split('.')
while ($verParts.Count -lt 4) { $verParts += "0" }
$verComma = ($verParts[0..3] -join ",")
$verDot = ($verParts[0..3] -join ".")

$UninstallRc = Join-Path $BuildWorkDir "uninstall.rc"
$UninstallRes = Join-Path $BuildWorkDir "uninstall.res"
$UninstallRcContent = @"
#include <windows.h>
#pragma code_page(65001)

101 ICON "$IconRc"
202 RCDATA "$MascotPngRc"
1 RT_MANIFEST "$ManifestRc"

VS_VERSION_INFO VERSIONINFO
FILEVERSION $verComma
PRODUCTVERSION $verComma
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS VOS__WINDOWS32
FILETYPE VFT_APP
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "080404b0"
        BEGIN
            VALUE "CompanyName", "ProjectNote"
            VALUE "FileDescription", "项目便签 卸载程序"
            VALUE "FileVersion", "$verDot"
            VALUE "InternalName", "Uninstall.exe"
            VALUE "OriginalFilename", "Uninstall.exe"
            VALUE "ProductName", "项目便签 (ProjectNote)"
            VALUE "ProductVersion", "$verDot"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0804, 1200
    END
END
"@
[System.IO.File]::WriteAllText($UninstallRc, $UninstallRcContent, $utf8NoBom)

Invoke-Checked -Exe $WindresExe -Args @("-c", "65001", "-i", $UninstallRc, "-O", "coff", "-o", $UninstallRes) -Label "Compiling uninstall resources"

$CommonFlags = @(
    "-std=gnu++17",
    "-Os",
    "-s",
    "-D_WIN32_WINNT=0x0A00",
    "-DWINVER=0x0A00",
    "-DUNICODE",
    "-D_UNICODE",
    "-finput-charset=UTF-8",
    "-municode",
    "-mwindows",
    "-static",
    "-static-libgcc",
    "-static-libstdc++"
)
$WinLibs = @("-lcomctl32", "-lshell32", "-lole32", "-luuid", "-lgdi32", "-ladvapi32", "-lgdiplus")

$UninstallExe = Join-Path $StageDir "Uninstall.exe"
$UninstallCpp = Join-Path $PSScriptRoot "uninstall_main.cpp"
Invoke-Checked -Exe $GppExe -Args ($CommonFlags + @($UninstallCpp, $UninstallRes, "-o", $UninstallExe) + $WinLibs) -Label "Linking Uninstall.exe"

# 4. Compile pack_payload.exe and generate payload.bin
$PackPayloadExe = Join-Path $BuildWorkDir "pack_payload.exe"
$PackPayloadCpp = Join-Path $PSScriptRoot "pack_payload.cpp"
$PayloadBin = Join-Path $BuildWorkDir "payload.bin"

Invoke-Checked -Exe $GppExe -Args @(
    "-std=gnu++17", "-O2", "-s",
    "-D_WIN32_WINNT=0x0A00", "-DWINVER=0x0A00", "-DUNICODE", "-D_UNICODE", "-finput-charset=UTF-8",
    "-static", "-static-libgcc", "-static-libstdc++",
    $PackPayloadCpp, "-o", $PackPayloadExe,
    "-lz", "-lshell32", "-lole32", "-luuid", "-lgdi32", "-ladvapi32", "-lcomctl32"
) -Label "Compiling pack_payload tool"

Invoke-Checked -Exe $PackPayloadExe -Args @($StageDir, $PayloadBin) -Label "Compressing installer payload"

# 5. Generate setup.rc and link final Setup EXE
$PayloadRc = $PayloadBin.Replace('\', '/')
$SetupRc = Join-Path $BuildWorkDir "setup.rc"
$SetupRes = Join-Path $BuildWorkDir "setup.res"
$SetupExe = Join-Path $OutputDir ("ProjectNote-Setup-{0}-win64.exe" -f $Version)
if (Test-Path $SetupExe) {
    Remove-Item -Force $SetupExe
}

$SetupRcContent = @"
#include <windows.h>
#pragma code_page(65001)

101 ICON "$IconRc"
201 RCDATA "$PayloadRc"
202 RCDATA "$MascotPngRc"
1 RT_MANIFEST "$ManifestRc"

VS_VERSION_INFO VERSIONINFO
FILEVERSION $verComma
PRODUCTVERSION $verComma
FILEFLAGSMASK 0x3fL
FILEFLAGS 0x0L
FILEOS VOS__WINDOWS32
FILETYPE VFT_APP
FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "080404b0"
        BEGIN
            VALUE "CompanyName", "ProjectNote"
            VALUE "FileDescription", "项目便签 安装程序"
            VALUE "FileVersion", "$verDot"
            VALUE "InternalName", "ProjectNote-Setup.exe"
            VALUE "OriginalFilename", "ProjectNote-Setup-$Version-win64.exe"
            VALUE "ProductName", "项目便签 (ProjectNote)"
            VALUE "ProductVersion", "$verDot"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x0804, 1200
    END
END
"@
[System.IO.File]::WriteAllText($SetupRc, $SetupRcContent, $utf8NoBom)

Invoke-Checked -Exe $WindresExe -Args @("-c", "65001", "-i", $SetupRc, "-O", "coff", "-o", $SetupRes) -Label "Compiling setup resources"

$SetupCpp = Join-Path $PSScriptRoot "setup_main.cpp"
Invoke-Checked -Exe $GppExe -Args ($CommonFlags + @($SetupCpp, $SetupRes, "-o", $SetupExe, "-lz") + $WinLibs) -Label "Linking $SetupExe"

Write-Host ""
Write-Host "=== Build Artifacts Summary ==="
foreach ($artifact in @($SetupExe, $PortableZip)) {
    $fi = Get-Item $artifact
    $hash = (Get-FileHash -Algorithm SHA256 $artifact).Hash
    Write-Host ("File: {0} | Size: {1} bytes ({2:N2} MB) | Modified: {3} | SHA256: {4}" -f $fi.FullName, $fi.Length, ($fi.Length / 1MB), $fi.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"), $hash)
}
