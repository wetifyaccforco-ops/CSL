# Telegram Desktop acceptance (test-only): brings the official Telegram Desktop
# client to an open message composer WITHOUT anyone's real account.
#
# Telegram runs its own test environment (test data centres, separate from
# production; https://core.telegram.org/api/auth#test-accounts). The client
# switches to it when "testmode" is typed in its Settings panel on the sign-in
# screen (Telegram/SourceFiles/settings/settings_codes.cpp). Test numbers are
# 99966XYYYY (X = data centre); their login code is X repeated five times, so
# no SMS and no personal data are involved. The composer used is Saved
# Messages (a chat with oneself) of that test account; the harness never
# presses Enter in it.
#
#   telegram_login.ps1 <Telegram.exe> <work dir> <evidence dir> <status file>
#
# Writes to <status file>:  READY <pid> <hwnd>   or   BLOCKED <reason>
# Evidence: telegram-<step>.png screenshots and telegram-uia-<step>.txt
# (UI Automation tree of the window at that step: control type, name, class,
# patterns), plus telegram-login.log.
param([string]$Exe, [string]$Work, [string]$Out, [string]$Status)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing, System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class TgW {
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, IntPtr e);
    [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint f, IntPtr e);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, System.Text.StringBuilder s, int n);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    public static IntPtr Biggest(uint pid) {
        IntPtr best = IntPtr.Zero; long area = 0;
        EnumWindows((h, l) => {
            uint p; GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) {
                RECT r; GetWindowRect(h, out r);
                long a = (long)(r.R - r.L) * (r.B - r.T);
                if (a > area) { area = a; best = h; }
            }
            return true;
        }, IntPtr.Zero);
        return best;
    }
}
"@

New-Item -ItemType Directory -Force $Out, $Work | Out-Null
$log = Join-Path $Out 'telegram-login.log'
function Log($m) { $l = "{0:HH:mm:ss.fff} {1}" -f (Get-Date), $m; $l | Out-File -Append -Encoding utf8 $log; Write-Host "  [telegram] $m" }
function Finish($line) { $line | Out-File -Encoding ascii $Status; Log $line; exit 0 }

# Any error left unhandled still leaves a status line for the harness.
trap { Finish ("BLOCKED sign-in script error: {0} (line {1})" -f $_.Exception.Message, $_.InvocationInfo.ScriptLineNumber) }

# The harness is started from a PowerShell 7 step, whose PSModulePath makes
# Windows PowerShell 5.1 fail to autoload its own modules; use 5.1's own path.
$env:PSModulePath = [Environment]::GetEnvironmentVariable('PSModulePath', 'Machine')
try {
    Import-Module (Join-Path $PSHOME 'Modules\Microsoft.PowerShell.Security\Microsoft.PowerShell.Security.psd1') -ErrorAction Stop
    $sig = Get-AuthenticodeSignature $Exe
    $sigText = "{0}: {1}" -f $sig.Status, $sig.SignerCertificate.Subject
} catch { $sigText = "not checked in this script ($($_.Exception.Message)); the CI install step checks it" }
Log ("Telegram.exe {0}, signature {1}" -f (Get-Item $Exe).VersionInfo.ProductVersion, $sigText)

