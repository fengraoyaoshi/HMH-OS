param([Parameter(Mandatory=$true)][string]$Directory)
$ErrorActionPreference = 'Stop'
$folder = (Resolve-Path -LiteralPath $Directory).Path
$iso = Join-Path $folder 'HMH-OS-0.3.3-x86_64.iso'
$exe = Join-Path $folder 'HMH-OS-0.3.3-Windows.exe'
$seed = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\assets\storage\HMH-Data.qcow2.gz')).Path
$sha = (Get-FileHash -LiteralPath $iso -Algorithm SHA256).Hash
$stamp = [IO.Path]::GetTempFileName()
try {
    Set-Content -LiteralPath $stamp -Encoding ASCII -Value ('internal class Release { public const string Sha256 = "' + $sha + '"; }')
    $cc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
    & $cc /nologo /target:winexe /platform:x64 /codepage:65001 /optimize+ /reference:System.Windows.Forms.dll /reference:System.Drawing.dll "/resource:$seed,HMH.Data.gz" "/out:$exe" $stamp (Join-Path $PSScriptRoot 'Live.cs')
    if ($LASTEXITCODE -ne 0) { throw 'C# compiler failed.' }
} finally {
    Remove-Item -LiteralPath $stamp
}
