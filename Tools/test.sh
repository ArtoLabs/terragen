#!/bin/bash
# Builds the test project with one Unreal version and runs its tests.
#   Tools/test.sh <Unreal folder> [which tests, such as Terragen.World]
# Needs a graphics card, but opens no window.
set -eo pipefail
[ -d "$1/Engine" ] || { echo "Usage: Tools/test.sh <Unreal folder> [which tests]"; exit 1; }
ENGINE=$(realpath "$1"); TESTS=${2:-Terragen}; ROOT=$(realpath "$(dirname "$0")/.."); PROJECT=$ROOT
VERSION=$(python3 -c 'import json, sys; v = json.load(open(sys.argv[1])); print(v["MajorVersion"], v["MinorVersion"], sep=".")' "$ENGINE/Engine/Build/Build.version")

# Two versions can't share built files, so any version but the project's own works in a copy
if ! grep -q "\"EngineAssociation\": \"$VERSION\"" "$ROOT/TerragenDev.uproject"; then
	PROJECT=$ROOT/Saved/UE_$VERSION
	mkdir -p "$PROJECT"
	rsync -a --delete --exclude=/.git --exclude=/Content --exclude='/Config/User*.ini' --exclude=/Saved --exclude=Binaries --exclude=Intermediate --exclude=/DerivedDataCache "$ROOT/" "$PROJECT/"
	sed -i "s/\"EngineAssociation\": \"[^\"]*\"/\"EngineAssociation\": \"$VERSION\"/" "$PROJECT/TerragenDev.uproject"
fi

echo "Building with Unreal $VERSION"
"$ENGINE/Engine/Build/BatchFiles/Linux/Build.sh" TerragenDevEditor Linux Development -Project="$PROJECT/TerragenDev.uproject" -NoUBA | grep -E "error|Result:"
echo "Running $TESTS"
# Without a window nothing limits the frame rate, and that may be what makes NVIDIA's Linux driver hang now and then (Xid 109)
"$ENGINE/Engine/Binaries/Linux/UnrealEditor-Cmd" "$PROJECT/TerragenDev.uproject" /Engine/Maps/Entry -ExecCmds="t.MaxFPS 60, Automation RunTests $TESTS; Quit" -unattended -nosplash -nosound -RenderOffscreen -stdout 2>&1 |
	grep --line-buffered -E "LogAutomationController: (Error|Display: Test Completed)|Fatal error|Assertion failed|Signal [0-9]+ caught" | sed -u -E 's/^.*LogAutomationController: (Display: )?//'
