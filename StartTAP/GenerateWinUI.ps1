# Generate WinUI 3 projections separately from the solution's WinUI 2 headers.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$WindowsMetadata,
    [string]$RuntimeDirectory
)

$ErrorActionPreference = 'Stop'
if (!$RuntimeDirectory) {
    $runtime = Get-AppxPackage -Name Microsoft.WindowsAppRuntime.2 |
        Where-Object { $_.Architecture -eq 'X64' } |
        Sort-Object Version -Descending | Select-Object -First 1
    $RuntimeDirectory = $runtime.InstallLocation
}
if (!$RuntimeDirectory) { throw 'Install Windows App Runtime 2 x64 or set WinUIRuntimeDirectory to its metadata directory.' }
$packages = Join-Path $PSScriptRoot '..\packages'
$cpp = Join-Path $packages 'Microsoft.Windows.CppWinRT.2.0.230706.1\bin\cppwinrt.exe'
$web = Join-Path $packages 'Microsoft.Web.WebView2.1.0.1264.42\lib\Microsoft.Web.WebView2.Core.winmd'
$metadata = @(
    'Microsoft.UI.Xaml', 'Microsoft.UI', 'Microsoft.UI.Text', 'Microsoft.Graphics',
    'Microsoft.Foundation', 'Microsoft.Windows.ApplicationModel.Resources', 'Microsoft.Windows.Foundation'
) | ForEach-Object { Join-Path $RuntimeDirectory "$_.winmd" }
foreach ($file in @($cpp, $web, $WindowsMetadata) + $metadata) {
    if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing build input $file" }
}
& $cpp -in @metadata -ref $WindowsMetadata $web -out $OutputDirectory
if ($LASTEXITCODE) { throw "WinUI projection generation failed with exit code $LASTEXITCODE" }
