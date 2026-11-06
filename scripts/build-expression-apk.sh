#!/usr/bin/env bash
# Build the offline Android shell with official SDK tools, without Gradle dependencies.
set -euo pipefail
project_root=$(cd "$(dirname "$0")/.." && pwd)
sdk_root=${ANDROID_SDK_ROOT:-"$project_root/.deps/android-sdk"}
java_root=${JAVA_HOME:-"$project_root/../tools/rea-engine/jdk-21.0.13+9"}
platform_jar="$sdk_root/platforms/android-32/android.jar"
build_tools="$sdk_root/build-tools/35.0.0"
build_dir="$project_root/build/expression-apk"
for tool_path in "$platform_jar" "$build_tools/aapt2" "$build_tools/d8" "$build_tools/apksigner" "$java_root/bin/javac"; do
  if [[ ! -f "$tool_path" ]]; then
    echo "Missing tool: $tool_path. See display/README.md for SDK setup." >&2
    exit 1
  fi
done
export JAVA_HOME="$java_root"
export PATH="$java_root/bin:$PATH"
rm -rf "$build_dir/classes" "$build_dir/dex" "$build_dir/assets"
mkdir -p "$build_dir/classes" "$build_dir/dex" "$build_dir/assets/renderer"
cp "$project_root"/display/renderer/* "$build_dir/assets/renderer/"
"$build_tools/aapt2" link -I "$platform_jar" --manifest "$project_root/display/android/AndroidManifest.xml" \
  -A "$build_dir/assets" -o "$build_dir/resources.apk" --min-sdk-version 26 --target-sdk-version 32
"$java_root/bin/javac" --release 8 -classpath "$platform_jar" -d "$build_dir/classes" \
  "$project_root/display/android/src/com/flexiv/mico/expression/MainActivity.java"
"$java_root/bin/jar" cf "$build_dir/classes.jar" -C "$build_dir/classes" .
"$build_tools/d8" --lib "$platform_jar" --min-api 26 --output "$build_dir/dex" "$build_dir/classes.jar"
cp "$build_dir/resources.apk" "$build_dir/unsigned.apk"
(cd "$build_dir/dex" && zip -q -u "$build_dir/unsigned.apk" classes.dex)
"$build_tools/zipalign" -f 4 "$build_dir/unsigned.apk" "$build_dir/aligned.apk"
if [[ ! -f "$build_dir/debug.keystore" ]]; then
  "$java_root/bin/keytool" -genkeypair -keystore "$build_dir/debug.keystore" -storepass android \
    -alias androiddebugkey -keypass android -dname 'CN=Mico Expression Development' \
    -keyalg RSA -keysize 2048 -validity 3650 >/dev/null
fi
"$build_tools/apksigner" sign --ks "$build_dir/debug.keystore" --ks-pass pass:android \
  --out "$build_dir/mico-expressions-debug.apk" "$build_dir/aligned.apk"
"$build_tools/apksigner" verify "$build_dir/mico-expressions-debug.apk"
echo "$build_dir/mico-expressions-debug.apk"
