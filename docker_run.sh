#!/usr/bin/env bash
# Run a command inside the Owl build image, mirroring CLion's "Docker Owl" toolchain.
#
# Usage: ./docker_run.sh [--gui] [--gpu=auto|intel|nvidia] [--platform=auto|wayland|x11] [--perf] [--adb[=host:port]] [--] <command...>
#   --gui       expose the GPU, X11/Wayland display, PulseAudio, the host desktop entries and the host network (run
#               OwlNest, GPU tests, host a networked game for the LAN).
#   --gpu=      on a hybrid laptop, pin Vulkan, EGL and GLX to one GPU (nvidia = PRIME render offload); implies --gui.
#   --platform= windowing platform of the engine (sets OWL_WINDOW_PLATFORM); implies --gui.
#   --perf      allow perf / gdb / valgrind / TSan (ptrace + perf events, no seccomp/AppArmor confinement).
#   --adb       Android image on the host network, adb talking to the server at host:port (default localhost:5037,
#               e.g. an SSH tunnel to the machine the device is plugged in).
#
# Examples:
#   ./docker_run.sh cmake --preset linux-clang-release -S .
#   ./docker_run.sh cmake --build output/build/linux-clang-release
#   ./docker_run.sh ctest --test-dir output/build/linux-clang-release --output-on-failure -j8
#   ./docker_run.sh poetry run python ci_action.py CodeStyle linux-clang-release
#   ./docker_run.sh --gui output/build/linux-clang-release/bin/OwlNest
#   ./docker_run.sh --gpu=nvidia --platform=x11 output/build/linux-clang-release/bin/OwlRunner
#   ./docker_run.sh --adb adb install -r output/build/android-arm64/bin/OwlGameRunner.apk
#
# Environment overrides:
#   OWL_DOCKER_IMAGE  image to use (default: the development image devel-ubuntu2604, the Android image with --adb;
#                     the CI builds on builder-ubuntu2604).
#   OWL_DOCKER_HOME   host directory mounted as $HOME (poetry venv, conan cache, ccache).
#   OWL_DOCKER_MOUNTS extra host directories (space separated), mounted at the same path (e.g. a scratch dir), or
#                     at another one as host:container (the documentation screenshots mount the repo at a neutral path).
#   OWL_DOCKER_CPUS   cores the container may use, as a cpuset (e.g. 0-15), or "all" (default: the first 8 cores of a
#                     larger machine, shared by every container of this script; all of them with --gui).
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# The default $HOME sits next to the main checkout, also when running from a git worktree.
main_root="${repo_root}"
if [[ -f "${repo_root}/.git" ]]; then
	common_dir="$(git -C "${repo_root}" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)"
	[[ -n "${common_dir}" ]] && main_root="$(dirname "${common_dir}")"
fi
docker_home="${OWL_DOCKER_HOME:-$(cd "${main_root}/.." && pwd)/fake_home}"
uid="$(id -u)"
gid="$(id -g)"

gui=0
perf=0
adb=""
gpu="auto"
platform="${OWL_WINDOW_PLATFORM:-}"
while [[ $# -gt 0 ]]; do
	case "$1" in
	--gui) gui=1; shift ;;
	--gpu=*) gpu="${1#--gpu=}"; gui=1; shift ;;
	--platform=*) platform="${1#--platform=}"; gui=1; shift ;;
	--perf) perf=1; shift ;;
	--adb) adb="localhost:5037"; shift ;;
	--adb=*) adb="${1#--adb=}"; shift ;;
	--) shift; break ;;
	*) break ;;
	esac