$p = Start-Process -FilePath $Exe -ArgumentList @('-workdir', "`"$Work`"", '-noupdate') -PassThru
$script:hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 120 -and $script:hwnd -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 500; $script:hwnd = [TgW]::Biggest([uint32]$p.Id) }
if ($script:hwnd -eq [IntPtr]::Zero) { Finish 'BLOCKED Telegram Desktop showed no window within 60 s' }
Start-Sleep -Seconds 3
$script:hwnd = [TgW]::Biggest([uint32]$p.Id)

function Front { [TgW]::ShowWindow($script:hwnd, 9) | Out-Null; [TgW]::keybd_event(0x87, 0, 0, [IntPtr]::Zero); [TgW]::keybd_event(0x87, 0, 2, [IntPtr]::Zero); [TgW]::SetForegroundWindow($script:hwnd) | Out-Null; Start-Sleep -Milliseconds 300 }
function Shot($name) {
    $r = New-Object TgW+RECT; [TgW]::GetWindowRect($script:hwnd, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $h = $r.B - $r.T
    if ($w -le 0 -or $h -le 0) { return }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $Out "telegram-$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
}
$UIA = [System.Windows.Automation.AutomationElement]
function Root { $UIA::FromHandle($script:hwnd) }
function Describe($e) {
    $c = $e.Current
    $pats = ($e.GetSupportedPatterns() | ForEach-Object { $_.ProgrammaticName -replace 'PatternIdentifiers.Pattern', '' }) -join ','
    $b = $c.BoundingRectangle
    "{0} '{1}' class={2} id={3} focusable={4} focused={5} rect={6},{7},{8},{9} patterns=[{10}]" -f `
        ($c.ControlType.ProgrammaticName -replace 'ControlType.', ''), $c.Name, $c.ClassName, $c.AutomationId,
        $c.IsKeyboardFocusable, $c.HasKeyboardFocus, [int]$b.X, [int]$b.Y, [int]$b.Width, [int]$b.Height, $pats
}
function Dump($name) {
    $lines = New-Object System.Collections.Generic.List[string]
    $walker = [System.Windows.Automation.TreeWalker]::ControlViewWalker
    $script:dumpCount = 0
    function Walk($e, $depth) {
        if ($script:dumpCount -ge 600 -or $depth -gt 25) { return }
        $script:dumpCount++
        $lines.Add(('  ' * $depth) + (Describe $e))
        $ch = $walker.GetFirstChild($e)
        while ($ch -ne $null) { Walk $ch ($depth + 1); $ch = $walker.GetNextSibling($ch) }
    }
    try { Walk (Root) 0 } catch { $lines.Add("tree walk failed: $_") }
    try { $f = $UIA::FocusedElement; $lines.Add('FOCUSED: ' + (Describe $f)) } catch { $lines.Add("focused element: $_") }
    $lines | Out-File -Encoding utf8 (Join-Path $Out "telegram-uia-$name.txt")
}
function Step($name) { Start-Sleep -Milliseconds 1500; Shot $name; Dump $name; Log "step $name" }
function Find($pattern, $type) {
    $all = (Root).FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
    foreach ($e in $all) {
        $c = $e.Current
        if ($c.Name -match $pattern -and (-not $type -or $c.ControlType.ProgrammaticName -eq "ControlType.$type")) { return $e }
    }
    return $null
}
function ClickEl($e) {
    $b = $e.Current.BoundingRectangle
    $x = [int]($b.X + $b.Width / 2); $y = [int]($b.Y + $b.Height / 2)
    [TgW]::SetCursorPos($x, $y) | Out-Null; Start-Sleep -Milliseconds 100
    [TgW]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [TgW]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 400
}
function Keys($k) { Front; [System.Windows.Forms.SendKeys]::SendWait($k); Start-Sleep -Milliseconds 300 }
function Text { try { (Root).FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition) | ForEach-Object { $_.Current.Name } } catch { @() } }

Front
Step '1-start'
Keys '{ENTER}'                 # "Start Messaging" -> QR login
Step '2-qr'

# test environment: Settings on the sign-in screen, then type "testmode"
$settings = Find '^(Settings|SETTINGS)$' $null
if ($settings) { Log ('Settings: ' + (Describe $settings)); ClickEl $settings }
else {
    # the Settings button sits at the top right of the sign-in screen
    $r = New-Object TgW+RECT; [TgW]::GetWindowRect($script:hwnd, [ref]$r) | Out-Null
    Log 'Settings button not exposed by UI Automation; clicking its place at the top right'
    [TgW]::SetCursorPos($r.R - 70, $r.T + 75) | Out-Null; Start-Sleep -Milliseconds 100
    [TgW]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [TgW]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero)
}
Step '3-settings'
Keys 'testmode'
Start-Sleep -Milliseconds 600
Shot '4-testmode'
$switched = (Text) -match 'test environment'
Log ("test environment toast seen: {0}" -f [bool]$switched)
Keys '{ESC}'
Step '5-back'

