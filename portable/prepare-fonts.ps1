# Copy the local game's font inputs; the repository does not distribute Windows fonts.
$commonGit = git -C $PSScriptRoot rev-parse --path-format=absolute --git-common-dir
$fontDestination = Join-Path (Split-Path $commonGit -Parent) 'toolchains/game18/fonts'
New-Item -ItemType Directory -Force -Path $fontDestination | Out-Null
Copy-Item -LiteralPath (Join-Path $env:WINDIR 'Fonts/msgothic.ttc') -Destination $fontDestination
foreach ($fontName in @('meiryo.ttc', 'msmincho.ttc')) {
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
