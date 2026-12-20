$ErrorActionPreference = 'Stop'
$root = Resolve-Path (Join-Path $PSScriptRoot '..')
Push-Location $root
try {
  docker compose --project-name moverelay_dev down
} finally {
  Pop-Location
}
