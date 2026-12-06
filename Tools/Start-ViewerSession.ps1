<#
.SYNOPSIS
Starts a packaged UnrealModelViewer session and returns its share URL.

.DESCRIPTION
Run the Pixel Streaming signalling server before starting a session.
Use the host PC's LAN URL as ViewerBaseUrl when sharing with another device.
The script returns once the process starts. The player can connect after
the streamer has registered with the signalling server.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$ViewerExe,

    [Parameter(Mandatory)]
    [string]$ModelPath,

    [Parameter(Mandatory)]
    [uri]$ViewerBaseUrl
)

$viewer = Get-Item -LiteralPath $ViewerExe -ErrorAction Stop
if ($viewer -isnot [System.IO.FileInfo] -or $viewer.Extension -ne '.exe') {
    throw 'ViewerExe must point to the packaged UnrealModelViewer executable (.exe).'
}

$model = Get-Item -LiteralPath $ModelPath -ErrorAction Stop
if ($model -isnot [System.IO.FileInfo] -or $model.Extension -ne '.fbx') {
    throw 'ModelPath must point to an FBX file (.fbx).'
}

if (!$ViewerBaseUrl.IsAbsoluteUri -or $ViewerBaseUrl.Scheme -notin @('http', 'https') -or !$ViewerBaseUrl.Host) {
    throw 'ViewerBaseUrl must be an absolute HTTP or HTTPS URL.'
}

$streamerId = [guid]::NewGuid().ToString('N')
$shareUrl = [System.UriBuilder]::new($ViewerBaseUrl)
$query = @(
    foreach ($entry in ($shareUrl.Query.TrimStart('?') -split '&')) {
        $name = [uri]::UnescapeDataString(($entry -split '=', 2)[0])
        if ($entry -and $name -ne 'StreamerId') {
            $entry
        }
    }
    "StreamerId=$streamerId"
)
$shareUrl.Query = $query -join '&'

$viewerArguments = @(
    ('-ModelPath="{0}"' -f $model.FullName)
    '-PixelStreamingURL=ws://127.0.0.1:8888'
    ('-PixelStreamingID={0}' -f $streamerId)
    '-PixelStreamingInputController=Host'
    '-RenderOffscreen'
)
$launch = @{
    FilePath         = $viewer.FullName
    WorkingDirectory = $viewer.DirectoryName
    ArgumentList     = $viewerArguments
    WindowStyle      = 'Hidden'
    PassThru         = $true
    ErrorAction      = 'Stop'
}
$process = Start-Process @launch

[pscustomobject]@{
    StreamerId = $streamerId
    ShareUrl   = $shareUrl.Uri.AbsoluteUri
    ProcessId  = $process.Id
}
