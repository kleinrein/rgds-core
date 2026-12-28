#!/bin/sh
# overlay.sh: overlay/ into runtime/android_files/overlay.apk, on the Mac with Android's SDK. The signature only has to be
# there: the key is made for this one build and thrown away.
set -e
cd "$(dirname "$0")"
SDK=${ANDROID_HOME:-$HOME/Library/Android/sdk}
TOOLS=$(ls -d "$SDK"/build-tools/* | tail -1)
T=$(mktemp -d)
trap 'rm -r "$T"' EXIT
"$TOOLS/aapt2" compile --dir overlay/res -o "$T/res.zip"
"$TOOLS/aapt2" link -I "$SDK/platforms/android-31/android.jar" --manifest overlay/AndroidManifest.xml --min-sdk-version 31 \
    --target-sdk-version 31 --no-resource-deduping --no-resource-removal -o "$T/overlay.apk" "$T/res.zip"
keytool -genkeypair -keystore "$T/key" -storepass android -alias k -dname CN=RGDS -keyalg EC -validity 20000 2> /dev/null
"$TOOLS/apksigner" sign --ks "$T/key" --ks-pass pass:android --v1-signing-enabled false --v4-signing-enabled false \
    --out ../../runtime/android_files/overlay.apk "$T/overlay.apk"
ls -l ../../runtime/android_files/overlay.apk