done
if [[ $# -eq 0 ]]; then
	set -- bash
fi
default_image="registry.argawaen.net/builder/devel-ubuntu2604@sha256:b2c72c0c76c5757388a44b63e86440203affaf5c57eed26b26ae7159482fdba7"
[[ -n "${adb}" ]] && default_image="registry.argawaen.net/builder/builder-android-ubuntu2604@sha256:6d4ad7f35f9b72acb8738bb8c06ac71c5ba0e37184edbed5123110ffaae9480b"
image="${OWL_DOCKER_IMAGE:-${default_image}}"

mkdir -p "${docker_home}"

# Build caches embed absolute paths: the repo is mounted at its host path, $HOME at /fhome like CLion.
workdir="${PWD}"
[[ "${workdir}" == "${repo_root}"* ]] || workdir="${repo_root}"

args=(run --rm --init --entrypoint=
	-u "${uid}:${gid}"
	-e HOME=/fhome
	-v "${repo_root}:${repo_root}"
	-v "${docker_home}:/fhome"
	-w "${workdir}")
# The container is a child of the Docker daemon: a taskset or nice put before this script never reaches it.
cpus="${OWL_DOCKER_CPUS:-}"
if [[ -z "${cpus}" ]]; then
	cpus="all"
	[[ ${gui} -eq 0 && "$(nproc --all)" -gt 8 ]] && cpus="0-7"
fi
[[ "${cpus}" != "all" ]] && args+=(--cpuset-cpus "${cpus}" --cpu-shares 256)
if [[ -t 0 && -t 1 ]]; then
	args+=(-it)
elif [[ ! -t 0 ]]; then
	args+=(-i)
fi
# In a git worktree, .git is a file pointing at the main repository: mount its git dir so git works inside.
if [[ -f "${repo_root}/.git" ]]; then
	common_git="$(git -C "${repo_root}" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)"
	[[ -n "${common_git}" && -d "${common_git}" && "${common_git}" != "${repo_root}"* ]] && args+=(-v "${common_git}:${common_git}")
fi
for extra in ${OWL_DOCKER_MOUNTS:-}; do
	host="${extra%%:*}"
	target="${extra#*:}"
	[[ "${extra}" == *:* ]] || target="${extra}"
	[[ -d "${host}" ]] && args+=(-v "${host}:${target}")
done

if [[ ${gui} -eq 1 ]]; then
	# The host network: a game hosted in Owl Nest or the runner is reached from a phone or another machine of the LAN.
	args+=(--network host
		--device /dev/dri --group-add video --group-add audio
		-e DISPLAY="${DISPLAY:-:0}"
		-v /tmp/.X11-unix:/tmp/.X11-unix
		-e XDG_RUNTIME_DIR="/run/user/${uid}"
		-v "/run/user/${uid}:/run/user/${uid}"
		-e PULSE_SERVER="unix:/run/user/${uid}/pulse/native")
	[[ -n "${WAYLAND_DISPLAY:-}" ]] && args+=(-e WAYLAND_DISPLAY="${WAYLAND_DISPLAY}")
	# A Wayland window gets its icon from the desktop entry the engine writes: it must reach the host compositor.
	host_applications="${XDG_DATA_HOME:-${HOME}/.local/share}/applications"
	mkdir -p "${host_applications}"
	args+=(-v "${host_applications}:/fhome/.local/share/applications")
	# The image only ships Adwaita: lend the host cursor themes so the window keeps the desktop cursor.
	cursor_theme="${XCURSOR_THEME:-$(gsettings get org.gnome.desktop.interface cursor-theme 2>/dev/null | tr -d "'")}"
	cursor_size="${XCURSOR_SIZE:-$(gsettings get org.gnome.desktop.interface cursor-size 2>/dev/null)}"
	cursor_path=""
	icon_index=0
	for icons in /usr/share/icons "${HOME}/.local/share/icons" "${HOME}/.icons"; do
		[[ -d "${icons}" ]] || continue
		args+=(-v "${icons}:/run/host-icons/${icon_index}:ro")
		cursor_path+="${cursor_path:+:}/run/host-icons/${icon_index}"
		icon_index=$((icon_index + 1))
	done
	[[ -n "${cursor_path}" ]] && args+=(-e XCURSOR_PATH="${cursor_path}")
	[[ -n "${cursor_theme}" ]] && args+=(-e XCURSOR_THEME="${cursor_theme}")
	[[ -n "${cursor_size}" ]] && args+=(-e XCURSOR_SIZE="${cursor_size}")
	[[ -n "${XAUTHORITY:-}" && -f "${XAUTHORITY}" ]] && args+=(-e XAUTHORITY=/tmp/.xauth -v "${XAUTHORITY}:/tmp/.xauth:ro")
	[[ -e /dev/snd ]] && args+=(--device /dev/snd)
	docker info --format '{{json .Runtimes}}' 2>/dev/null | grep -q nvidia && args+=(--gpus all
		-e NVIDIA_DRIVER_CAPABILITIES=all)
	[[ -n "${platform}" ]] && args+=(-e OWL_WINDOW_PLATFORM="${platform}")
	case "${gpu}" in
	auto) ;;
	intel | mesa)
		args+=(-e VK_DRIVER_FILES=/usr/share/vulkan/icd.d/intel_icd.json
			-e __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json
			-e __GLX_VENDOR_LIBRARY_NAME=mesa) ;;
	nvidia)
		args+=(-e VK_DRIVER_FILES=/etc/vulkan/icd.d/nvidia_icd.json
			-e __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
			-e __NV_PRIME_RENDER_OFFLOAD=1 -e __GLX_VENDOR_LIBRARY_NAME=nvidia) ;;
	*) echo "./docker_run.sh: unknown --gpu=${gpu} (auto, intel or nvidia)." >&2; exit 2 ;;
	esac
	# A locked or hidden session gets no frame callbacks: vsync'ed Wayland swaps block, XWayland drops to ~1 fps.
	if [[ -n "${XDG_SESSION_ID:-}" ]] && command -v loginctl > /dev/null &&
		[[ "$(loginctl show-session "${XDG_SESSION_ID}" -p LockedHint --value 2>/dev/null)" == "yes" ]]; then
		echo "./docker_run.sh: warning: the desktop session is locked, the compositor will not present frames." >&2
	fi
fi

if [[ ${perf} -eq 1 ]]; then
	args+=(--cap-add SYS_PTRACE --cap-add PERFMON --cap-add SYS_ADMIN --security-opt seccomp=unconfined --security-opt apparmor=unconfined)
fi

# The adb server owns the device and its authorization key: the container only runs the client.
if [[ -n "${adb}" ]]; then
	args+=(--network host -e ADB_SERVER_SOCKET="tcp:${adb}")
fi

exec docker "${args[@]}" "${image}" "$@"
