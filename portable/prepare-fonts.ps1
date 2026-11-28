$ErrorActionPreference = 'Stop'
# Copy the local game's font inputs; the repository does not distribute Windows fonts.
$commonGit = git -C $PSScriptRoot rev-parse --path-format=absolute --git-common-dir
$fontDestination = Join-Path (Split-Path $commonGit -Parent) 'toolchains/game18/fonts'
New-Item -ItemType Directory -Force -Path $fontDestination | Out-Null
foreach ($fontName in @('msgothic.ttc', 'meiryo.ttc', 'msmincho.ttc')) {
    $fontSource = Join-Path $env:WINDIR "Fonts/$fontName"
    if (Test-Path -LiteralPath $fontSource) {
        Copy-Item -LiteralPath $fontSource -Destination $fontDestination
    }
}

# These are existing GDI inputs, imported with the fonts for the portable renderer.
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class Th18FontSettings {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool SystemParametersInfoW(uint action, uint parameter, out uint value, uint flags);
}
'@
$fontSettings = New-Object System.Collections.Generic.List[byte]
foreach ($setting in @(0x004a, 0x200a, 0x200c, 0x2012)) {
    [uint32]$settingValue = 0
    [void][Th18FontSettings]::SystemParametersInfoW($setting, 0, [ref]$settingValue, 0)
    $fontSettings.AddRange([BitConverter]::GetBytes($settingValue))
}
[IO.File]::WriteAllBytes((Join-Path $fontDestination 'gdi-settings.dat'), $fontSettings.ToArray())

# Build user-owned glyph coverage with the same Windows font mapper and DIB as the original.
Add-Type -Path (Join-Path $PSScriptRoot 'Th18GdiFonts.cs')
$pack = Join-Path $fontDestination 'th18-gdi.bin'
$temporary = Join-Path $fontDestination ([IO.Path]::GetRandomFileName())
try {
    [Th18GdiFonts]::Write($temporary, (Join-Path $PSScriptRoot '../src/platform/text_styles.h'),
        (Join-Path $PSScriptRoot '../src/platform/cp932_table.h'))
    if ([IO.File]::Exists($pack)) { [IO.File]::Replace($temporary, $pack, [System.Management.Automation.Language.NullString]::Value) }
    else { [IO.File]::Move($temporary, $pack) }
} finally {
    if ([IO.File]::Exists($temporary)) { [IO.File]::Delete($temporary) }
}
