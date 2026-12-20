$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Import-LocalEnv.ps1')
Push-Location $root
try {
  docker info | Out-Null
  docker compose --project-name moverelay_dev up -d redis
  docker compose --project-name moverelay_dev ps
  if (Get-Command mysql -ErrorAction SilentlyContinue) {
    $env:MYSQL_PWD = $env:MOVERELAY_DB_PASSWORD
    try {
      mysql --host=$env:MOVERELAY_DB_HOST --port=$env:MOVERELAY_DB_PORT --user=$env:MOVERELAY_DB_USER --batch --skip-column-names -e "SELECT COUNT(*) FROM moverelay_dev.orders;"
      if ($LASTEXITCODE -ne 0) { throw 'MySQL application login or schema check failed.' }
    } finally {
      Remove-Item Env:MYSQL_PWD -ErrorAction SilentlyContinue
    }
  }
} finally {
  Pop-Location
}
