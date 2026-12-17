# Run from an x64 Visual Studio Developer PowerShell after building Release|x64.
$ErrorActionPreference = 'Stop'
Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $generated = Join-Path $PWD 'StartTAP\x64\Release\Generated Files'
    $winui = Join-Path $PWD 'StartTAP\x64\Release\WinUI'
    if (!(Test-Path -LiteralPath "$generated\winrt\base.h") -or
        !(Test-Path -LiteralPath "$winui\winrt\Microsoft.UI.Xaml.Controls.h")) {
        throw 'Build start.sln for Release|x64 first to generate the C++/WinRT headers.'
    }
    $output = New-Item -ItemType Directory -Force -Path 'x64\tests'
    $flags = @(
        '/nologo', '/std:c++17', '/EHsc', '/permissive-', '/W3', '/WX', '/MT', '/bigobj',
        '/utf-8', '/MP', '/DUNICODE', '/D_UNICODE', "/I$winui", "/I$generated", '/Fox64\tests\',
        '/Fex64\tests\XamlTests.exe', 'tests\XamlTests.cpp', 'StartTAP\VisualTreeWatcher.cpp',
        'StartTAP\Highlights.cpp', 'StartTAP\misc.cpp', 'StartTAP\WidgetBoard.cpp', '/link', '/MANIFEST:EMBED', '/MANIFESTINPUT:tests\XamlTests.manifest',
        'windowsapp.lib', 'ole32.lib', 'oleaut32.lib', 'user32.lib', 'advapi32.lib', 'uuid.lib'
    )
    & cl.exe @flags
    if ($LASTEXITCODE) { throw "Test build failed with exit code $LASTEXITCODE" }
    & "$($output.FullName)\XamlTests.exe"
    if ($LASTEXITCODE) { throw "Test run failed with exit code $LASTEXITCODE" }
}
finally {
    Pop-Location
}
