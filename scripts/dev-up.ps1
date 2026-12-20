$ErrorActionPreference = 'Stop'
python (Join-Path $PSScriptRoot '../TRAE_Agent_BG/setup.py')
exit $LASTEXITCODE
