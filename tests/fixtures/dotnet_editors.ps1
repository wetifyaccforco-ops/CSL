<#
  CSL desktop compatibility fixture: Windows Forms and WPF editors (test
  harness only; tests/test_browser.c desktop). Real .NET Framework controls in
  their own process (Windows PowerShell, STA); the fixture never uses an
  automation interface itself.

    powershell -NoProfile -ExecutionPolicy Bypass -STA -File dotnet_editors.ps1 <winforms|wpf> <kind> <tag> _<text, percent-encoded UTF-8> <sel start> <sel end>

  The text argument starts with "_" (so that an empty text survives the
  command line). The window title reports the editor's state exactly as
  tests/fixtures/editors.html does:
    CSLFX|<tag>|<kind>|rdy=1|f=<editor focused>|sub=<submits>|in=<changes>|
    fmt=-|s=<sel start>,<sel end>|v2=<second editor>|v=<text>
  Offsets are UTF-16 units of the plain text (-1,-1 when the control does
  not expose its selection: WPF's PasswordBox) with each line break counted as
  one unit (CR LF is folded); breaks are reported as U+23CE, spaces and NBSP
  as U+2423.

  Kinds: line (single-line TextBox, Enter submits), multi (multi-line
  TextBox), rich (RichTextBox), password (PasswordBox / TextBox with a
  password char: must be refused), readonly (must be refused), two (focus
  moves during a suggestion), button (no text field).
  Hooks: F8 focus the second editor, F9 the application prepends "Z" keeping
  the selection, F10 the editor is destroyed and rebuilt with the same text.
#>
param([string]$Ui = "winforms", [string]$Kind = "line", [string]$Tag = "0", [string]$Text = "_", [int]$S = -1, [int]$E = -1)
$ErrorActionPreference = "Stop"
$init = [Uri]::UnescapeDataString($Text.Substring(1))
$script:submits = 0; $script:changes = 0; $script:armed = $true; $script:last = ""
$script:ed = $null; $script:ed2 = $null

function Esc([string]$t) {
    return $t.Replace("`r`n", "`n").Replace("`r", "`n").Replace("`n", [string][char]0x23CE).Replace(" ", [string][char]0x2423).Replace([string][char]0x00A0, [string][char]0x2423)
}
# raw offset (CR LF = 2) <-> plain offset (one unit per break)
function ToPlain([string]$raw, [int]$i) {
    if ($i -lt 0) { return $i }
    $n = 0
    for ($k = 0; $k -lt $i -and $k -lt $raw.Length; $k++) { if ($raw[$k] -eq "`r" -and $k + 1 -lt $raw.Length -and $raw[$k + 1] -eq "`n") { $n++ } }
    return $i - $n
}
function ToRaw([string]$raw, [int]$p) {
    $k = 0; $q = 0
    while ($q -lt $p -and $k -lt $raw.Length) {
        if ($raw[$k] -eq "`r" -and $k + 1 -lt $raw.Length -and $raw[$k + 1] -eq "`n") { $k += 2 } else { $k++ }
        $q++
    }
    return $k
}

if ($Ui -eq "winforms") {
    Add-Type -AssemblyName System.Windows.Forms
    Add-Type -AssemblyName System.Drawing
    [System.Windows.Forms.Application]::EnableVisualStyles()
    $form = New-Object System.Windows.Forms.Form
    $form.Text = "CSLFX|loading"
    $form.StartPosition = "Manual"
    $form.Location = New-Object System.Drawing.Point(40, 120)
    $form.Size = New-Object System.Drawing.Size(900, 420)
    $form.Font = New-Object System.Drawing.Font("Segoe UI", 14)
    $form.KeyPreview = $true

    function Build([string]$t) {
        switch ($Kind) {
            "rich"     { $c = New-Object System.Windows.Forms.RichTextBox; $c.Multiline = $true }
            "multi"    { $c = New-Object System.Windows.Forms.TextBox; $c.Multiline = $true; $c.AcceptsReturn = $true }
            "readonly" { $c = New-Object System.Windows.Forms.TextBox; $c.Multiline = $true; $c.ReadOnly = $true }
            "password" { $c = New-Object System.Windows.Forms.TextBox; $c.UseSystemPasswordChar = $true }
            "button"   { $c = New-Object System.Windows.Forms.Button; $c.Text = "sghl lk (a button)" }
            default    { $c = New-Object System.Windows.Forms.TextBox }
        }
        if ($Kind -ne "button") { $c.Text = $t.Replace("`n", "`r`n"); if ($Kind -eq "rich") { $c.Text = $t } }
        $c.AccessibleName = "Message"
        $c.Location = New-Object System.Drawing.Point(12, 12)
        $c.Size = New-Object System.Drawing.Size(860, $(if ($Kind -in "line", "password", "two") { 36 } else { 200 }))
        if ($Kind -ne "button") { $c.Add_TextChanged({ $script:changes++; Report }) }
        $c.Add_KeyDown({ param($s2, $ev)
            if ($ev.KeyCode -eq "Return" -and $Kind -in "line", "two") { $script:submits++; $ev.SuppressKeyPress = $true; Report } })
        $form.Controls.Add($c)
        $script:ed = $c
    }
    function GetText { if ($Kind -eq "button") { return $script:ed.Text }; return $script:ed.Text.Replace("`r`n", "`n") }
    function GetSel {
        if ($Kind -eq "button") { return @(0, 0) }
        $raw = $script:ed.Text
        if ($Kind -eq "rich") { return @($script:ed.SelectionStart, ($script:ed.SelectionStart + $script:ed.SelectionLength)) }
        return @((ToPlain $raw $script:ed.SelectionStart), (ToPlain $raw ($script:ed.SelectionStart + $script:ed.SelectionLength)))
    }
    function SetSel([int]$a, [int]$b) {
        if ($Kind -eq "button") { return }
        $raw = $script:ed.Text
        if ($Kind -ne "rich") { $a = ToRaw $raw $a; $b = ToRaw $raw $b }
        $script:ed.Select($a, $b - $a)
    }
    function IsFocused {
        if ([System.Windows.Forms.Form]::ActiveForm -ne $form) { return $false }
        return ($script:ed.Focused -or ($script:ed2 -and $script:ed2.Focused))
    }
    function Report {
        if (-not $script:ed) { return }
        $sel = GetSel
        $v2 = ""; if ($script:ed2) { $v2 = Esc $script:ed2.Text }
        $t = "CSLFX|$Tag|$Kind|rdy=1|f=$([int](IsFocused))|sub=$script:submits|in=$script:changes|fmt=-|s=$($sel[0]),$($sel[1])|v2=$v2|v=$(Esc (GetText))"
        if ($t -ne $script:last) { $script:last = $t; $form.Text = $t }
    }
    function Apply {
        if (-not $script:armed) { return }
        $form.Activate(); $script:ed.Focus() | Out-Null
        if ($S -ge 0) { SetSel $S $E }
        Report
    }
    Build $init
    if ($Kind -eq "two") {
        $c2 = New-Object System.Windows.Forms.TextBox
        $c2.AccessibleName = "Second editor"
        $c2.Location = New-Object System.Drawing.Point(12, 60); $c2.Size = New-Object System.Drawing.Size(860, 36)
        $c2.Add_TextChanged({ $script:changes++; Report })
        $form.Controls.Add($c2); $script:ed2 = $c2
    }
    $form.Add_KeyDown({ param($s2, $ev)
        switch ($ev.KeyCode) {
            "F8" { if ($script:ed2) { $script:ed2.Focus() | Out-Null }; $ev.SuppressKeyPress = $true; $ev.Handled = $true; Report; return }
            "F9" { $sel = GetSel; $script:ed.Text = "Z" + $script:ed.Text; SetSel ($sel[0] + 1) ($sel[1] + 1); $ev.SuppressKeyPress = $true; $ev.Handled = $true; Report; return }
            "F10" { $t = GetText; $old = $script:ed; $form.Controls.Remove($old); $old.Dispose(); Build $t; $script:ed.Focus() | Out-Null
                    $n = (GetText).Length; SetSel $n $n; $ev.SuppressKeyPress = $true; $ev.Handled = $true; Report; return }
        }
        $script:armed = $false
    })
    $form.Add_MouseDown({ $script:armed = $false })
    $form.Add_Activated({ if ($script:armed) { $t = New-Object System.Windows.Forms.Timer; $t.Interval = 30; $t.Add_Tick({ param($tt) $tt.Stop(); Apply }); $t.Start() }; Report })
    $form.Add_Deactivate({ Report })
    $form.Add_Shown({ Apply })
    $timer = New-Object System.Windows.Forms.Timer
    $timer.Interval = 50
    $timer.Add_Tick({ Report })
    $timer.Start()
    [System.Windows.Forms.Application]::Run($form)
    exit 0
}

# ---- WPF ----
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase
$win = New-Object System.Windows.Window
$win.Title = "CSLFX|loading"
$win.Left = 40; $win.Top = 120; $win.Width = 900; $win.Height = 420
$win.WindowStartupLocation = "Manual"
$win.FontFamily = New-Object System.Windows.Media.FontFamily("Segoe UI")
$win.FontSize = 18
$panel = New-Object System.Windows.Controls.StackPanel
$panel.Margin = New-Object System.Windows.Thickness(12)
$win.Content = $panel

function RtbText($r) {
    $doc = $r.Document
    $t = (New-Object System.Windows.Documents.TextRange($doc.ContentStart, $doc.ContentEnd)).Text
    if ($t.EndsWith("`r`n")) { $t = $t.Substring(0, $t.Length - 2) }
    return $t.Replace("`r`n", "`n")
}
function RtbOffset($r, $p) {
    $t = (New-Object System.Windows.Documents.TextRange($r.Document.ContentStart, $p)).Text
    return $t.Replace("`r`n", "`n").Length
}
function RtbPointer($r, [int]$n) {
    $p = $r.Document.ContentStart.GetInsertionPosition([System.Windows.Documents.LogicalDirection]::Forward)
    while ($p -and (RtbOffset $r $p) -lt $n) {
        $q = $p.GetNextInsertionPosition([System.Windows.Documents.LogicalDirection]::Forward)
        if (-not $q) { break }
        $p = $q
    }
    return $p
}
function Build([string]$t) {
    switch ($Kind) {
        "rich"     { $c = New-Object System.Windows.Controls.RichTextBox; $c.Height = 200
                     $c.Document.Blocks.Clear()
                     foreach ($line in $t.Split("`n")) { $para = New-Object System.Windows.Documents.Paragraph; $para.Margin = New-Object System.Windows.Thickness(0)
                         if ($line.Length) { $para.Inlines.Add((New-Object System.Windows.Documents.Run($line))) }; $c.Document.Blocks.Add($para) } }
        "multi"    { $c = New-Object System.Windows.Controls.TextBox; $c.AcceptsReturn = $true; $c.TextWrapping = "Wrap"; $c.Height = 200; $c.Text = $t.Replace("`n", "`r`n") }
        "readonly" { $c = New-Object System.Windows.Controls.TextBox; $c.AcceptsReturn = $true; $c.IsReadOnly = $true; $c.Height = 200; $c.Text = $t }
        "password" { $c = New-Object System.Windows.Controls.PasswordBox; $c.Password = $t }
        "button"   { $c = New-Object System.Windows.Controls.Button; $c.Content = "sghl lk (a button)" }
        default    { $c = New-Object System.Windows.Controls.TextBox; $c.Text = $t }
    }
    [System.Windows.Automation.AutomationProperties]::SetName($c, "Message")
    if ($Kind -in "rich", "multi", "readonly", "line", "two") { $c.Add_TextChanged({ $script:changes++; Report }) }
    if ($Kind -eq "password") { $c.Add_PasswordChanged({ $script:changes++; Report }) }
    if ($Kind -in "line", "two") { $c.Add_KeyDown({ param($s2, $ev) if ($ev.Key -eq "Return") { $script:submits++; $ev.Handled = $true; Report } }) }
    $panel.Children.Insert(0, $c)
    $script:ed = $c
}
function GetText {
    switch ($Kind) {
        "rich" { return RtbText $script:ed }
        "password" { return $script:ed.Password }
        "button" { return [string]$script:ed.Content }
        default { return $script:ed.Text.Replace("`r`n", "`n") }
    }
}
function GetSel {
    switch ($Kind) {
        "rich" { return @((RtbOffset $script:ed $script:ed.Selection.Start), (RtbOffset $script:ed $script:ed.Selection.End)) }
        "password" { return @(-1, -1) }   # a PasswordBox does not expose its selection: reported as unknown
        "button" { return @(0, 0) }
        default { $raw = $script:ed.Text; return @((ToPlain $raw $script:ed.SelectionStart), (ToPlain $raw ($script:ed.SelectionStart + $script:ed.SelectionLength))) }
    }
}
function SetSel([int]$a, [int]$b) {
    switch ($Kind) {
        "rich" { $script:ed.Selection.Select((RtbPointer $script:ed $a), (RtbPointer $script:ed $b)) }
        { $_ -in "password", "button" } { }
        default { $raw = $script:ed.Text; $ra = ToRaw $raw $a; $rb = ToRaw $raw $b; $script:ed.Select($ra, $rb - $ra) }
    }
}
function IsFocused {
    if (-not $win.IsActive) { return $false }
    $f = [System.Windows.Input.Keyboard]::FocusedElement
    return ($f -eq $script:ed -or ($script:ed2 -and $f -eq $script:ed2))
}
function Report {
    if (-not $script:ed) { return }
    $sel = GetSel
    $v2 = ""; if ($script:ed2) { $v2 = Esc $script:ed2.Text }
    $t = "CSLFX|$Tag|$Kind|rdy=1|f=$([int](IsFocused))|sub=$script:submits|in=$script:changes|fmt=-|s=$($sel[0]),$($sel[1])|v2=$v2|v=$(Esc (GetText))"
    if ($t -ne $script:last) { $script:last = $t; $win.Title = $t }
}
function Apply {
    if (-not $script:armed) { return }
    $win.Activate() | Out-Null
    [System.Windows.Input.Keyboard]::Focus($script:ed) | Out-Null
    if ($S -ge 0) { SetSel $S $E }
    Report
}
Build $init
if ($Kind -eq "two") {
    $c2 = New-Object System.Windows.Controls.TextBox
    [System.Windows.Automation.AutomationProperties]::SetName($c2, "Second editor")
    $c2.Margin = New-Object System.Windows.Thickness(0, 12, 0, 0)
    $c2.Add_TextChanged({ $script:changes++; Report })
    $panel.Children.Add($c2) | Out-Null; $script:ed2 = $c2
}
$win.Add_PreviewKeyDown({ param($s2, $ev)
    $k = $ev.Key; if ($k -eq "System") { $k = $ev.SystemKey }
    switch ($k) {
        "F8" { if ($script:ed2) { [System.Windows.Input.Keyboard]::Focus($script:ed2) | Out-Null }; $ev.Handled = $true; Report; return }
        "F9" { $sel = GetSel
               if ($Kind -eq "rich") { $script:ed.Document.ContentStart.GetInsertionPosition([System.Windows.Documents.LogicalDirection]::Forward).InsertTextInRun("Z") }
               elseif ($Kind -notin "password", "button") { $script:ed.Text = "Z" + $script:ed.Text }
               SetSel ($sel[0] + 1) ($sel[1] + 1); $ev.Handled = $true; Report; return }
        "F10" { $t = GetText; $old = $script:ed; $panel.Children.Remove($old); Build $t
                [System.Windows.Input.Keyboard]::Focus($script:ed) | Out-Null; $n = (GetText).Length; SetSel $n $n; $ev.Handled = $true; Report; return }
    }
    $script:armed = $false
})
$win.Add_PreviewMouseDown({ $script:armed = $false })
$win.Add_Activated({
    if ($script:armed) { $win.Dispatcher.BeginInvoke([Action]{ Start-Sleep -Milliseconds 30; Apply }, [System.Windows.Threading.DispatcherPriority]::Input) | Out-Null }
    Report })
$win.Add_Deactivated({ Report })
$win.Add_ContentRendered({ Apply })
$timer = New-Object System.Windows.Threading.DispatcherTimer
$timer.Interval = [TimeSpan]::FromMilliseconds(50)
$timer.Add_Tick({ Report })
$timer.Start()
$app = New-Object System.Windows.Application
$app.ShutdownMode = "OnMainWindowClose"
$app.Run($win) | Out-Null
exit 0
