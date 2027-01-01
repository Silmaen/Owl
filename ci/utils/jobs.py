"""Number of child processes run at once by the CI actions."""

import os


def default_jobs() -> int:
    """
    Number of child processes run at once by default: the processors this process may use.

    :return: The processor count of the CPU affinity mask where it exists, else of the machine, at least 1.
    """
    if hasattr(os, "sched_getaffinity"):
        return max(1, len(os.sched_getaffinity(0)))
    return max(1, os.cpu_count() or 1)
