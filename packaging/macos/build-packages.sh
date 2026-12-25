#!/usr/bin/env bash
set -euo pipefail

build_dir=$(cd "$1" && pwd)
mkdir -p "$2"
output_dir=$(cd "$2" && pwd)
macdeployqt="$3"
prefix="${4:-$(brew --prefix)}"
arch=$(uname -m)

work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT
image_root="$work_dir/image"
mkdir -p "$image_root"
app="$image_root/Turtle Code.app"
executable="$app/Contents/MacOS/turtle-code"
frameworks="$app/Contents/Frameworks"
ditto "$build_dir/turtle-code.app" "$app"

cmake --install "$build_dir" --prefix "$work_dir/install"
ditto "$work_dir/install/share/licenses/turtle-code" "$app/Contents/Resources/licenses"
"$macdeployqt" "$app" -no-codesign "-libpath=$prefix/lib"

cat > "$app/Contents/Resources/qt.conf" <<'EOF'
[Paths]
Prefix = .
Libraries = Frameworks
Plugins = PlugIns
EOF

is_package_manager_path() {
    case "$1" in
        "$prefix"/*|/opt/homebrew/*|/opt/local/*|/usr/local/*) return 0 ;;
    esac
    return 1
}

# Qt plugins can retain absolute library references after macdeployqt.
while IFS= read -r -d '' binary; do
    [[ $(file -b "$binary") == *Mach-O* ]] || continue
    chmod u+w "$binary"
    links=$(otool -arch all -l "$binary" | awk '
        $1 == "cmd" { command = $2 }
        (command == "LC_RPATH" && $1 == "path") ||
        (command ~ /^LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD|LAZY_LOAD)_DYLIB$/ && $1 == "name") {
            sub(/^[[:space:]]*(path|name)[[:space:]]+/, "")
            sub(/[[:space:]]+\(offset [0-9]+\)$/, "")
            printf "%s\t%s\n", command, $0
        }
    ' | sort -u)
    has_bundle_rpath=false
    while IFS=$'\t' read -r command path; do
        if [[ $command == LC_RPATH ]]; then
            case "$path" in
                @executable_path/../Frameworks|@loader_path/../Frameworks) has_bundle_rpath=true ;;
            esac
            if is_package_manager_path "$path"; then
                install_name_tool -delete_rpath "$path" "$binary"
            fi
        elif is_package_manager_path "$path"; then
            library=${path##*/}
            if [[ $path =~ /([^/]+\.framework/.*)$ ]]; then
                library=${BASH_REMATCH[1]}
            fi
            if [[ ! -f $frameworks/$library ]]; then
                printf 'Missing bundled dependency: %s required by %s\n' "$path" "$binary" >&2
                exit 1
            fi
            install_name_tool -change "$path" "@rpath/$library" "$binary"
        fi
    done <<< "$links"
    if [[ $binary == "$executable" && $has_bundle_rpath == false ]]; then
        install_name_tool -add_rpath @executable_path/../Frameworks "$binary"
    fi
    if [[ $arch == x86_64 ]] && codesign -d "$binary" 2>/dev/null; then
        codesign --remove-signature "$binary"
    fi
done < <(find "$app/Contents" -type f -print0)

if [[ $arch == arm64 ]]; then
    # Apple Silicon requires an ad-hoc signature even for local execution.
    codesign --force --deep --sign - "$app"
    codesign --verify --deep --strict "$app"
fi

icon=$(/usr/libexec/PlistBuddy -c 'Print CFBundleIconFile' "$app/Contents/Info.plist")
test "$icon" = turtle-code.icns
test -s "$app/Contents/Resources/$icon"
test -f "$app/Contents/PlugIns/platforms/libqcocoa.dylib"
plist="$app/Contents/Info.plist"
plutil -lint "$plist"
test "$(/usr/libexec/PlistBuddy -c 'Print CFBundleDocumentTypes:0:CFBundleTypeRole' "$plist")" = Editor
/usr/libexec/PlistBuddy -c 'Print CFBundleDocumentTypes:0:LSItemContentTypes' "$plist" | grep -x '[[:space:]]*public[.]plain-text' >/dev/null

if ! version=$(env -u QT_PLUGIN_PATH -u QT_QPA_PLATFORM_PLUGIN_PATH \
    -u DYLD_LIBRARY_PATH -u DYLD_FRAMEWORK_PATH \
    DYLD_PRINT_LIBRARIES=1 QT_QPA_PLATFORM=cocoa "$executable" --version 2>"$work_dir/loaded-libraries"); then
    cat "$work_dir/loaded-libraries" >&2
    exit 1
fi
if grep -E '/opt/(homebrew|local)/|/usr/local/(Cellar|opt|lib|Frameworks)/' "$work_dir/loaded-libraries"; then
    echo 'The packaged app loads libraries from the runner package manager.' >&2
    exit 1
fi
if [[ ! $version =~ ^Turtle\ Code\ v([0-9]+\.[0-9]+\.[0-9]+)$ ]]; then
    echo "Unexpected version from the packaged app: $version" >&2
    exit 1
fi
echo "$version"
name="Turtle_Code-${BASH_REMATCH[1]}-macOS-$arch"

ditto -c -k --sequesterRsrc --keepParent "$app" "$output_dir/$name.app.zip"
ln -s /Applications "$image_root/Applications"
hdiutil create -srcfolder "$image_root" -volname 'Turtle Code' -format UDZO "$output_dir/$name.dmg"
hdiutil verify "$output_dir/$name.dmg"
