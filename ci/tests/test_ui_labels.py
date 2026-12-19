"""Owl Nest labels cited in the help, the CodeStyle `ui-labels` sub-check."""

from pathlib import Path

from ci.utils.ui_labels import LabelIndex, bold_spans, build_index, help_pages, labels_of, stale_labels


def test_a_label_is_whole_words_of_a_string_or_a_format() -> None:
    index = LabelIndex(["Open Folder", "{} 2D", "RECENT PROJECTS", "Save##toolbar", "{} {}"])
    assert index.has("Open Folder")
    assert index.has("Open")
    assert not index.has("Ope")
    assert index.has("Spot 2D")
    assert not index.has("Spot 3D")
    assert index.has("Recent projects")
    assert index.has("Save")
    assert not index.has("Anything at all")


def test_leads_code_and_sentences_are_no_labels() -> None:
    assert labels_of("File > Save As...") == ["File", "Save As"]
    assert labels_of("`play.run`") == []
    assert labels_of("Note.") == []
    assert labels_of("⋮") == []
    assert labels_of("Browse the online\n  sample games...") == ["Browse the online sample games"]


def test_bold_inside_code_is_not_read() -> None:
    text = "**Open** then `a ** b` and\n```\n**Fenced**\n```\n**Close**: lead"
    assert [(span, after) for _, span, after in bold_spans(text)] == [("Open", " "), ("Close", ":")]


def test_a_page_naming_a_missing_label_is_reported(tmp_path: Path) -> None:
    source = tmp_path / "source" / "owlnest" / "Panel.cpp"
    source.parent.mkdir(parents=True)
    source.write_text('button("Open Folder"); menu("File"); item("Save");\n')
    pages = tmp_path / "doc" / "pages"
    pages.mkdir(parents=True)
    (pages / "editor_assets.md").write_text("Click **Open Folder**, then **Open Directory**.\n- **Toolbar**: a lead\n")
    (pages / "physics.md").write_text("**Fixed step** is emphasis; **File > Save** and **File > Export** are menus.\n")
    (pages / "changelog.md").write_text("**Removed Button**\n")
    walkthrough, others = help_pages(tmp_path)
    assert [page.name for page in walkthrough] == ["editor_assets.md"]
    found = stale_labels(walkthrough, others, build_index(tmp_path))
    assert [(entry.path.name, entry.line, entry.label) for entry in found] == [
        ("editor_assets.md", 1, "Open Directory"),
        ("physics.md", 1, "Export"),
    ]
