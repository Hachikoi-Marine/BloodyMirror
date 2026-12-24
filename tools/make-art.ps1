# Makes art/icon.ico, art/icon.png, art/logo.rgba and art/logo.png.
#   art/icon-source.(png|jpg)  the symbol alone: title bar, taskbar, tray and program file
#   art/icon-small-source.(png|jpg)  optional: a simpler symbol for sizes up to 48
#   art/logo-source.(png|jpg)  symbol and name together: installer and update windows
# A picture with a transparent background is used as it is. On a dark, even background the background
# is removed; raise -Dark if some of it is left, lower it if the edge of the symbol gets eaten.
# With no source pictures, it draws a plain stand-in from the app's name.
param([int]$Dark = 38, [int]$Seam = 7, [int]$LiftFrom = 26, [int]$LiftTo = 70)
$ErrorActionPreference='Stop'
$art=(Resolve-Path "$PSScriptRoot\..\art").Path
Add-Type -ReferencedAssemblies System.Drawing.Common,System.Drawing.Primitives,System.Collections,System.Private.Windows.GdiPlus,System.Private.Windows.Core -IgnoreWarnings -WarningAction SilentlyContinue -CompilerOptions '/unsafe' @'
using System; using System.IO; using System.Collections.Generic; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public class Pic { public int W,H; public byte[] P; // BGRA
  public Pic(int w,int h){W=w;H=h;P=new byte[w*h*4];}
  public static Pic Load(string f){ using(var b=new Bitmap(f)){ var p=new Pic(b.Width,b.Height); var d=b.LockBits(new Rectangle(0,0,p.W,p.H),ImageLockMode.ReadOnly,PixelFormat.Format32bppArgb); Marshal.Copy(d.Scan0,p.P,0,p.P.Length); b.UnlockBits(d); return p; } }
  public byte[] Png(){ using(var b=new Bitmap(W,H,PixelFormat.Format32bppArgb)){ var d=b.LockBits(new Rectangle(0,0,W,H),ImageLockMode.WriteOnly,PixelFormat.Format32bppArgb); Marshal.Copy(P,0,d.Scan0,P.Length); b.UnlockBits(d); var m=new MemoryStream(); b.Save(m,ImageFormat.Png); return m.ToArray(); } }
  public bool Clear(){ return P[3]<250; }
  int Max(int i){ return Math.Max(P[i*4],Math.Max(P[i*4+1],P[i*4+2])); }
  static bool[] Grow(bool[] a,int W,int H,int r){ var o=new bool[a.Length]; for(int y=0;y<H;y++)for(int x=0;x<W;x++){ int i=y*W+x; if(!a[i])continue; bool edge=x==0||y==0||x==W-1||y==H-1||!a[i-1]||!a[i+1]||!a[i-W]||!a[i+W]; o[i]=true; if(edge) for(int v=-r;v<=r;v++)for(int u=-r;u<=r;u++){ int X=x+u,Y=y+v; if(u*u+v*v<=r*r&&X>=0&&Y>=0&&X<W&&Y<H) o[Y*W+X]=true; } } return o; }
  static bool[] Not(bool[] a){ var o=new bool[a.Length]; for(int i=0;i<a.Length;i++)o[i]=!a[i]; return o; }
  // Everything the dark backdrop can reach from the corner is clear; small dark seams stay solid.
  public void CutOut(int dark,int seam){ var fg=new bool[W*H]; for(int i=0;i<fg.Length;i++) fg[i]=Max(i)>dark;
    fg=Not(Grow(Not(Grow(fg,W,H,seam)),W,H,seam+1));
    var bg=new bool[W*H]; var q=new Stack<int>(); q.Push(0); bg[0]=true; while(q.Count>0){ int i=q.Pop(),x=i%W,y=i/W; if(x>0&&!bg[i-1]&&!fg[i-1]){bg[i-1]=true;q.Push(i-1);} if(x<W-1&&!bg[i+1]&&!fg[i+1]){bg[i+1]=true;q.Push(i+1);} if(y>0&&!bg[i-W]&&!fg[i-W]){bg[i-W]=true;q.Push(i-W);} if(y<H-1&&!bg[i+W]&&!fg[i+W]){bg[i+W]=true;q.Push(i+W);} }
    for(int i=0;i<bg.Length;i++) P[i*4+3]=(byte)(bg[i]?0:255); }
  // For showing on a dark window: brightness becomes opacity, so the backdrop melts away.
  public void Lift(int lo,int hi){ for(int i=0;i<W*H;i++){ int m=Max(i); P[i*4+3]=(byte)Math.Clamp((m-lo)*255/(hi-lo),0,255); } }
  public Rectangle Box(int a){ int l=W,t=H,r=0,b=0; for(int y=0;y<H;y++)for(int x=0;x<W;x++) if(P[(y*W+x)*4+3]>a){ l=Math.Min(l,x);r=Math.Max(r,x+1);t=Math.Min(t,y);b=Math.Max(b,y+1);} return new Rectangle(l,t,r-l,b-t); }
  // Area average, weighted by opacity.
  public Pic Scale(double L,double T,double w,double h,int ow,int oh){ var o=new Pic(ow,oh); for(int y=0;y<oh;y++)for(int x=0;x<ow;x++){ double x0=L+x*w/ow,x1=L+(x+1)*w/ow,y0=T+y*h/oh,y1=T+(y+1)*h/oh,A=0,B=0,G=0,R=0,N=0;
      for(int v=(int)Math.Floor(y0);v<y1;v++)for(int u=(int)Math.Floor(x0);u<x1;u++){ double k=(Math.Min(x1,u+1)-Math.Max(x0,u))*(Math.Min(y1,v+1)-Math.Max(y0,v)); if(k<=0)continue; N+=k; if(u<0||v<0||u>=W||v>=H)continue; int i=(v*W+u)*4; double a=P[i+3]*k; A+=a;B+=P[i]*a;G+=P[i+1]*a;R+=P[i+2]*a; }
      int j=(y*ow+x)*4; if(A>0){o.P[j]=(byte)Math.Round(B/A);o.P[j+1]=(byte)Math.Round(G/A);o.P[j+2]=(byte)Math.Round(R/A);} o.P[j+3]=(byte)Math.Round(A/N); } return o; }
  public byte[] Dib(){ var m=new MemoryStream(); var w=new BinaryWriter(m); w.Write(40);w.Write(W);w.Write(H*2);w.Write((short)1);w.Write((short)32);w.Write(0);w.Write(0);w.Write(0);w.Write(0);w.Write(0);w.Write(0);
    for(int y=H-1;y>=0;y--) w.Write(P,y*W*4,W*4); int row=((W+31)/32)*4; for(int y=H-1;y>=0;y--){ var r=new byte[row]; for(int x=0;x<W;x++) if(P[(y*W+x)*4+3]==0) r[x/8]|=(byte)(0x80>>(x%8)); w.Write(r);} return m.ToArray(); }
  public static void Ico(string f,Pic[] ps){ var w=new BinaryWriter(File.Create(f)); w.Write((short)0);w.Write((short)1);w.Write((short)ps.Length); int at=6+16*ps.Length; var ds=new List<byte[]>(); foreach(var p in ps){ var d=p.W>=256?p.Png():p.Dib(); ds.Add(d); w.Write((byte)p.W);w.Write((byte)p.H);w.Write((short)0);w.Write((short)1);w.Write((short)32);w.Write(d.Length);w.Write(at);at+=d.Length;} foreach(var d in ds)w.Write(d); w.Close(); }
  public byte[] Rgba(){ var o=(byte[])P.Clone(); for(int i=0;i<o.Length;i+=4){ o[i]=P[i+2]; o[i+2]=P[i]; } return o; }
}
'@
$about=Get-Content "$art\..\app\about.blood" -Raw; $name=[regex]::Match($about,'const NAME: str = "(.*)"').Groups[1].Value
function Source($n){ Get-ChildItem $art -File | Where-Object { $_.BaseName -eq "$n-source" -and $_.Extension -in '.png','.jpg','.jpeg' } | Select-Object -First 1 -ExpandProperty FullName }
function StandIn([bool]$withName){
  $c=New-Object Drawing.Bitmap 1200,900; $g=[Drawing.Graphics]::FromImage($c); $g.SmoothingMode='AntiAlias'; $g.TextRenderingHint='AntiAlias'
  $size=560; $x=(1200-$size)/2; $y=20; $r=130; $p=New-Object Drawing.Drawing2D.GraphicsPath
  $p.AddArc($x,$y,$r*2,$r*2,180,90); $p.AddArc($x+$size-$r*2,$y,$r*2,$r*2,270,90); $p.AddArc($x+$size-$r*2,$y+$size-$r*2,$r*2,$r*2,0,90); $p.AddArc($x,$y+$size-$r*2,$r*2,$r*2,90,90); $p.CloseFigure()
  $g.FillPath((New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(229,72,77))),$p)
  $f=New-Object Drawing.StringFormat; $f.Alignment='Center'; $f.LineAlignment='Center'
  $g.DrawString($name.Substring(0,1).ToUpper(),(New-Object Drawing.Font 'Segoe UI Semibold',300),[Drawing.Brushes]::White,[Drawing.RectangleF]::new($x,$y+10,$size,$size),$f)
  if($withName){ $pt=130; do{ $font=New-Object Drawing.Font 'Segoe UI Semibold',$pt; $wide=$g.MeasureString($name,$font).Width; $pt-=6 }while($wide -gt 1160 -and $pt -gt 20); $g.DrawString($name,$font,[Drawing.Brushes]::WhiteSmoke,[Drawing.RectangleF]::new(0,620,1200,260),$f) }
  $g.Dispose(); $t=Join-Path ([IO.Path]::GetTempPath()) "stand-in-$PID.png"; $c.Save($t); $c.Dispose(); $t
}
$src=Source 'icon'; $made=!$src; if($made){ $src=StandIn $false }
$p=[Pic]::Load($src); if(!$p.Clear()){ $p.CutOut($Dark,$Seam) }; $b=$p.Box(0)
$side=[math]::Max($b.Height,$b.Width)*1.02; $l=$b.X+$b.Width/2-$side/2; $t=$b.Y+$b.Height/2-$side/2
$tiny=Source 'icon-small'; if($tiny){ $z=[Pic]::Load($tiny); if(!$z.Clear()){ $z.CutOut($Dark,$Seam) }; $zb=$z.Box(0); $zs=[math]::Max($zb.Height,$zb.Width)*1.02; $zl=$zb.X+$zb.Width/2-$zs/2; $zt=$zb.Y+$zb.Height/2-$zs/2 }
function At($n){ if($tiny -and $n -le 48){ $z.Scale($zl,$zt,$zs,$zs,$n,$n) }else{ $p.Scale($l,$t,$side,$side,$n,$n) } }
[Pic]::Ico("$art\icon.ico",[Pic[]]@(16,20,24,32,40,48,64,128,256 | ForEach-Object { At $_ }))
[IO.File]::WriteAllBytes("$art\icon.png",$p.Scale($l,$t,$side,$side,512,512).Png())
$src2=Source 'logo'; if(!$src2){ $src2=if($made){ StandIn $true }else{ $src } }
$q=[Pic]::Load($src2); if(!$q.Clear()){ $q.Lift($LiftFrom,$LiftTo) }; $b=$q.Box(120)
$k=[math]::Min(480/$b.Width,428/$b.Height); $w=[int][math]::Round($b.Width*$k); $h=[int][math]::Round($b.Height*$k); $s=$q.Scale($b.X,$b.Y,$b.Width,$b.Height,$w,$h)
[IO.File]::WriteAllBytes("$art\logo.rgba",[byte[]]([BitConverter]::GetBytes([uint32]$w)+[BitConverter]::GetBytes([uint32]$h)+$s.Rgba())); [IO.File]::WriteAllBytes("$art\logo.png",$s.Png())
"$(if($made){'drew a stand-in icon'}else{'icon from '+(Split-Path $src -Leaf)}), logo $w x $h"
# Every size on light and dark, to look at before shipping.
$c=New-Object Drawing.Bitmap 760,330; $g=[Drawing.Graphics]::FromImage($c); $g.Clear([Drawing.Color]::FromArgb(243,243,243)); $g.FillRectangle([Drawing.Brushes]::Black,0,165,760,165)
foreach($y in 5,170){ $x=5; foreach($n in 16,20,24,32,48,64,128){ $m=[IO.MemoryStream]::new((At $n).Png()); $im=[Drawing.Image]::FromStream($m); $g.DrawImage($im,$x,$y,$n,$n); $x+=$n+16 } }
$sheet=Join-Path ([IO.Path]::GetTempPath()) 'bloodymirror-icon-sheet.png'; $c.Save($sheet); "look at $sheet"