function Val($e) { try { $e.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.Value } catch { '?' } }
function Invoke-El($e) {
    try { $e.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke() } catch { ClickEl $e }
    Start-Sleep -Milliseconds 500
}
# waits up to $sec seconds for the window text to match (or, with -Not, to stop matching)
function WaitText($pattern, $sec, [switch]$Not) {
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $sec) {
        $hit = ((Text) -join ' | ') -match $pattern
        if ($hit -xor $Not) { return $true }
        Start-Sleep -Milliseconds 400
    }
    return $false
}

# whichever sign-in screen is showing (Start Messaging, QR code) -> phone number
# screen; leaving Settings may return to the start screen
function Clip($t) { $t = ($t -replace '\s+', ' '); $t.Substring(0, [Math]::Min(400, $t.Length)) }
function ToPhone {
for ($hop = 0; $hop -lt 5 -and -not (WaitText 'Your Phone Number' 1); $hop++) {
        $link = Find '^Log in using phone number$' $null
        $start = Find '^Start Messaging$' 'Button'
        $back = Find '^Go back$' $null
        if ((((Text) -join ' | ') -match 'activation code|invalid code|password') -and $back) { Log 'code screen: Go back'; Invoke-El $back }
        elseif ($link) { Log 'QR screen: Log in using phone number'; Invoke-El $link }
        elseif ($start) { Log 'start screen: Start Messaging'; Invoke-El $start }
        else { Log 'no sign-in link found; pressing Enter'; Keys '{ENTER}' }
        WaitText 'Your Phone Number|Log in using phone number' 4 | Out-Null
    }
}
ToPhone
if (-not (WaitText 'Your Phone Number' 6)) {
    Step '6-phone'
    Finish ("BLOCKED the phone number screen was not reached (window names: {0})" -f (Clip ((Text) -join ' | ')))
}
Step '6-phone'

