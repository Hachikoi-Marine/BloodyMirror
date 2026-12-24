# Captures one process's top-level windows to PNG (only that window, not the desktop).
param([int]$ProcId, [string]$Out)
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public static class W {
  public delegate bool P(IntPtr h, IntPtr l);
  [DllImport("user32")] public static extern bool EnumWindows(P p, IntPtr l);
  [DllImport("user32")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
  [DllImport("user32")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  [DllImport("user32", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  public struct R { public int l,t,r,b; }
  [DllImport("user32")] public static extern bool GetWindowRect(IntPtr h, out R r);
  public static List<IntPtr> Of(uint pid) { var o=new List<IntPtr>(); EnumWindows((h,l)=>{uint p; GetWindowThreadProcessId(h,out p); if(p==pid&&IsWindowVisible(h)) o.Add(h); return true;}, IntPtr.Zero); return o; }
}
'@
[void][W]::SetProcessDpiAwarenessContext([IntPtr](-4))
$i=0
foreach($h in [W]::Of($ProcId)){ $r=New-Object W+R; [void][W]::GetWindowRect($h,[ref]$r); $w=$r.r-$r.l; $t=$r.b-$r.t; if($w -lt 20 -or $t -lt 20){continue}
 $sb=New-Object Text.StringBuilder 200; [void][W]::GetWindowTextW($h,$sb,200)
 $b=New-Object Drawing.Bitmap $w,$t; $g=[Drawing.Graphics]::FromImage($b); $dc=$g.GetHdc(); [void][W]::PrintWindow($h,$dc,2); $g.ReleaseHdc($dc); $f="$Out-$i.png"; $b.Save($f); "$f ${w}x$t '$sb'"; $i++ }
