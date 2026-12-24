# Copies every resource in a compiled .res file into a program.
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Res)
$ErrorActionPreference = 'Stop'
Add-Type @'
using System; using System.ComponentModel; using System.IO; using System.Runtime.InteropServices;
public static class Resources {
  [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr BeginUpdateResource(string f, bool wipe);
  [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool UpdateResource(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] d, int n);
  [DllImport("kernel32", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool EndUpdateResource(IntPtr h, bool discard);
  public static int Add(string exe, string res) {
    var b = File.ReadAllBytes(res); int at = 0, n = 0; var h = BeginUpdateResource(exe, false);
    if (h == IntPtr.Zero) throw new Win32Exception();
    while (at + 32 <= b.Length) {
      int size = BitConverter.ToInt32(b, at), head = BitConverter.ToInt32(b, at + 4);
      if (size > 0) {
        if (BitConverter.ToUInt16(b, at + 8) != 0xFFFF || BitConverter.ToUInt16(b, at + 12) != 0xFFFF) throw new Exception("only numbered resources are supported");
        var d = new byte[size]; Array.Copy(b, at + head, d, 0, size);
        if (!UpdateResource(h, (IntPtr)BitConverter.ToUInt16(b, at + 10), (IntPtr)BitConverter.ToUInt16(b, at + 14), BitConverter.ToUInt16(b, at + 22), d, size)) throw new Win32Exception();
        n++;
      }
      at = (at + head + size + 3) & ~3;
    }
    if (!EndUpdateResource(h, false)) throw new Win32Exception();
    return n;
  }
}
'@
"added $([Resources]::Add($Exe, $Res)) resources"
