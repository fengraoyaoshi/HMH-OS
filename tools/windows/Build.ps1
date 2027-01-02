param([Parameter(Mandatory=$true)][string]$Directory)
$ErrorActionPreference = 'Stop'
$folder = (Resolve-Path -LiteralPath $Directory).Path
$version = '0.3.6'
$iso = Join-Path $folder "HMH-OS-$version-x86_64.iso"
$exe = Join-Path $folder "HMH-OS-$version-Windows.exe"
$seed = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\assets\storage\HMH-Data.qcow2.gz')).Path
$sha = (Get-FileHash -LiteralPath $iso -Algorithm SHA256).Hash
$stamp = [IO.Path]::GetTempFileName()
$manifest = [IO.Path]::GetTempFileName()
try {
    Set-Content -LiteralPath $stamp -Encoding ASCII -Value @"
[assembly: System.Reflection.AssemblyVersion("$version.0")]
internal static class Release {
    public const string Version = "$version";
    public const string Sha256 = "$sha";
}
"@
    Set-Content -LiteralPath $manifest -Encoding ASCII -Value @'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security><requestedPrivileges>
      <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
    </requestedPrivileges></security>
  </trustInfo>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAware xmlns="http://schemas.microsoft.com/SMI/2005/WindowsSettings">true</dpiAware>
    </windowsSettings>
  </application>
</assembly>
'@
    $cc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    & $cc /nologo /target:winexe /platform:x64 /codepage:65001 /optimize+ /reference:System.Windows.Forms.dll /reference:System.Drawing.dll "/win32manifest:$manifest" "/resource:$seed,HMH.Data.gz" "/out:$exe" $stamp (Join-Path $PSScriptRoot 'Live.cs')
    if ($LASTEXITCODE -ne 0) { throw 'C# compiler failed.' }
} finally {
    Remove-Item -LiteralPath $stamp, $manifest
}
