<#
.SYNOPSIS
  An ordinary application window (title bar, taskbar button) at a given place, for the Phase 5 window-move test.
.DESCRIPTION
  Unlike Show-AnimatedWindow.ps1 (a borderless, always-on-top window with no taskbar button, which Windows gives a
  hidden owner), this is a top-level window as a user's application has one, so the host's window mover treats it as
  one. With -Maximized it is maximised on the display that holds the rectangle. Runs until closed or killed.
#>
param(
    [int]$X,
    [int]$Y,
    [int]$Width,
    [int]$Height,
    [string]$Title,
    [switch]$Maximized
)

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
# Coordinates are pixels, as the harness reads them
Add-Type -Namespace Tessera -Name Dpi -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();'
[void][Tessera.Dpi]::SetProcessDPIAware()

$form = New-Object System.Windows.Forms.Form
$form.Text = $Title
$form.StartPosition = 'Manual'
$form.Location = New-Object System.Drawing.Point($X, $Y)
$form.Size = New-Object System.Drawing.Size($Width, $Height)
$form.BackColor = [System.Drawing.Color]::FromArgb(32, 48, 64)
$label = New-Object System.Windows.Forms.Label
$label.Text = $Title
$label.ForeColor = [System.Drawing.Color]::White
$label.Font = New-Object System.Drawing.Font('Segoe UI', 28, [System.Drawing.FontStyle]::Bold)
$label.AutoSize = $true
$label.Location = New-Object System.Drawing.Point(30, 30)
$form.Controls.Add($label)
if ($Maximized) {
    # Maximised on the display the restored rectangle is on
    $form.Add_Shown({ $form.WindowState = 'Maximized' })
}
[void]$form.ShowDialog()
