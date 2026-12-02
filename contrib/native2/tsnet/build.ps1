$ErrorActionPreference='Stop'
Push-Location $PSScriptRoot
try {
    & go test ./...
    if($LASTEXITCODE -ne 0){throw 'Network tests failed'}
    & go vet ./...
    if($LASTEXITCODE -ne 0){throw 'Network vet failed'}
    & go build -trimpath -ldflags '-s -w' -o btcn2-network.exe .
    if($LASTEXITCODE -ne 0){throw 'Network build failed'}
} finally {Pop-Location}
