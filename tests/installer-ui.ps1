param([Parameter(Mandatory)][string]$Msi)
$ErrorActionPreference = 'Stop'
$msiPath = (Get-Item -LiteralPath $Msi).FullName
$installed = Join-Path $env:LOCALAPPDATA 'Programs\DeskAnchor\DeskAnchor.exe'
if ((Test-Path $installed) -or (Get-Process DeskAnchor -ErrorAction SilentlyContinue)) {
    throw 'The installer UI test requires a clean test account.'
}
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class SetupWindow {
    delegate bool Visit(IntPtr window, IntPtr data);
    [DllImport("user32")] static extern bool EnumWindows(Visit callback, IntPtr data);
    [DllImport("user32")] static extern bool EnumChildWindows(IntPtr root, Visit callback, IntPtr data);
    [DllImport("user32")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32")] static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern IntPtr GetProp(IntPtr window,string name);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window, StringBuilder name, int limit);
    [DllImport("user32", CharSet=CharSet.Unicode)] static extern IntPtr SendMessageTimeout(IntPtr window, uint msg, IntPtr wp, StringBuilder lp, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32")] public static extern bool PostMessage(IntPtr window, uint message, IntPtr wp, IntPtr lp);
    [DllImport("user32")] public static extern IntPtr SendMessage(IntPtr window, uint message, IntPtr wp, IntPtr lp);
    public static IntPtr ApplicationWindow(uint pid) {
        IntPtr found=IntPtr.Zero;
        EnumWindows((h,unused) => {
            uint owner;GetWindowThreadProcessId(h,out owner);
            if(owner!=pid || !IsWindowVisible(h) || GetProp(h,"DeskAnchor.Control.3")==IntPtr.Zero)return true;
            found=h;return false;
        },IntPtr.Zero);
        return found;
    }
    public static IntPtr Button(uint pid, string prefix) {
        IntPtr found=IntPtr.Zero;
        EnumWindows((parent, unused) => {
            uint owner; GetWindowThreadProcessId(parent,out owner);
            if(owner!=pid || !IsWindowVisible(parent))return true;
            EnumChildWindows(parent,(child, param) => {
                if(!IsWindowVisible(child) || !IsWindowEnabled(child))return true;
                var name=new StringBuilder(100);GetClassName(child,name,name.Capacity);
                if(name.ToString()!="Button")return true;
                var text=new StringBuilder(256);IntPtr result;
                SendMessageTimeout(child,13,(IntPtr)text.Capacity,text,2,500,out result);
                if(!text.ToString().Replace("&","").StartsWith(prefix,StringComparison.Ordinal))return true;
                found=child;return false;
            },IntPtr.Zero);
            return found==IntPtr.Zero;
        },IntPtr.Zero);
        return found;
    }
}
'@
function Start-Wizard([string]$phase) {
    $log=Join-Path $env:TEMP "deskanchor-wizard-$phase.log"
    Start-Process msiexec.exe -ArgumentList ('/i "{0}" /norestart /l*v "{1}"' -f $msiPath,$log) -PassThru
}
function Find-Button($process,[string]$label) {
    $until=[DateTime]::UtcNow.AddSeconds(45)
    do {
        if ($process.HasExited) { throw "Wizard exited before '$label' (code $($process.ExitCode))." }
        $button=[SetupWindow]::Button($process.Id,$label)
        if ($button -ne [IntPtr]::Zero) { return $button }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $until)
    throw "Wizard did not show '$label'."
}
function Click-Button($process,[string]$label) {
    $button=Find-Button $process $label
    if (![SetupWindow]::PostMessage($button,0x00F5,[IntPtr]::Zero,[IntPtr]::Zero)) { throw "Cannot click '$label'." }
}
function Finish-Wizard($process) {
    Click-Button $process '完成('
    if (!$process.WaitForExit(30000) -or $process.ExitCode -ne 0) { throw 'Wizard did not finish successfully.' }
}
$wizard=Start-Wizard 'install'
Click-Button $wizard '下一步('
Click-Button $wizard '安装('
$launch=Find-Button $wizard '启动 DeskAnchor'
if ([SetupWindow]::SendMessage($launch,0x00F0,[IntPtr]::Zero,[IntPtr]::Zero).ToInt32() -ne 1) {
    throw 'Launch option should be checked on the completion page.'
}
Finish-Wizard $wizard
$until=[DateTime]::UtcNow.AddSeconds(60)
$window=[IntPtr]::Zero
do {
    $app=Get-Process DeskAnchor -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installed } | Select-Object -First 1
    if ($app) { $window=[SetupWindow]::ApplicationWindow($app.Id) }
    if ($window -ne [IntPtr]::Zero) { break }
    Start-Sleep -Milliseconds 200
} while ([DateTime]::UtcNow -lt $until)
if ($window -eq [IntPtr]::Zero) { throw 'Finish did not open the installed DeskAnchor control window.' }
if (![SetupWindow]::PostMessage($window,0x0111,[IntPtr]216,[IntPtr]::Zero)) { throw 'Could not close the test application.' }
if (!$app.WaitForExit(10000)) { throw 'Test instance did not exit.' }
$wizard=Start-Wizard 'maintenance'
Click-Button $wizard '下一步('
[void](Find-Button $wizard '删除(')
Click-Button $wizard '修复('
# Wait for the confirmation page before selecting Repair again.
[void](Find-Button $wizard '上一步(')
$until=[DateTime]::UtcNow.AddSeconds(10)
while ([SetupWindow]::Button($wizard.Id,'删除(') -ne [IntPtr]::Zero) {
    if ([DateTime]::UtcNow -gt $until) { throw 'Repair confirmation was not shown.' }
    Start-Sleep -Milliseconds 100
}
Click-Button $wizard '修复('
Finish-Wizard $wizard
Write-Host 'PASS interactive install, completion, launch and repeated-open repair.'
