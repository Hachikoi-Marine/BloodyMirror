# Installs, updates and removes the app for real, but with its folders pointed inside -Out, under
# names of its own, so an installed copy is left alone.
# Only its own startup and uninstall registry entries are touched, and removed again.
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference='Stop'
$about=Get-Content "$PSScriptRoot\..\app\about.blood" -Raw
function About($key){ [regex]::Match($about,"const ${key}: str = `"(.*)`"").Groups[1].Value }
$name=About NAME; $file=About FILE; $tray=$about -match 'BACKGROUND: bool = true'; $copies=if($tray){2}else{1}
$cancelX,$closeX,$answerY,$keepX,$keepY=460,534,329,324,511 # the buttons of the closing question, and the switch
$cv='HKCU:\Software\Microsoft\Windows\CurrentVersion'
if ((Test-Path "$cv\Uninstall\$file Test") -or (Get-ItemProperty "$cv\Run")."$name Test") { throw 'left over from an earlier test; remove it first.' }
if (Test-Path $Out) { throw "$Out already exists" }
$Out=(New-Item -ItemType Directory $Out).FullName
New-Item -ItemType Directory "$Out\setup","$Out\local","$Out\temp","$Out\roaming\Microsoft\Windows\Start Menu\Programs" | Out-Null
Copy-Item $Exe "$Out\setup\$file-Setup.exe"
$feed="$Out\feed"; New-Item -ItemType Directory $feed | Out-Null; Copy-Item $Exe "$feed\$file-Setup.exe"
$hash=(Get-FileHash $Exe).Hash.ToLower()
function Release($version,$digest){ @{tag_name="v$version";assets=@(@{name="$file-Setup.exe";digest="sha256:$digest"})} | ConvertTo-Json -Depth 5 | Set-Content "$feed\latest.json" }
Release '0.0.1' $hash
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Threading;
public static class T {
  [DllImport("user32", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32")] public static extern IntPtr GetClassLongPtr(IntPtr h, int i);
  [DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  public static IntPtr Wait(string c, string t){ for(int i=0;i<100;i++){ var h=FindWindow(c,t); if(h!=IntPtr.Zero) return h; Thread.Sleep(100);} throw new Exception("no window: "+t); }
  public static void Click(IntPtr h,double x,double y){ double s=GetDpiForWindow(h)/96.0; var p=(IntPtr)(((int)(y*s)<<16)|((int)(x*s)&0xFFFF)); PostMessage(h,0x200,IntPtr.Zero,p); Thread.Sleep(60); PostMessage(h,0x201,(IntPtr)1,p); Thread.Sleep(60); PostMessage(h,0x202,IntPtr.Zero,p); Thread.Sleep(350); }
}
'@
[void][T]::SetProcessDpiAwarenessContext([IntPtr](-4))
$old=@{}; foreach($n in 'LOCALAPPDATA','APPDATA','TEMP','TMP','BLOODYMIRROR_TEST','BLOODYMIRROR_TEST_FEED'){ $old[$n]=[Environment]::GetEnvironmentVariable($n) }
function Sandbox { $env:LOCALAPPDATA="$Out\local"; $env:APPDATA="$Out\roaming"; $env:TEMP=$env:TMP="$Out\temp"; $env:BLOODYMIRROR_TEST='1'; $env:BLOODYMIRROR_TEST_FEED='file:///'+$feed.Replace('\','/')+'/' }
function Restore { foreach($n in $old.Keys){ [Environment]::SetEnvironmentVariable($n,$old[$n]) } }
function Launch($file,$a){ Sandbox; try { if($a){ Start-Process $file $a -PassThru }else{ Start-Process $file -PassThru } } finally { Restore } }
$fail=0
function Ours { @(Get-Process "$file*" -ErrorAction SilentlyContinue | Where-Object Path -like "$Out\*") }
function Check($what,$ok){ if($ok){"ok    $what"}else{"FAIL  $what"; $script:fail++} }
function Until($f){ for($i=0;$i -lt 120;$i++){ if(& $f){return $true}; Start-Sleep -Milliseconds 100 }; $false }
$app="$Out\local\Programs\$file\$file.exe"; $lnk="$Out\roaming\Microsoft\Windows\Start Menu\Programs\$name.lnk"
function Startup { (Get-ItemProperty "$cv\Run")."$name Test" }
try {
  $p=Launch "$Out\setup\$file-Setup.exe"; $h=[T]::Wait('BloodUiWindowClass',"Install $name Test"); Start-Sleep -Milliseconds 900
  & "$PSScriptRoot\shot.ps1" -ProcId $p.Id -Out "$Out\install"
  Check 'the window has an icon' ([T]::GetClassLongPtr($h,-14) -ne [IntPtr]::Zero)
  [T]::Click($h,210,316)
  $w=[T]::Wait('BloodUiWindowClass',"$name Test"); Start-Sleep -Milliseconds 900
  $q=Ours | Where-Object MainWindowHandle -eq $w; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\app"
  Check 'installs, then opens the settings' ($p.HasExited -and $q.Path -eq $app)
  Check 'never starts with Windows' (-not (Startup))
  Check 'Start menu entry points to it' ((New-Object -ComObject WScript.Shell).CreateShortcut($lnk).TargetPath -eq $app)
  Check 'listed under installed apps' ((Get-ItemProperty "$cv\Uninstall\$file Test").UninstallString -eq "`"$app`" --uninstall")
  Check 'the publisher is shown' ((Get-ItemProperty "$cv\Uninstall\$file Test").Publisher -eq (About PUBLISHER) -and (Get-Item $app).VersionInfo.CompanyName -eq (About PUBLISHER))
  $set="$Out\local\Programs\$file\settings.json"; Set-Content $set '{"role":"device","name":"mine","key":"00","on":true}'
  Check 'the right number of copies running' (Until { @(Ours).Count -eq $copies })

  # With these settings the sharing copy runs too, so there is one more from here on.
  $copies++
  # Update while it is running. Early versions left a startup entry; put one there to see it go.
  Set-ItemProperty "$cv\Run" "$name Test" "`"$app`" --engine"
    $p=Launch "$Out\setup\$file-Setup.exe"; $h=[T]::Wait('BloodUiWindowClass',"Install $name Test"); Start-Sleep -Milliseconds 900
  & "$PSScriptRoot\shot.ps1" -ProcId $p.Id -Out "$Out\update"
  $before=@(Ours).Id; [T]::Click($h,210,316)
  Check 'updating replaces the running copy' (Until { $p.HasExited -and @(Ours | Where-Object Id -notin $before).Count -eq $copies })
  Check 'updating keeps your settings' ((Get-Content $set -Raw | ConvertFrom-Json).name -eq 'mine')
  Check 'updating removes an old startup entry' (-not (Startup))

  # A newer release appears.
  function Found { $m=[IO.MemoryMappedFiles.MemoryMappedFile]::OpenExisting("Local\${file}Block Test"); $v=$m.CreateViewAccessor(0,4096,'Read'); $n=$v.ReadUInt32(16); $v.Dispose(); $m.Dispose(); $n }
  function OpenOffer { if($tray){ [void][T]::PostMessage([T]::Wait("$name host Test",$null),0x8010,[IntPtr]::Zero,[IntPtr]0x405) }else{ [void](Launch $app '--update') }; $o=[T]::Wait('BloodUiWindowClass',"$name update Test"); Start-Sleep -Milliseconds 900; $o }
  function OfferShot($n){ $q=Ours | Where-Object MainWindowTitle -eq "$name update Test"; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\$n" }
  Start-Sleep -Milliseconds 1500; Check 'an older release is not offered' ((Found) -eq 0)
  Release '99.1.2' $hash; [void](Launch $app '--check'); Check 'a newer release is noticed' (Until { (Found) -eq 99*1048576+1024+2 })
  Start-Sleep -Milliseconds 300; $w=[T]::Wait('BloodUiWindowClass',"$name Test"); $q=Ours | Where-Object MainWindowHandle -eq $w; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\app-update"
  $o=OpenOffer; OfferShot 'offer'; [T]::Click($o,165,374)
  Check 'Later is remembered' (Until { (Get-Content "$Out\local\Programs\$file\skipped-update.txt" -ErrorAction SilentlyContinue) -eq '99.1.2' })
  $before=@(Ours).Id; Release '99.1.2' ('0'*64); $o=OpenOffer; [T]::Click($o,250,374); Start-Sleep -Milliseconds 1500; OfferShot 'damaged'
  Check 'a download that does not match is refused and deleted' (-not (Test-Path "$Out\temp\$file-Update.exe") -and @($before | Where-Object { $_ -notin @(Ours).Id }).Count -eq 0)
  [void][T]::PostMessage($o,0x10,[IntPtr]::Zero,[IntPtr]::Zero); [void](Until { [T]::FindWindow('BloodUiWindowClass',"$name update Test") -eq [IntPtr]::Zero })
  # The offer opens for one release, then a newer one comes out: Update must install the newer one.
  Release '99.1.2' ('0'*64); $o=OpenOffer; Release '99.1.3' $hash; [T]::Click($o,250,374)
  Check 'Update installs the newest one and reopens it' (Until { $now=@(Ours).Id; @($now | Where-Object { $_ -in $before }).Count -eq 0 -and $now.Count -eq $copies -and [T]::FindWindow('BloodUiWindowClass',"$name Test") -ne [IntPtr]::Zero })
  Check 'your settings are kept' ((Get-Content $set -Raw | ConvertFrom-Json).name -eq 'mine' -and -not (Startup))

  # The X asks first, then closes everything. With the switch on, it only closes the window.
  function Main { [T]::FindWindow('BloodUiWindowClass',"$name Test") }
  function PressX { $script:w=[T]::Wait('BloodUiWindowClass',"$name Test"); Start-Sleep -Milliseconds 700; [void][T]::PostMessage($w,0x10,[IntPtr]::Zero,[IntPtr]::Zero); Start-Sleep -Milliseconds 700 }
  PressX; $q=Ours | Where-Object MainWindowHandle -eq $w; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\closing"
  Check 'the X asks before it closes anything' ((Main) -ne [IntPtr]::Zero -and @(Ours).Count -eq $copies)
  [T]::Click($w,$cancelX,$answerY); Check 'Cancel keeps everything running' ((Main) -ne [IntPtr]::Zero -and @(Ours).Count -eq $copies)
  PressX; [T]::Click($w,$closeX,$answerY); Check 'Close it ends the window and everything behind it' (Until { @(Ours).Count -eq 0 })
  Check 'it is still set to connect the next time' ((Get-Content $set -Raw | ConvertFrom-Json).on)
  [void](Launch $app ''); [void][T]::Wait('BloodUiWindowClass',"$name Test"); Check 'opening it again starts everything' (Until { @(Ours).Count -eq $copies })
  Start-Sleep -Milliseconds 700; [T]::Click((Main),$keepX,$keepY); Check 'the switch is saved' (Until { (Get-Content $set -Raw | ConvertFrom-Json).keep_running })
  PressX; Check 'with the switch on, only the window closes' (Until { (Main) -eq [IntPtr]::Zero -and @(Ours).Count -eq $copies-1 })

  $p=Launch $app '--uninstall'; $d=[T]::Wait('#32770',"$name Test"); [void][T]::PostMessage($d,0x111,[IntPtr]6,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
  $d=[T]::Wait('#32770',"$name Test"); [void][T]::PostMessage($d,0x111,[IntPtr]2,[IntPtr]::Zero); [void](Until { $p.HasExited })
  Check 'uninstall stops it' (@(Ours).Count -eq 0)
  Check 'uninstall removes files, shortcut and entries' (-not (Test-Path "$Out\local\Programs\$file") -and -not (Test-Path $lnk) -and -not (Test-Path "$cv\Uninstall\$file Test") -and -not (Startup))
} finally {
  Ours | Stop-Process
  if((Startup) -like "*$Out*"){ Remove-ItemProperty "$cv\Run" "$name Test" }
  if((Get-ItemProperty "$cv\Uninstall\$file Test" -ErrorAction SilentlyContinue).InstallLocation -like "$Out*"){ Remove-Item "$cv\Uninstall\$file Test" }
  if($fail){"$fail FAILED"}else{'done'}
}
