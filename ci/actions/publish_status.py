"""
Action publishing the state of the GitLab pipeline on the commit of the GitHub mirror.
"""

import os

from ci import log
from ci.actions.base.action import BaseAction, PresetConfig

TOKEN_VARIABLE = "GITHUB_STATUS_TOKEN"
"""CI/CD variable holding a GitHub token allowed to write the commit statuses of the mirror."""

REPOSITORY_VARIABLE = "GITHUB_STATUS_REPOSITORY"
"""CI/CD variable naming the mirror (`owner/name`), `Silmaen/Owl` by default."""

STATES = {"pending", "success", "failure", "error"}
"""The states GitHub knows."""

CONTEXT = "gitlab/pipeline"
"""Name of the check on GitHub."""


def status_request(state: str) -> tuple[str, dict[str, str]] | None:
    """
    The GitHub API call publishing a state for the pipeline that runs.

    :param state: One of `STATES`.
    :return: The URL and the JSON body, None outside a GitLab pipeline.
    """
    sha = os.environ.get("CI_COMMIT_SHA", "")
    if not sha:
        return None
    repository = os.environ.get(REPOSITORY_VARIABLE, "Silmaen/Owl")
    descriptions = {
        "pending": "The GitLab pipeline runs.",
        "success": "The GitLab pipeline passed.",
        "failure": "The GitLab pipeline failed.",
        "error": "The GitLab pipeline could not run.",
    }
    return (
        f"https://api.github.com/repos/{repository}/statuses/{sha}",
        {
            "state": state,
            "target_url": os.environ.get("CI_PIPELINE_URL", ""),
            "description": descriptions[state],
            "context": CONTEXT,
        },
    )


class PublishStatus(BaseAction):
    """
    Post the state of the pipeline on its commit in the GitHub mirror, so that GitHub shows whether the GitLab CI
    passed: ``ci_action.py PublishStatus <preset> -- --state=pending|success|failure``.

    Without `GITHUB_STATUS_TOKEN` it says so and does nothing; a refused or failed call is a warning, never a failed
    job: the status is information, the pipeline is the verdict.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Publish the state given by ``--state``.
        :param preset: Unused, kept for the common action signature.
        :param extra_args: ``--state=<state>``.
        :return: 1 for an unknown state, else 0.
        """
        args = self.parse_extra_args(extra_args)
        state = args.get("state", "")
        if state not in STATES:
            log.error(f"PublishStatus: unknown state '{state}' (one of {', '.join(sorted(STATES))}).")
            return 1
        from ci.utils.secrets import get_secret

        token = get_secret(TOKEN_VARIABLE)
        request = status_request(state)
        if not token or request is None:
            log.warning(f"PublishStatus: no {TOKEN_VARIABLE} or no commit, the GitHub status is not published.")
            return 0
        import requests

        url, body = request
        try:
            response = requests.post(
                url,
                json=body,
                headers={"Authorization": f"Bearer {token}", "Accept": "application/vnd.github+json"},
                timeout=20,
            )
        except requests.RequestException as error:
            log.warning(f"PublishStatus: GitHub unreachable ({error}).")
            return 0
        if response.status_code >= 300:
            log.warning(f"PublishStatus: GitHub refused the status ({response.status_code}).")
            return 0
        log.info(f"PublishStatus: '{state}' published on {body['context']} of {url.rsplit('/', 1)[-1][:8]}.")
        return 0
