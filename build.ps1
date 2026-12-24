# Checks, tests and builds the setup file. Needs Blood 0.0.22, LLVM, and Visual Studio's C++ tools.
param([switch]$SkipTests)
$ErrorActionPreference = 'Stop'
$env:Path = "$env:LOCALAPPDATA\Programs\Blood\bin;$env:ProgramFiles\LLVM\bin;$env:Path"
Push-Location $PSScriptRoot
try {
    $about = Get-Content app\about.blood -Raw
    function About($key) { [regex]::Match($about, "const ${key}: str = `"(.*)`"").Groups[1].Value }
    $version = About VERSION; $file = About FILE; $out = Join-Path $PSScriptRoot "$file-Setup.exe"
    if ($version -notmatch '^\d{1,3}\.\d{1,3}\.\d{1,3}$') { throw "VERSION has to look like 1.2.3, not '$version'" }
    # The package file repeats the version and lists every Windows function used. Keep it in step.
    $names = [regex]::Matches((Get-Content app\win32.blood -Raw), '= "(\w+)"') | ForEach-Object { $_.Groups[1].Value } | Where-Object { $_ -notlike 'bloodymirror_*' } | Sort-Object -Unique
    $list = "symbols: [`n            `"bloodymirror_*`",`n" + (($names | ForEach-Object { "            `"$_`",`n" }) -join '') + '        ]'
    $old = Get-Content app\package.blood -Raw
    $new = [regex]::Replace($old, '(?s)symbols: \[.*?\n        \]', $list) -replace '(?m)^    version: ".*"', "    version: `"$version`""
    if ($new -cne $old) { [IO.File]::WriteAllText("$PSScriptRoot\app\package.blood", $new) }

    if (-not (Test-Path art\icon.ico) -or -not (Test-Path art\logo.rgba)) { & tools\make-art.ps1 }
    if (-not $SkipTests) {
        blood check;         if ($LASTEXITCODE) { throw 'check failed' }
        blood test bloodymirror; if ($LASTEXITCODE) { throw 'tests failed' }
    }
    blood build bloodymirror.main -o "$file-Setup.exe"; if ($LASTEXITCODE) { throw 'build failed (is the setup file still open?)' }
    # Blood 0.0.22 can only build console programs. Mark this one as a windowed app, so that no
    # console opens: a two-byte field in the program's header, 3 = console, 2 = windowed.
    $bytes = [IO.File]::ReadAllBytes($out)
    $field = [BitConverter]::ToInt32($bytes, 0x3C) + 0x5C
    if ($bytes[$field] -notin 2, 3) { throw 'unexpected program header' }
    $bytes[$field] = 2
    [IO.File]::WriteAllBytes($out, $bytes)
    # Blood can't embed icons either, so add them, the logo and the version to the finished file.
    $q = { param($s) $s.Replace('\', '\\').Replace('"', '""') }
    $n = $version.Replace('.', ',') + ',0'; $name = & $q (About NAME); $by = & $q (About PUBLISHER)
    $rc = Join-Path ([IO.Path]::GetTempPath()) "$file-$PID"
    # The web app carries its pictures inside the page.
    $b64 = { param($f) [Convert]::ToBase64String([IO.File]::ReadAllBytes((Resolve-Path $f).Path)) }
    $small = if (Test-Path art\icon-small-source.png) { 'art\icon-small-source.png' } else { 'art\icon.png' }
    $page = (Get-Content web\index.html -Raw).Replace('{{ICON}}', (& $b64 $small)).Replace('{{LOGO}}', (& $b64 art\logo.png))
    [IO.File]::WriteAllText("$rc.html", $page)
    @"
1 ICON "$((Resolve-Path art\icon.ico).Path.Replace('\', '\\'))"
2 RCDATA "$((Resolve-Path art\logo.rgba).Path.Replace('\', '\\'))"
3 RCDATA "$("$rc.html".Replace('\', '\\'))"
1 VERSIONINFO
FILEVERSION $n
PRODUCTVERSION $n
{
  BLOCK "StringFileInfo" { BLOCK "040904b0" {
    VALUE "CompanyName", "$by"
    VALUE "FileDescription", "$name"
    VALUE "ProductName", "$name"
    VALUE "FileVersion", "$version"
    VALUE "ProductVersion", "$version"
  } }
  BLOCK "VarFileInfo" { VALUE "Translation", 0x409, 1200 }
}
"@ | Set-Content "$rc.rc" -Encoding utf8
    llvm-rc /C 65001 /FO "$rc.res" "$rc.rc"; if ($LASTEXITCODE) { throw 'resources failed' }
    & tools\add-resources.ps1 -Exe $out -Res "$rc.res"
    Remove-Item "$rc.rc", "$rc.res", "$rc.html"
    "Built $out $version ($([math]::Round((Get-Item $out).Length / 1MB, 1)) MB)"
} finally { Pop-Location }
