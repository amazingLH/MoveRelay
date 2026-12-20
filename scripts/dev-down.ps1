$ErrorActionPreference = 'Stop'
docker compose -f (Join-Path $PSScriptRoot '../TRAE_Agent_BG/compose.yaml') stop
exit $LASTEXITCODE
