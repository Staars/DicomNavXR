#!/usr/bin/env bash
set -euo pipefail
[[ $(uname -s) == Darwin ]] || { echo 'Nur macOS'; exit 1; }
if [[ ${1:-} == --install ]]; then
  command -v brew >/dev/null || { echo 'Homebrew zuerst von brew.sh installieren'; exit 1; }
  brew install cmake ninja git glslang spirv-tools
  brew install --cask android-studio android-platform-tools
elif [[ $# -gt 0 ]]; then echo 'Option: --install'; exit 1; fi
for tool in git cmake ninja adb glslangValidator; do command -v "$tool" || echo "Fehlt: $tool"; done
xcode-select -p || echo 'Xcode CLI tools: xcode-select --install'
echo "Android SDK: ${ANDROID_HOME:-$HOME/Library/Android/sdk}"
echo 'SDK/NDK-Versionen in Android Studio nach Kompatibilitätsprüfung installieren.'
