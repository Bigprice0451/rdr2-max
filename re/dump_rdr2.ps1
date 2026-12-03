# Read-only snapshot of RDR2.exe's loaded image (code is encrypted on disk and
# decrypted in memory). Opens the game with PROCESS_VM_READ only, does not
# suspend threads, does not write to the game. Output: rdr2_image.bin next to
# this script (base-relative, unreadable pages zero-filled).
$ErrorActionPreference = 'Stop'
Add-Type @"
using System; using System.Runtime.InteropServices;
public static class Rpm {
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(int a, bool i, int pid);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern bool ReadProcessMemory(IntPtr h, IntPtr addr, byte[] buf, IntPtr size, out IntPtr read);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
}
"@
[System.Threading.Thread]::CurrentThread.Priority = 'Lowest'
$p = Get-Process RDR2 -ErrorAction Stop | Select-Object -First 1
$base = $p.MainModule.BaseAddress
$size = $p.MainModule.ModuleMemorySize
$h = [Rpm]::OpenProcess(0x0410, $false, $p.Id)   # QUERY_INFORMATION | VM_READ
if ($h -eq [IntPtr]::Zero) { throw "OpenProcess failed" }
$out = Join-Path $PSScriptRoot 'rdr2_image.bin'
$fs = [System.IO.File]::Create($out)
$page = 4096; $buf = New-Object byte[] $page; $zero = New-Object byte[] $page; $bad = 0
for ($off = 0; $off -lt $size; $off += $page) {
  $r = [IntPtr]::Zero
  if ([Rpm]::ReadProcessMemory($h, [IntPtr]($base.ToInt64() + $off), $buf, [IntPtr]$page, [ref]$r)) { $fs.Write($buf, 0, $page) }
  else { $fs.Write($zero, 0, $page); $bad++ }
}
$fs.Close(); [Rpm]::CloseHandle($h) | Out-Null
"base=0x{0:X} size=0x{1:X} unreadable_pages={2} out={3}" -f $base.ToInt64(), $size, $bad, $out
