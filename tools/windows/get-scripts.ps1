# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Fetches Visual Pinball's helper scripts into the scripts folder. They are not
# part of VXPinball and carry their authors' own terms.
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$folder = Join-Path $PSScriptRoot 'scripts'
New-Item -ItemType Directory -Force -Path $folder | Out-Null
$files = Invoke-RestMethod 'https://api.github.com/repos/vpinball/vpinball/contents/scripts'
foreach ($file in $files | Where-Object { $_.name -like '*.vbs' }) {
    Write-Host $file.name
    Invoke-WebRequest $file.download_url -OutFile (Join-Path $folder $file.name) -UseBasicParsing
}
Write-Host "Helper scripts copied to $folder"