$tries = 0
$ready = $false
$why = ''
while (-not $ready -and $tries -lt 3) {
    $tries++
    if ($tries -gt 1) { ToPhone }
    # data centres 1, 3, 2 in turn (test DCs are 1-3; DC 2 code 22222 was refused in runs
    # 47218358507 and 47219398059 with the number entered as +999 6623306)
    $dc = @(1, 3, 2)[$tries - 1]
    $num = '{0:D4}' -f (Get-Random -Minimum 1000 -Maximum 9999)
    $full = "99966$dc$num"
    $code = Find '^Country code$' 'Edit'
    $phone = Find '^Phone number$' 'Edit'
    Log ("try {0}: number +{1}; fields: country code {2}, phone {3}" -f $tries, $full, [bool]$code, [bool]$phone)
    if (-not $code -or -not $phone) { $why = 'the phone number fields were not found'; break }
    # country code 999 typed alone, the rest in the phone field (run 47218358507: the
    # whole number typed into the country code field left the code empty, and the code
    # 22222 was then refused)
    $got = ''
    if ($true) {
        Invoke-El $code; try { $code.SetFocus() } catch { }
        Keys '^a{BACKSPACE}{BACKSPACE}{BACKSPACE}{BACKSPACE}{BACKSPACE}'
        Keys '999'
        # (no Backspace here: on an empty phone field it steps back into the country code)
        Invoke-El $phone; try { $phone.SetFocus() } catch { }
        if ((Val $phone) -match '[0-9]') { Keys '^a{DELETE}' }
        Keys "66$dc$num"
        $got = ((Val $code) + (Val $phone)) -replace '[^0-9]', ''
        Log ("fields: country code '{0}', phone '{1}'" -f (Val $code), (Val $phone))
    }
    Step "7-number-$tries"
    if ($got -ne $full) { $why = "the number could not be entered (fields read '$got')"; break }
    $next = Find '^Next$' $null
    if ($next) { Invoke-El $next } else { Keys '{ENTER}' }
    if (-not (WaitText 'Your Phone Number' 12 -Not)) {
        Step "8-code-$tries"
        $names = ((Text) -join ' | ')
        if ($names -match 'FLOOD|too many|Too many') { Finish "BLOCKED Telegram's test environment refused the sign-in (rate limit): $(Clip $names)" }
        $why = "Telegram stayed on the phone number screen after Next (window names: $(Clip $names))"
        continue
    }
    Step "8-code-$tries"
    $names = ((Text) -join ' | ')
    if ($names -match 'FLOOD|too many|Too many') { Finish "BLOCKED Telegram's test environment refused the sign-in (rate limit): $(Clip $names)" }
    # the login code of a test number is its data centre digit five times; typed
    # one digit at a time into the code boxes (the field submits on the fifth)
    for ($attempt = 1; $attempt -le 2; $attempt++) {
        $box = Find '^Code$' 'Edit'
        if ($box) { Invoke-El $box; try { $box.SetFocus() } catch { } }
        for ($d = 0; $d -lt 4; $d++) { Keys "$dc"; Start-Sleep -Milliseconds 250 }
        if ($box) { Log ("code field before the last digit: '{0}'" -f (Val $box)) }
        Keys "$dc"
        Start-Sleep -Seconds 5
        $names = ((Text) -join ' | ')
        if ($names -notmatch 'invalid code') { break }
        Log "Telegram reported an invalid code (attempt $attempt): $(Clip $names)"
        Step "9-invalid-code-$tries-$attempt"
    }
    Step "9-after-code-$tries"
    $names = ((Text) -join ' | ')
    if ($names -match 'invalid code') { $why = "Telegram rejected the test login code $("$dc" * 5) for +$full"; $back = Find '^Go back$' $null; if ($back) { Invoke-El $back } else { Keys '{ESC}' }; WaitText 'Your Phone Number' 8 | Out-Null; continue }
    if ($names -match 'password|Password|cloud password') {
        Log 'this test number has a cloud password set by someone else; trying another number'
        $why = 'every test number tried had a cloud password'
        $back = Find '^Go back$' $null
        for ($b = 0; $b -lt 2; $b++) { if ($back) { Invoke-El $back } else { Keys '{ESC}' }; Start-Sleep -Seconds 2; $back = Find '^Go back$' $null }
        WaitText 'Your Phone Number' 8 | Out-Null
        continue
    }
    if ($names -match 'first name|First name|Your info|Sign up|sign up') {
        Log 'new test account: entering a name'
        Keys 'CSL'; Keys '{TAB}'; Keys 'Acceptance'; Keys '{ENTER}'
        Start-Sleep -Seconds 4
        Step "10-signup-$tries"
        $names = ((Text) -join ' | ')
        if ($names -match 'Terms of Service|Accept|AGREE|Agree') {
            $acc = Find '^(Accept|AGREE|Agree|ACCEPT)$' $null
            if ($acc) { Invoke-El $acc } else { Keys '{ENTER}' }
            Start-Sleep -Seconds 4
        }
    }
    # signed in once the sign-in screens are gone
    if (WaitText 'Your Phone Number|Enter code|activation code|invalid code|Check your Telegram|Your Info|Cloud password' 15 -Not) { $ready = $true }
    else { $why = "the sign-in screens did not close (window names: $(Clip ((Text) -join ' | ')))" }
}
if (-not $ready) { Step '11-not-signed-in'; Finish "BLOCKED not signed in to the test account after $tries tries: $why" }
Start-Sleep -Seconds 4
Step '11-signed-in'
# Saved Messages (Ctrl+0); the composer takes the keyboard focus
Front
Keys '^0'
Start-Sleep -Seconds 3
Front
Step '12-saved-messages'
$f = $null
try { $f = $UIA::FocusedElement } catch { }
$desc = if ($f) { Describe $f } else { '(none)' }
Log "focused element in Saved Messages: $desc"
$names = (Text) -join ' | '
if ($names -notmatch 'Saved Messages|Write a message|Message') {
    Finish ("BLOCKED the Saved Messages composer was not reached (window names: {0})" -f (Clip $names))
}
Finish ("READY {0} {1}" -f $p.Id, $script:hwnd.ToInt64())
