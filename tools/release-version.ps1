function Get-DeskAnchorVersion {
    $text = [IO.File]::ReadAllText((Join-Path $PSScriptRoot '..\VERSION')).Trim()
    if ($text -cnotmatch '^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$') {
        throw 'VERSION must be a stable SemVer (MAJOR.MINOR.PATCH, no leading zeroes).'
    }
    $version = [version]$text
    if ($version.Major -gt 255 -or $version.Minor -gt 255 -or $version.Build -gt 65535) {
        throw 'Windows Installer supports versions up to 255.255.65535.'
    }
    return $version
}
