#!/usr/bin/env bash

set -Eeuo pipefail
IFS=$'\n\t'

usage() {
	cat <<'EOF'
Usage: bash scripts/release/build-headless.sh [all|linux|windows] [options]

Build the committed HEAD in isolated directories without a desktop environment.
Outputs: Linux x86_64 AppImage and/or Windows x64 portable ZIP (Qt 6).

Options:
  --jobs N       Concurrent compiler jobs (default: all host CPU cores)
  --clean        Explicit clean build (every run uses a fresh workspace anyway)
  --output DIR   Artifact directory (default: build/headless/artifacts)
  -h, --help     Show this help

Run setup-headless.sh first. Internet access is required for dependencies.
Existing build directories and packages are retained; each run uses a new directory.
EOF
}

fail() { echo "Error: $*" >&2; exit 1; }
project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
target=all
jobs="$(getconf _NPROCESSORS_ONLN)"
output="$project_dir/build/headless/artifacts"
while (( $# )); do
	case "$1" in
	all | linux | windows) target="$1"; shift ;;
	--clean) shift ;;
	--jobs | --output)
		(( $# >= 2 )) || fail "$1 requires a value"
		if [[ "$1" == --jobs ]]; then jobs="$2"; else output="$2"; fi
		shift 2
		;;
	-h | --help) usage; exit 0 ;;
	*) fail "Unknown argument: $1" ;;
	esac
done
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || fail "--jobs must be a positive integer"
[[ "$(uname -s)" == Linux && "$(uname -m)" == x86_64 ]] || fail "An x86_64 Linux host is required"
command -v git > /dev/null || fail "Git is missing. Run setup-headless.sh first."
command -v docker > /dev/null || fail "Docker is missing. Run setup-headless.sh first."

docker_cmd=(docker)
if ! docker info > /dev/null 2>&1; then
	command -v sudo > /dev/null || fail "Docker is not accessible. Start the daemon or rerun setup."
	sudo docker info > /dev/null || fail "Docker is not accessible. Rerun setup-headless.sh."
	docker_cmd=(sudo docker)
fi

for platform in linux windows; do
	[[ "$target" == all || "$target" == "$platform" ]] || continue
	if [[ "$platform" == linux ]]; then
		image=mediaelch/headless-linux:qt5
	else
		image=mediaelch/mediaelch-ci-win:qt6
	fi
	"${docker_cmd[@]}" image inspect "$image" > /dev/null \
		|| fail "Missing image $image. Run setup-headless.sh $platform first."
done

mkdir -p "$output" "$project_dir/build/headless"
output="$(cd "$output" && pwd -P)"
run_dir="$(mktemp -d "$project_dir/build/headless/run-XXXXXXXX")"
echo "Build workspace: $run_dir"
echo "Clean build using $jobs compiler jobs."
echo "Building committed HEAD; uncommitted changes are NOT included."
git -C "$project_dir" diff --quiet && git -C "$project_dir" diff --cached --quiet \
	|| echo "Warning: tracked working-tree changes will not be built." >&2

for platform in linux windows; do
	[[ "$target" == all || "$target" == "$platform" ]] || continue
	source_dir="$run_dir/$platform"
	git clone --quiet --no-hardlinks --no-checkout "$project_dir" "$source_dir"
	git -C "$source_dir" checkout --quiet --detach "$(git -C "$project_dir" rev-parse HEAD)"
	echo "Building $platform (log: $run_dir/$platform.log)"
	image=mediaelch/headless-linux:qt5
	[[ "$platform" == linux ]] || image=mediaelch/mediaelch-ci-win:qt6
	# The quoted program expands variables inside the container, not on the host.
	# shellcheck disable=SC2016
	"${docker_cmd[@]}" run --rm \
		--user "$(id -u):$(id -g)" \
		-e HOME=/tmp -e QT_QPA_PLATFORM=offscreen -e APPIMAGE_EXTRACT_AND_RUN=1 \
		-e "JOBS=$jobs" -e "RELEASE_TARGET=$platform" -e QT_MAJOR_VERSION=6 \
		-v "$source_dir:/src/mediaelch" -w /src/mediaelch "$image" \
		bash -c '
			set -Eeuo pipefail
			git config --global --add safe.directory /src/mediaelch
			if [[ "$RELEASE_TARGET" == linux ]]; then
				export PATH="/usr/lib/x86_64-linux-gnu/qt5/bin:$PATH"
				bash .ci/linux/build_linux_release.sh --no-confirm
				bash .ci/linux/package_linux_appimage.sh --no-confirm
				packages=(MediaElch_linux_*.AppImage)
			else
				bash .ci/win/build_windows_release.sh --no-confirm
				bash .ci/win/package_windows.sh
				packages=(MediaElch_win_Qt6_*.zip)
			fi
			[[ ${#packages[@]} == 1 && -s "${packages[0]}" ]] || {
				echo "Expected exactly one nonempty release package" >&2
				exit 1
			}
		' 2>&1 | tee "$run_dir/$platform.log"
	if [[ "$platform" == linux ]]; then
		packages=("$source_dir"/MediaElch_linux_*.AppImage)
	else
		packages=("$source_dir"/MediaElch_win_Qt6_*.zip)
	fi
	[[ ${#packages[@]} == 1 && -s "${packages[0]}" ]] || fail "No unique $platform release package produced"
	cp -p "${packages[0]}" "$output/"
done

echo "Release packages written to: $output"
