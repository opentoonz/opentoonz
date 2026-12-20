#!/usr/bin/env bash
set -euo pipefail

build_dir=toonz/build/toonz
app="$build_dir/OpenToonz.app"
arch=$(uname -m)
stage=
mountpoint=
image_dir=
attached=0

cleanup() {
  local status=$?
  trap - EXIT
  if [[ $attached == 1 ]]; then
    hdiutil detach "$mountpoint" </dev/null || status=1
  fi
  # Never recursively remove the mount directory, even after a failed attach.
  [[ -z $mountpoint ]] || rmdir "$mountpoint" || status=1
  [[ -z $stage ]] || rm -rf -- "$stage" || status=1
  [[ -z $image_dir ]] || rm -rf -- "$image_dir" || status=1
  exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

stage=$(mktemp -d "$RUNNER_TEMP/tentoonz-stage.XXXXXX")
image_dir=$(mktemp -d "$RUNNER_TEMP/tentoonz-image.XXXXXX")
mountpoint=$(mktemp -d "$RUNNER_TEMP/tentoonz-mount.XXXXXX")
image="$image_dir/OpenToonz.dmg"

ditto "$app" "$stage/OpenToonz.app"
hdiutil create -volname OpenToonz -srcfolder "$stage" -format UDZO "$image" </dev/null
hdiutil verify "$image" </dev/null
hdiutil attach "$image" -readonly -nobrowse -noautoopen -mountpoint "$mountpoint" </dev/null
attached=1

mounted_app="$mountpoint/OpenToonz.app"
contents="$mounted_app/Contents"
test -d "$contents/Resources/stuff/profiles"
codesign --verify --deep --strict --verbose=2 "$mounted_app"
node ci/macos/bundle-linkage.cjs verify "$mounted_app" "$arch"
# The provenance used to withhold unreviewed recovered runtimes must survive
# staging and read-only mounting without alteration or disappearance.
recovered=Contents/Resources/Homebrew-recovered-dependencies.json
if [[ -e "$app/$recovered" || -e "$mounted_app/$recovered" ]]; then
  cmp "$app/$recovered" "$mounted_app/$recovered"
fi
licenses="$contents/Resources/licenses"
cmp LICENSE.txt "$licenses/OpenToonz-LICENSE.txt"
for notice in README NOTICES.txt; do
  cmp "thirdparty/superlu/SuperLU_4.1/$notice" "$licenses/SuperLU-4.1/$notice"
done

solver_images=()
for dir in MacOS Frameworks; do
  if [[ -f "$contents/$dir/libtnzext.dylib" ]]; then
    solver_images+=("$contents/$dir/libtnzext.dylib")
  fi
done
test "${#solver_images[@]}" -gt 0
symbols=$(nm -arch "$arch" "$contents/MacOS/OpenToonz" "${solver_images[@]}")
if grep -Ei 'mc64|dgsisx|dldperm' <<< "$symbols"; then
  echo "::error::The packaged application contains the excluded MC64 solver path"
  exit 1
fi

# tconverter initializes user data before parsing its required arguments.
# Invoke it from the read-only volume with an isolated home and expect usage.
smoke_home="$image_dir/first-run-home"
mkdir "$smoke_home"
smoke_stuff="$smoke_home/Library/Application Support/OpenToonz/stuff"
for attempt in 1 2; do
  status=0
  HOME="$smoke_home" perl -e 'alarm 120; exec @ARGV' \
    "$contents/MacOS/tconverter" > "$image_dir/first-run.log" 2>&1 || status=$?
  cat "$image_dir/first-run.log"
  test "$status" -eq 1
  grep -q '^usage: ' "$image_dir/first-run.log"
  test -d "$smoke_stuff/profiles"
  test -d "$smoke_stuff/config"
  if [[ $attempt == 1 ]]; then
    touch "$smoke_stuff/profiles/.ci-preserve"
  else
    test -f "$smoke_stuff/profiles/.ci-preserve"
  fi
done

hdiutil detach "$mountpoint" </dev/null
attached=0
mv -f "$image" "$build_dir/OpenToonz.dmg"
