# Register the extracted copy for this user. Windows owns the choice of defaults.
[CmdletBinding()]
param([switch]$Unregister)

$ErrorActionPreference = 'Stop'
$exe = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\tormpv.exe'))
$command = '"{0}" -- "%1"' -f $exe
$icon = '"{0}",0' -f $exe
$user = [Microsoft.Win32.Registry]::CurrentUser
$classes = 'Software\Classes'
$capabilities = 'Software\tormpv\Capabilities'
$registered = 'Software\RegisteredApplications'
$openWith = "$classes\.torrent\OpenWithProgids"
$app = "$classes\Applications\tormpv.exe"
$file = "$classes\tormpv.Torrent"
$magnet = "$classes\tormpv.Magnet"

function Set-Value($path, $name, $value, $kind = 'String') {
    $key = $user.CreateSubKey($path)
    try { $key.SetValue($name, $value, [Microsoft.Win32.RegistryValueKind]$kind) }
    finally { $key.Dispose() }
}

function Remove-Value($path, $name) {
    $key = $user.OpenSubKey($path, $true)
    if ($key) {
        try { $key.DeleteValue($name, $false) }
        finally { $key.Dispose() }
    }
}

# Registration updates the same per-user ProgIDs in place, even after a move.
# Only the currently registered copy may remove them.
if ($Unregister) {
    $owner = [Microsoft.Win32.Registry]::GetValue("HKEY_CURRENT_USER\$capabilities", 'Executable', '')
    if (!$owner) { return }
    if ($owner -ne $exe) {
        Write-Host 'Another copy of tormpv is registered. Nothing was removed.'
        return
    }
    Remove-Value $registered 'tormpv'
    Remove-Value $openWith 'tormpv.Torrent'
    foreach ($key in @($app, $file, $magnet, $capabilities)) {
        $user.DeleteSubKeyTree($key, $false)
    }
    Write-Host 'Removed tormpv registration for this user.'
} else {
    if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Missing $exe" }
    Set-Value $capabilities 'Executable' $exe
    Set-Value $capabilities 'ApplicationName' 'tormpv'
    Set-Value $capabilities 'ApplicationDescription' 'Stream videos from torrents and magnet links.'
    Set-Value $capabilities 'ApplicationIcon' $icon
    Set-Value "$capabilities\FileAssociations" '.torrent' 'tormpv.Torrent'
    Set-Value "$capabilities\URLAssociations" 'magnet' 'tormpv.Magnet'
    Set-Value $file '' 'BitTorrent file'
    Set-Value $magnet '' 'URL:Magnet link'
    Set-Value $magnet 'URL Protocol' ''
    Set-Value $app 'FriendlyAppName' 'tormpv'
    Set-Value "$app\SupportedTypes" '.torrent' ''
    foreach ($key in @($app, $file, $magnet)) {
        Set-Value "$key\DefaultIcon" '' $icon
        Set-Value "$key\shell\open\command" '' $command
    }
    Set-Value $openWith 'tormpv.Torrent' ([byte[]]@()) 'None'
    Set-Value $registered 'tormpv' $capabilities
    Write-Host 'Registered tormpv. Choose defaults in Settings > Apps > Default apps.'
}

if (-not ('Windows.TormpvShell' -as [type])) {
    Add-Type -Name TormpvShell -Namespace Windows -MemberDefinition @'
        [System.Runtime.InteropServices.DllImport("shell32.dll")]
        public static extern void SHChangeNotify(int id, uint flags, System.IntPtr a, System.IntPtr b);
'@
}
[Windows.TormpvShell]::SHChangeNotify(0x08000000, 0, [IntPtr]::Zero, [IntPtr]::Zero)
