"""
Action writing what the delivery site offers of the sample games: per sample a source archive and its game exported
for every target by the Owl Nest of a release, plus the catalog Owl Nest reads (`catalog.json`).
"""

from __future__ import annotations

import os
import shutil
import tempfile
from datetime import datetime
from pathlib import Path
from typing import Any

from ci import log
from ci.actions.base.action import BaseAction, PresetConfig
from ci.actions.smoke_export import SmokeExport, find_binary, find_nest, run_captured, unpack
from ci.utils.publish import get_git_hash, get_project_version, root
from ci.utils.runners import TARGETS
from ci.utils.samples import (
    SOURCE_TARGET,
    artifact_name,
    file_entry,
    image_url,
    list_samples,
    make_catalog,
    sample_metadata,
    site_errors,
    write_catalog,
    write_folder_archive,
    write_source_archive,
)

DEFAULT_OUTPUT = Path("output/samples")
"""Where the files of the catalog are written, laid out as `/samples/<version>/` on the site."""


def exported_file(out: Path, target: str) -> Path | None:
    """
    The file of an export that the catalog offers for a target.

    :param out: The output folder of `OwlNest --export` (it holds the game folder and what is written beside it).
    :param target: The target name.
    :return: The portable tar.gz (Linux), the zip (Windows), the APK (Android) or the game folder (Web); None when the
        export did not write it.
    """
    games = sorted(path for path in out.iterdir() if path.is_dir()) if out.is_dir() else []
    if len(games) != 1:
        return None
    game = games[0]
    suffix = {"linux-x64": ".tar.gz", "linux-arm64": ".tar.gz", "windows-x64": ".zip", "android-arm64": ".apk"}
    if target == "web":
        return game
    candidate = out / f"{game.name}{suffix[target]}"
    return candidate if candidate.is_file() else None


class PackageSamples(BaseAction):
    """
    Action writing what the delivery site offers of the sample games: per sample a source archive and its game
    exported for every target, plus the catalog Owl Nest reads.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Unpack the Linux Owl Nest and the runners of a release, export every sample for every target, write the
        catalog.

        :param preset: Unused (the archives come from the package jobs).
        :param extra_args: Required: --input (the archives of the package jobs). Optional: --output
            (`output/samples` by default), --hash, --url (the delivery server the runners are downloaded from instead
            of --input), --samples and --targets (comma separated, all by default), --partial (a runner that is
            missing leaves its target out of the catalog instead of failing: the rehearsal of a merge request).
        :return: Exit code indicating success or failure.
        """
        params = self.parse_extra_args(extra_args)
        if not params.get("input"):
            log.error("PackageSamples: --input is required.")
            return 1
        source = Path(params["input"])
        output = Path(params.get("output") or DEFAULT_OUTPUT).absolute()
        git_hash = (params.get("hash") or get_git_hash())[:7]
        version = get_project_version()
        partial = params.get("partial") == "true"
        samples = params["samples"].split(",") if params.get("samples") else list_samples(root)
        targets = params["targets"].split(",") if params.get("targets") else list(TARGETS)
        if unknown := [name for name in targets if name not in TARGETS]:
            log.error(f"PackageSamples: unknown targets {', '.join(unknown)}.")
            return 1
        if missing := [name for name in samples if not (root / "samples" / name / "owl_project.yml").is_file()]:
            log.error(f"PackageSamples: no sample {', '.join(missing)}.")
            return 1
        nest = find_nest(source, version, git_hash)
        if nest is None:
            log.error(f"PackageSamples: no Linux Owl Nest {version}-{git_hash} archive in {source}.")
            return 1

        shutil.rmtree(output, ignore_errors=True)
        (output / git_hash).mkdir(parents=True)
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            unpack(nest, work / "nest")
            program = find_binary(work / "nest", "OwlNest")
            if program is None:
                log.error(f"PackageSamples: no OwlNest program in {nest.name}.")
                return 1
            runners: dict[str, Path] = {}
            for target in targets:
                archive = SmokeExport.find_runner(params.get("url"), source, version, git_hash, target, work)
                if archive is None:
                    if not partial:
                        return 1
                    log.warning(f"PackageSamples: no {target} runner, the target is left out (--partial).")
                    continue
                unpack(archive, work / "runners" / target)
                runners[target] = work / "runners" / target
            entries = []
            images: dict[str, Path] = {}
            for sample in samples:
                entry = self.package_sample(sample, version, git_hash, output, program, runners, work)
                if entry is None:
                    return 1
                for image in entry.pop("image_files"):
                    images[image_url(sample, image)] = image
                entries.append(entry)
        catalog = make_catalog(version, git_hash, datetime.now().isoformat(timespec="seconds"), entries)
        bundle = write_catalog(output, catalog, images)
        if errors := site_errors(output, catalog):
            for error in errors:
                log.error(f"PackageSamples: the delivery site would refuse the catalog: {error}.")
            return 1
        log.info(f"PackageSamples: {len(entries)} samples, {len(runners)} targets, catalog in {bundle.name}.")
        return 0

    @staticmethod
    def package_sample(
        sample: str,
        version: str,
        git_hash: str,
        output: Path,
        program: Path,
        runners: dict[str, Path],
        work: Path,
    ) -> dict | None:
        """
        Write the source archive and the exported games of one sample.

        :param sample: The sample id.
        :param version: The engine version.
        :param git_hash: The abbreviated commit hash.
        :param output: The output folder.
        :param program: The Owl Nest program.
        :param runners: The unpacked runner of each target.
        :param work: A scratch folder.
        :return: The catalog entry (with the image files under `image_files`), None (logged) when an export fails.
        """
        project = root / "samples" / sample
        metadata = sample_metadata(root, sample)
        source_file = output / git_hash / artifact_name(sample, version, git_hash, SOURCE_TARGET)
        write_source_archive(project, source_file)
        platforms = {}
        for target, runner in runners.items():
            out = work / "exports" / sample / target
            command = [str(program), "--export", str(project), str(out), "--target", target, "--runner", str(runner)]
            environment = {**os.environ, "OWL_USER_DIR": str(work / "user")}
            code, _ = run_captured(command, env=environment)
            exported = exported_file(out, target) if code == 0 else None
            if exported is None:
                log.error(f"PackageSamples: the {target} export of {sample} failed (exit code {code}).")
                return None
            destination = output / git_hash / artifact_name(sample, version, git_hash, target)
            if exported.is_dir():
                write_folder_archive(exported, destination)
            else:
                shutil.copyfile(exported, destination)
            platforms[target] = file_entry(destination, f"{git_hash}/{destination.name}")
            shutil.rmtree(out, ignore_errors=True)
        image_files: list[Path] = metadata["images"]
        entry: dict[str, Any] = {
            "id": sample,
            "name": metadata["name"],
            "description": metadata["description"],
            "level": metadata["level"],
            "screenshots": [image_url(sample, image) for image in image_files],
            "source": file_entry(source_file, f"{git_hash}/{source_file.name}"),
            "platforms": platforms,
            "image_files": image_files,
        }
        # The site refuses a thumbnail that names no image of the bundle: a sample without image has none.
        if image_files:
            entry["thumbnail"] = image_url(sample, image_files[0])
        return entry
