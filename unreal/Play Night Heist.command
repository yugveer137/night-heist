#!/bin/bash
# Double-click this file to play Night Heist 3D in Unreal Engine (full screen).
# Press Esc to quit.
cd "$(dirname "$0")"
UE="/Users/Shared/Epic Games/UE_5.9/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
if [ ! -x "$UE" ]; then
  echo "Unreal Engine 5.9 was not found. Install it with the Epic Games Launcher first."
  read -n 1 -s -r -p "Press any key to close."
  exit 1
fi
"$UE" "$PWD/NightHeist.uproject" -game -fullscreen -nosplash >/dev/null 2>&1 &
