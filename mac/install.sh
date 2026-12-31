# Runs on the Mac, sent there by "sidecast usb": PUBLIC-KEY-LINE and LINK are its arguments and the
# source of the app its input. Installs the key and, with Apple's command line tools, the app.
umask 077
mkdir -p "$HOME/.ssh"; touch "$HOME/.ssh/authorized_keys"
new=$(grep -v sidecast-usb "$HOME/.ssh/authorized_keys"; echo "$1")
printf '%s\n' "$new" > "$HOME/.ssh/authorized_keys"
echo "Key installed."
umask 022
if ! xcode-select -p >/dev/null 2>&1; then
  echo "No app yet: run \"xcode-select --install\" on the Mac, then this command again."; exit 0
fi
app="$HOME/Applications/Sidecast.app"; tmp=$(mktemp -d) || exit 1
cat > "$tmp/Sidecast.swift"
echo "Building the app..."
xcrun swiftc -O "$tmp/Sidecast.swift" -o "$tmp/Sidecast" || { echo "The app did not build; the browser link still works."; exit 0; }
mkdir -p "$app/Contents/MacOS"
cp "$tmp/Sidecast" "$app/Contents/MacOS/Sidecast"
cat > "$app/Contents/Info.plist" <<'P'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>local.sidecast.view</string>
  <key>CFBundleName</key><string>Sidecast</string>
  <key>CFBundleExecutable</key><string>Sidecast</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.1</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSPrefersDisplaySafeAreaCompatibilityMode</key><false/>
  <key>NSCameraUsageDescription</key><string>To use this Mac's camera on the laptop.</string>
  <key>NSAppTransportSecurity</key><dict><key>NSAllowsLocalNetworking</key><true/></dict>
</dict></plist>
P
codesign --force -s - "$app" 2>/dev/null
defaults write sidecast-view link -string "$2"
rm -r "$tmp"
echo "App installed: ~/Applications/Sidecast.app"
