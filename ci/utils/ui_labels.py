"""
Labels of Owl Nest cited in the help, for the `CodeStyle` gate: a button, a menu, a field or a panel the help names
in bold must be a label of Owl Nest, so a renamed or removed control cannot leave the help describing a screen that
is gone.

Checked: the bold spans of the pages that walk through Owl Nest (`editor*.md` but its internals, `nest_help.md`,
`getting_started.md`, `tutorial*.md`), and the menu paths (`**File > Save**`) of every page. A label is found when it
is whole words of a string of the code (`source/`, a format placeholder `{}` standing for one word, an ImGui `##id`
dropped) or a name of a project template. Not checked: a bold lead followed by a colon (`**Toolbar**: ...`, the name
of an area), a bold span holding code, ending a sentence or without a letter (an icon). `EXCEPTIONS` lists the
labels of other programs.
"""

from __future__ import annotations

import re
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path

EXCEPTIONS: dict[str, str] = {
    "More info": "button of the Windows SmartScreen warning",
    "Run anyway": "button of the Windows SmartScreen warning",
}
"""Labels of other programs the help names, each with its reason."""

_STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
_TEMPLATE_NAME = re.compile(r"^\s*(?:name|title):\s*(.+?)\s*$", re.M)
_FENCE = re.compile(r"^```.*?^```", re.M | re.S)
_CODE = re.compile(r"`[^`\n]*`")


@dataclass(frozen=True)
class StaleLabel:
    """A bold label of a page that Owl Nest does not show."""

    path: Path
    line: int
    column: int
    label: str


class LabelIndex:
    """The texts Owl Nest shows: the strings of the code and the names of the project templates."""

    def __init__(self, texts: Iterable[str]) -> None:
        self._plain: list[str] = []
        self._patterns: list[re.Pattern[str]] = []
        for text in texts:
            text = text.split("##", 1)[0]
            if "{" in text:
                parts = re.split(r"\{[^{}]*\}", text)
                # A placeholder stands for one word; a format of placeholders alone would match any label.
                if len(re.findall(r"[A-Za-z0-9]", "".join(parts))) >= 2:
                    self._patterns.append(re.compile(r"[^\s]+".join(re.escape(part) for part in parts)))
            self._plain.append(text)
            if text.isupper():
                self._plain.append(text.capitalize())  # A section title drawn in capitals, cited in sentence case.
        self._blob = "\n".join(self._plain)

    def has(self, label: str) -> bool:
        """
        Whether a label is shown by Owl Nest.

        :param label: The label, without its trailing `...`.
        :return: True when a text holds it as whole words.
        """
        word = re.compile(rf"(?<![A-Za-z0-9]){re.escape(label)}(?![A-Za-z0-9])")
        if word.search(self._blob):
            return True
        return any(pattern.fullmatch(label) for pattern in self._patterns)


def build_index(repo: Path) -> LabelIndex:
    """
    Index the texts of Owl Nest.

    :param repo: The repository root.
    :return: The index.
    """
    texts: list[str] = []
    for source in (repo / "source").rglob("*"):
        if source.suffix in (".cpp", ".h"):
            texts.extend(match.group(1) for match in _STRING.finditer(source.read_text(errors="replace")))
    for template in (repo / "engine_assets" / "project_templates").rglob("*.yml"):
        texts.extend(match.group(1).strip("\"'") for match in _TEMPLATE_NAME.finditer(template.read_text()))
    return LabelIndex(texts)


def help_pages(repo: Path) -> tuple[list[Path], list[Path]]:
    """
    The pages to check.

    :param repo: The repository root.
    :return: The pages whose bold spans are labels, then the other pages (menu paths only).
    """
    pages = sorted((repo / "doc" / "pages").glob("*.md"))
    walkthrough = [
        page
        for page in pages
        if (page.name.startswith(("editor", "tutorial")) and page.name != "editor_internals.md")
        or page.name in ("nest_help.md", "getting_started.md")
    ]
    others = [page for page in pages if page not in walkthrough and page.name not in ("changelog.md", "roadmap.md")]
    return walkthrough, others


def bold_spans(text: str) -> Iterable[tuple[int, str, str]]:
    """
    The bold spans of a page, outside the code.

    :param text: The Markdown text.
    :return: For each span its offset, its text and the character after it.
    """
    # Code is blanked keeping the offsets, so a `**` inside it is no marker and the lines stay right.
    blank = _FENCE.sub(lambda match: re.sub(r"[^\n]", " ", match.group(0)), text)
    blank = _CODE.sub(lambda match: "`" * len(match.group(0)), blank)
    markers = [match.start() for match in re.finditer(r"\*\*", blank)]
    for start, end in zip(markers[0::2], markers[1::2], strict=False):
        span = text[start + 2 : end].replace("\n", " ")
        yield start + 2, span, text[end + 2 : end + 3]


def labels_of(span: str) -> list[str]:
    """
    The labels a bold span names.

    :param span: The text between the markers.
    :return: Each step of a menu path, or the label alone; empty for a span that is no label.
    """
    span = re.sub(r"\s+", " ", span).strip()
    if (
        not re.search(r"[A-Za-z]", span)
        or "`" in span
        or span.endswith((".", ":", "!", "?"))
        and not span.endswith("...")
    ):
        return []
    return [part.strip().removesuffix("...").removesuffix("…").strip() for part in span.split(" > ")]


def stale_labels(walkthrough: Iterable[Path], others: Iterable[Path], index: LabelIndex) -> list[StaleLabel]:
    """
    Find the bold labels Owl Nest does not show.

    :param walkthrough: The pages whose bold spans are labels.
    :param others: The pages whose menu paths only are labels.
    :param index: The texts of Owl Nest.
    :return: The stale labels, page by page.
    """
    found: list[StaleLabel] = []
    for page, every in [(page, True) for page in walkthrough] + [(page, False) for page in others]:
        text = page.read_text(encoding="utf-8")
        for offset, span, after in bold_spans(text):
            if after == ":" or (not every and " > " not in span):
                continue
            for label in labels_of(span):
                if label and label not in EXCEPTIONS and not index.has(label):
                    line = text.count("\n", 0, offset) + 1
                    column = offset - text.rfind("\n", 0, offset)
                    found.append(StaleLabel(page, line, column, label))
    return found
