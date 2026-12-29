#!/bin/bash
# Rebuilds everything in Plugins/Terragen/Content from scripts.
#   Tools/build_content.sh <UE 5.7 folder> <TerragenDev.uproject built with 5.7>
# Needs Python 3 with numpy, scipy and Pillow. Use UE 5.7: newer versions can open what it saves, but not the reverse.
set -e
ENGINE=$1; PROJECT=$(realpath "$2"); TOOLS=$(dirname "$(realpath "$0")"); WORK=$(mktemp -d)
python3 "$TOOLS/make_textures.py" "$WORK" & python3 "$TOOLS/make_meshes.py" "$WORK" & wait
"$ENGINE/Engine/Binaries/Linux/UnrealEditor-Cmd" "$PROJECT" -run=TerragenDev -Action=Content -Source="$WORK" -Tools="$TOOLS" -unattended -nosplash -nullrhi -stdout | grep -E "LogTerragen|Error"
echo "Content is in $(dirname "$PROJECT")/Plugins/Terragen/Content"
