"""
Action publishing the sample catalog `PackageSamples` wrote to the delivery server: every file it lists, then the
catalog and its images.
"""

from __future__ import annotations

from datetime import datetime
from pathlib import Path
from typing import Any

from ci import log
from ci.actions.base.action import BaseAction, PresetConfig
from ci.actions.package_samples import DEFAULT_OUTPUT
from ci.utils.publish import DEPLOY_PASSWORD_ENV, Revision, normalize_server_url, push_revision
from ci.utils.samples import SOURCE_TARGET, catalog_bundle_name, read_catalog, sha256_of, site_errors
from ci.utils.secrets import get_secret, reject_secret_args

SAMPLE_REVISION_TYPE = "s"
"""The revision type of a sample file on the publication site."""

CATALOG_FLAVOR = "catalog"
"""The flavour of the catalog bundle; a sample file has its target as flavour (`source`, `web`, ...)."""


def catalog_revisions(folder: Path, catalog: dict[str, Any], date: str) -> list[Revision] | None:
    """
    The revisions to push for a catalog: every file it lists, checked against it, then the catalog bundle last, so the
    site never lists a file it does not have.

    :param folder: The folder `PackageSamples` wrote.
    :param catalog: Its catalog.
    :param date: The ISO date of the publication.
    :return: The revisions, None (logged) when the site would refuse the catalog, or a file is missing or differs
        from it.
    """
    if errors := site_errors(folder, catalog):
        for error in errors:
            log.error(f"PublishSamples: the delivery site would refuse the catalog: {error}.")
        return None
    version, git_hash = catalog["engineVersion"], catalog["hash"]
    revisions: list[Revision] = []
    for sample in catalog["samples"]:
        files = {SOURCE_TARGET: sample["source"], **sample["platforms"]}
        for target, entry in files.items():
            path = folder / entry["url"]
            if not path.is_file() or path.stat().st_size != entry["size"] or sha256_of(path) != entry["sha256"]:
                log.error(f"PublishSamples: {entry['url']} is missing or differs from the catalog.")
                return None
            revisions.append(
                Revision(
                    rev_type=SAMPLE_REVISION_TYPE,
                    branch=version,
                    file=path,
                    hash=git_hash,
                    name=f"Sample {sample['id']}",
                    flavor_name=target,
                    date=date,
                )
            )
    bundle = folder / catalog_bundle_name(version, git_hash)
    if not bundle.is_file():
        log.error(f"PublishSamples: no {bundle.name} in {folder}.")
        return None
    revisions.append(
        Revision(
            rev_type=SAMPLE_REVISION_TYPE,
            branch=version,
            file=bundle,
            hash=git_hash,
            name="Sample catalog",
            flavor_name=CATALOG_FLAVOR,
            date=date,
        )
    )
    return revisions


class PublishSamples(BaseAction):
    """
    Action publishing the sample catalog `PackageSamples` wrote to the delivery server.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Push every file of the catalog, then the catalog bundle.

        :param preset: Unused.
        :param extra_args: Required: --url, --login (the password comes from OWL_DEPLOY_PASSWORD, never from the
            command line). Optional: --folder (`output/samples` by default), --dry-run.
        :return: Exit code indicating success or failure.
        """
        params = self.parse_extra_args(extra_args)
        refused = reject_secret_args(params, {"password": DEPLOY_PASSWORD_ENV})
        if refused:
            log.error(refused)
            return 1
        url = params.get("url")
        login = params.get("login")
        password = get_secret(DEPLOY_PASSWORD_ENV)
        dry_run = params.get("dry-run") == "true"
        if not url or normalize_server_url(url) is None:
            log.error("PublishSamples: --url is required and must use https.")
            return 1
        if not login:
            log.error("PublishSamples: --login is required.")
            return 1
        if not password and not dry_run:
            log.error(f"PublishSamples: missing publication password, set {DEPLOY_PASSWORD_ENV}.")
            return 1
        folder = Path(params.get("folder") or DEFAULT_OUTPUT)
        catalog = read_catalog(folder)
        if catalog is None:
            log.error(f"PublishSamples: no catalog of a known schema in {folder}.")
            return 1
        revisions = catalog_revisions(folder, catalog, datetime.now().isoformat())
        if revisions is None:
            return 1
        for revision in revisions:
            log.info(f"PublishSamples: {revision.file.name} ({revision.flavor_name}), user={login}, url={url}")
            if dry_run:
                continue
            if push_revision(url, login, password or "", revision) != 0:
                return 1
        if dry_run:
            log.info(f"PublishSamples: dry run, {len(revisions)} files not published.")
        return 0
