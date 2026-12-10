#!/usr/bin/env bash

set -Eeuo pipefail
IFS=$'\n\t'

usage() {
	cat <<'EOF'
Usage: bash scripts/release/setup-headless.sh [all|linux|windows] [--build-windows-image]

Install Docker on Debian/Ubuntu and prepare headless x86_64 release builders.
Defaults to both targets. Run as your normal user; sudo is used when required.
--build-windows-image builds MXE locally instead of pulling the published image.
This can take several hours and requires substantially more disk space.
EOF
}

target=all
build_windows_image=0
for arg in "$@"; do
	case "$arg" in
	all | linux | windows) target="$arg" ;;
	--build-windows-image) build_windows_image=1 ;;
	-h | --help) usage; exit 0 ;;
	*) echo "Unknown argument: $arg" >&2; exit 1 ;;
	esac
done

[[ "$(uname -s)" == Linux && "$(uname -m)" == x86_64 ]] || {
	echo "An x86_64 Linux host is required." >&2
	exit 1
}

as_root() {
	if (( EUID == 0 )); then
		"$@"
	else
		command -v sudo > /dev/null || { echo "Install sudo or run setup as root." >&2; exit 1; }
		sudo "$@"
	fi
}

if ! command -v docker > /dev/null || ! command -v git > /dev/null; then
	if [[ ! -f /etc/debian_version ]] || ! command -v apt-get > /dev/null; then
		echo "Automatic installation supports Debian/Ubuntu. Install Docker Engine and Git manually." >&2
		exit 1
	fi
	packages=(ca-certificates git)
	if ! command -v docker > /dev/null; then
		packages+=(docker.io)
	fi
	as_root apt-get update
	as_root env DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
		"${packages[@]}"
fi

docker_cmd=(docker)
if ! docker info > /dev/null 2>&1; then
	if ! as_root docker info > /dev/null 2>&1; then
		command -v systemctl > /dev/null || {
			echo "Start the Docker daemon manually, then rerun setup." >&2
			exit 1
		}
		as_root systemctl enable --now docker
	fi
	as_root docker info > /dev/null
	if (( EUID != 0 )); then
		docker_cmd=(sudo docker)
	fi
fi

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
if [[ "$target" == all || "$target" == linux ]]; then
	"${docker_cmd[@]}" build --pull -t mediaelch/headless-linux:qt5 \
		-f "$project_dir/.ci/docker/Dockerfile.headless-linux" "$project_dir/.ci/docker"
fi
if [[ "$target" == all || "$target" == windows ]]; then
	if (( build_windows_image )); then
		"${docker_cmd[@]}" build --pull -t mediaelch/mediaelch-ci-win:qt6 \
			-f "$project_dir/.ci/docker/Dockerfile.ci.qt6.windows" "$project_dir/.ci/docker"
	else
		"${docker_cmd[@]}" pull mediaelch/mediaelch-ci-win:qt6
	fi
fi

echo "Setup complete. Run: bash scripts/release/build-headless.sh $target"
echo "Docker access may require sudo; the build script detects this without changing group membership."
