/**
 * @file MarkdownDocument.cpp
 * @author Silmaen
 * @date 29/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "MarkdownDocument.h"

#include "external/md4c_wrapper.h"

#include <core/Log.h>
#include <core/Macros.h>

#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wswitch-enum")
namespace owl::nest::codeEditor {

namespace {
[[nodiscard]] auto mapAlign(const MD_ALIGN iAlign) -> TableAlign {
	switch (iAlign) {
		case MD_ALIGN_LEFT:
			return TableAlign::Left;
		case MD_ALIGN_CENTER:
			return TableAlign::Center;
		case MD_ALIGN_RIGHT:
			return TableAlign::Right;
		default:
			return TableAlign::Default;
	}
}

// Value of the attribute `iName` in the raw HTML tag `iTag` (double or single quoted); empty when absent.
[[nodiscard]] auto htmlAttribute(const std::string_view iTag, const std::string_view iName) -> std::string {
	const std::string key = std::string{iName} + "=";
	size_t pos = 0;
	while ((pos = iTag.find(key, pos)) != std::string_view::npos) {
		const bool boundary = pos > 0 && (iTag[pos - 1] == ' ' || iTag[pos - 1] == '\t' || iTag[pos - 1] == '\n');
		pos += key.size();
		if (!boundary || pos >= iTag.size())
			continue;
		const char quote = iTag[pos];
		if (quote != '"' && quote != '\'')
			continue;
		const auto end = iTag.find(quote, pos + 1);
		if (end == std::string_view::npos)
			return {};
		return std::string{iTag.substr(pos + 1, end - pos - 1)};
	}
	return {};
}

// Image span of a raw `<img src="..." alt="..." width="N">` tag; nullopt when `iHtml` is not an image tag.
[[nodiscard]] auto parseImgTag(const std::string_view iHtml) -> std::optional<MdInline> {
	const auto start = iHtml.find("<img");
	if (start == std::string_view::npos)
		return std::nullopt;
	const auto tag = iHtml.substr(start);
	if (tag.size() < 5 || (tag[4] != ' ' && tag[4] != '\t' && tag[4] != '\n'))
		return std::nullopt;
	auto src = htmlAttribute(tag, "src");
	if (src.empty())
		return std::nullopt;
	MdInline img{.kind = InlineKind::ImageInline, .text = std::move(src), .alt = htmlAttribute(tag, "alt")};
	const auto width = htmlAttribute(tag, "width");
	uint32_t value = 0;
	const auto [ptr, ec] = std::from_chars(width.data(), width.data() + width.size(), value);
	if (ec == std::errc{} && ptr != width.data())
		img.width = value;
	return img;
}

// A trailing `{#id}` (Doxygen anchor) names the heading and leaves its text; otherwise the GitHub slug of the text.
void assignAnchor(MdHeading& ioHeading) {
	if (!ioHeading.spans.empty() && ioHeading.spans.back().kind == InlineKind::Text) {
		auto& text = ioHeading.spans.back().text;
		while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
		if (const auto open = text.rfind("{#"); open != std::string::npos && text.ends_with('}')) {
			ioHeading.anchor = text.substr(open + 2, text.size() - open - 3);
			text.resize(open);
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
			if (text.empty())
				ioHeading.spans.pop_back();
			return;
		}
	}
	std::string plain;
	for (const auto& span: ioHeading.spans)
		if (span.kind == InlineKind::Text || span.kind == InlineKind::Code)
			plain += span.text;
	ioHeading.anchor = headingSlug(plain);
}

// Kind of an admonition from its md4c type ("note", "tip", ...).
[[nodiscard]] auto alertOf(const std::string_view iType) -> AlertKind {
	if (iType == "tip")
		return AlertKind::Tip;
	if (iType == "important")
		return AlertKind::Important;
	if (iType == "warning")
		return AlertKind::Warning;
	if (iType == "caution")
		return AlertKind::Caution;
	return AlertKind::Note;
}

class Parser {
public:
	[[nodiscard]] auto run(const std::string_view iSource) -> std::vector<MdBlock> {
		m_blockStack.clear();
		m_blockStack.push_back(&m_root);
		m_inlineAccum = nullptr;
		m_codeAccum = nullptr;
		m_inLink = false;
		m_inImage = false;
		MD_PARSER parser{};
		parser.flags = MD_DIALECT_GITHUB | MD_FLAG_COLLAPSEWHITESPACE;
		parser.enter_block = &Parser::enterBlock;
		parser.leave_block = &Parser::leaveBlock;
		parser.enter_span = &Parser::enterSpan;
		parser.leave_span = &Parser::leaveSpan;
		parser.text = &Parser::text;
		const int rc = md_parse(iSource.data(), static_cast<MD_SIZE>(iSource.size()), &parser, this);
		if (rc != 0) {
			OWL_CORE_WARN("MarkdownDocument: The Markdown parser aborted with code {}.", rc)
		}
		return std::move(m_root);
	}

private:
	// ---- md4c trampolines (static) ------------------------------------------
	static auto enterBlock(MD_BLOCKTYPE iType, void* iDetail, void* ioUserData) -> int {
		return static_cast<Parser*>(ioUserData)->onEnterBlock(iType, iDetail);
	}

	static auto leaveBlock(MD_BLOCKTYPE iType, void* iDetail, void* ioUserData) -> int {
		return static_cast<Parser*>(ioUserData)->onLeaveBlock(iType, iDetail);
	}

	static auto enterSpan(MD_SPANTYPE iType, void* iDetail, void* ioUserData) -> int {
		return static_cast<Parser*>(ioUserData)->onEnterSpan(iType, iDetail);
	}

	static auto leaveSpan(MD_SPANTYPE iType, void* iDetail, void* ioUserData) -> int {
		return static_cast<Parser*>(ioUserData)->onLeaveSpan(iType, iDetail);
	}

	static auto text(MD_TEXTTYPE iType, const MD_CHAR* iText, MD_SIZE iSize, void* ioUserData) -> int {
		return static_cast<Parser*>(ioUserData)->onText(iType, iText, iSize);
	}

	void ensureInlineAccum() {
		if (m_inlineAccum != nullptr || m_blockStack.empty())
			return;
		m_blockStack.back()->push_back(MdBlock{.data = MdParagraph{.spans = {}}});
		m_inlineAccum = &std::get<MdParagraph>(m_blockStack.back()->back().data).spans;
	}

	void appendInlineText(const char* iData, const size_t iSize) {
		if (iSize == 0)
			return;
		if (m_inImage) {
			m_imageAlt.append(iData, iSize);
			return;
		}
		if (m_inLink) {
			// We don't render styled link contents differently from plain link text.
			m_linkText.append(iData, iSize);
			return;
		}
		ensureInlineAccum();
		if (m_inlineAccum == nullptr)
			return;
		// Merge consecutive text runs to keep the inline list compact.
		if (!m_inlineAccum->empty() && m_inlineAccum->back().kind == InlineKind::Text)
			m_inlineAccum->back().text.append(iData, iSize);
		else
			m_inlineAccum->push_back(MdInline{.kind = InlineKind::Text, .text = std::string{iData, iSize}, .alt = {}});
	}

	void emitInlineCode(const char* iData, const size_t iSize) {
		ensureInlineAccum();
		if (m_inlineAccum == nullptr)
			return;
		m_inlineAccum->push_back(MdInline{.kind = InlineKind::Code, .text = std::string{iData, iSize}, .alt = {}});
	}

	// ---- block events -------------------------------------------------------
	auto onEnterBlock(const MD_BLOCKTYPE iType, void* iDetail) -> int {
		switch (iType) {
			case MD_BLOCK_DOC:
				return 0;
			case MD_BLOCK_H:
				{
					const auto* d = static_cast<const MD_BLOCK_H_DETAIL*>(iDetail);
					m_blockStack.back()->push_back(MdBlock{
							.data = MdHeading{.level = static_cast<uint8_t>(d->level), .spans = {}, .anchor = {}}});
					m_inlineAccum = &std::get<MdHeading>(m_blockStack.back()->back().data).spans;
					return 0;
				}
			case MD_BLOCK_P:
				m_blockStack.back()->push_back(MdBlock{.data = MdParagraph{.spans = {}}});
				m_inlineAccum = &std::get<MdParagraph>(m_blockStack.back()->back().data).spans;
				return 0;
			case MD_BLOCK_CODE:
				{
					const auto* d = static_cast<const MD_BLOCK_CODE_DETAIL*>(iDetail);
					MdCodeBlock cb{};
					if (d != nullptr && d->lang.text != nullptr && d->lang.size > 0)
						cb.lang.assign(d->lang.text, d->lang.size);
					m_blockStack.back()->push_back(MdBlock{.data = std::move(cb)});
					m_codeAccum = &std::get<MdCodeBlock>(m_blockStack.back()->back().data).text;
					return 0;
				}
			case MD_BLOCK_HR:
				m_blockStack.back()->push_back(MdBlock{.data = MdHRule{}});
				return 0;
			case MD_BLOCK_QUOTE:
			case MD_BLOCK_ADMONITION:
				{
					MdBlockQuote quote;
					if (const auto* d = static_cast<const MD_BLOCK_ADMONITION_DETAIL*>(iDetail);
						iType == MD_BLOCK_ADMONITION && d != nullptr)
						quote.alert = alertOf(std::string_view{d->type.text, d->type.size});
					m_blockStack.back()->push_back(MdBlock{.data = std::move(quote)});
					m_blockStack.push_back(&std::get<MdBlockQuote>(m_blockStack.back()->back().data).body);
					return 0;
				}
			case MD_BLOCK_UL:
			case MD_BLOCK_OL:
				{
					const bool ordered = iType == MD_BLOCK_OL;
					const auto* d = ordered ? static_cast<const MD_BLOCK_OL_DETAIL*>(iDetail) : nullptr;
					m_blockStack.back()->push_back(MdBlock{.data = MdList{.ordered = ordered,
																		  .start = d != nullptr ? d->start : 1u,
																		  .items = {},
																		  .tasks = {}}});
					return 0;
				}
			case MD_BLOCK_LI:
				{
					// Find the enclosing list (most recent MdList in current container).
					auto* list = lastList();
					if (list == nullptr)
						return 0;
					list->items.emplace_back();
					const auto* d = static_cast<const MD_BLOCK_LI_DETAIL*>(iDetail);
					if (d == nullptr || d->is_task == 0)
						list->tasks.push_back(TaskState::None);
					else
						list->tasks.push_back(d->task_mark == 'x' || d->task_mark == 'X' ? TaskState::Done
																						 : TaskState::Open);
					m_blockStack.push_back(&list->items.back());
					m_inlineAccum = nullptr;
					return 0;
				}
			case MD_BLOCK_TABLE:
				{
					const auto* d = static_cast<const MD_BLOCK_TABLE_DETAIL*>(iDetail);
					MdTable t{};
					if (d != nullptr)
						t.cols = d->col_count;
					t.align.resize(t.cols, TableAlign::Default);
					m_blockStack.back()->push_back(MdBlock{.data = std::move(t)});
					m_currentTable = &std::get<MdTable>(m_blockStack.back()->back().data);
					return 0;
				}
			case MD_BLOCK_THEAD:
				m_inTableHead = true;
				return 0;
			case MD_BLOCK_TBODY:
				m_inTableHead = false;
				return 0;
			case MD_BLOCK_TR:
				{
					if (m_currentTable == nullptr)
						return 0;
					auto& dst = m_inTableHead ? m_currentTable->headRows : m_currentTable->bodyRows;
					dst.emplace_back();
					dst.back().resize(m_currentTable->cols);
					m_currentRowIndex = static_cast<int>(dst.size()) - 1;
					m_currentColIndex = 0;
					return 0;
				}
			case MD_BLOCK_TH:
			case MD_BLOCK_TD:
				{
					if (m_currentTable == nullptr)
						return 0;
					const auto* d = static_cast<const MD_BLOCK_TD_DETAIL*>(iDetail);
					if (d != nullptr && m_inTableHead &&
						static_cast<size_t>(m_currentColIndex) < m_currentTable->align.size())
						m_currentTable->align[static_cast<size_t>(m_currentColIndex)] = mapAlign(d->align);
					auto& dst = m_inTableHead ? m_currentTable->headRows : m_currentTable->bodyRows;
					if (m_currentRowIndex < 0 || static_cast<size_t>(m_currentRowIndex) >= dst.size())
						return 0;
					if (static_cast<size_t>(m_currentColIndex) >= m_currentTable->cols)
						return 0;
					m_inlineAccum =
							&dst[static_cast<size_t>(m_currentRowIndex)][static_cast<size_t>(m_currentColIndex)];
					return 0;
				}
			default:
				return 0;
		}
	}

	auto onLeaveBlock(const MD_BLOCKTYPE iType, void* /*iDetail*/) -> int {
		switch (iType) {
			case MD_BLOCK_H:
				if (auto* heading = std::get_if<MdHeading>(&m_blockStack.back()->back().data); heading != nullptr)
					assignAnchor(*heading);
				m_inlineAccum = nullptr;
				return 0;
			case MD_BLOCK_P:
				m_inlineAccum = nullptr;
				return 0;
			case MD_BLOCK_CODE:
				m_codeAccum = nullptr;
				return 0;
			case MD_BLOCK_QUOTE:
			case MD_BLOCK_ADMONITION:
				m_blockStack.pop_back();
				return 0;
			case MD_BLOCK_UL:
			case MD_BLOCK_OL:
				return 0;
			case MD_BLOCK_LI:
				m_blockStack.pop_back();
				m_inlineAccum = nullptr;
				return 0;
			case MD_BLOCK_TABLE:
				m_currentTable = nullptr;
				return 0;
			case MD_BLOCK_TH:
			case MD_BLOCK_TD:
				m_inlineAccum = nullptr;
				++m_currentColIndex;
				return 0;
			default:
				return 0;
		}
	}

	// ---- span events --------------------------------------------------------
	auto onEnterSpan(const MD_SPANTYPE iType, void* iDetail) -> int {
		ensureInlineAccum();
		if (m_inlineAccum == nullptr)
			return 0;
		switch (iType) {
			case MD_SPAN_EM:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::EmphasisStart, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_STRONG:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::StrongStart, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_DEL:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::StrikeStart, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_A:
				{
					const auto* d = static_cast<const MD_SPAN_A_DETAIL*>(iDetail);
					m_linkHref.assign(d != nullptr && d->href.text != nullptr ? std::string{d->href.text, d->href.size}
																			  : std::string{});
					m_linkText.clear();
					m_inLink = true;
					return 0;
				}
			case MD_SPAN_IMG:
				{
					const auto* d = static_cast<const MD_SPAN_IMG_DETAIL*>(iDetail);
					m_imageSrc.assign(d != nullptr && d->src.text != nullptr ? std::string{d->src.text, d->src.size}
																			 : std::string{});
					m_imageAlt.clear();
					m_inImage = true;
					return 0;
				}
			case MD_SPAN_CODE:
				// Inline code span — text inside is collected as Code via onText.
				m_inlineCode = true;
				return 0;
			default:
				return 0;
		}
	}

	auto onLeaveSpan(const MD_SPANTYPE iType, void* /*iDetail*/) -> int {
		if (m_inlineAccum == nullptr)
			return 0;
		switch (iType) {
			case MD_SPAN_EM:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::EmphasisEnd, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_STRONG:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::StrongEnd, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_DEL:
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::StrikeEnd, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_A:
				m_inLink = false;
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::LinkStart, .text = m_linkHref, .alt = {}});
				if (!m_linkText.empty())
					m_inlineAccum->push_back(MdInline{.kind = InlineKind::Text, .text = m_linkText, .alt = {}});
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::LinkEnd, .text = {}, .alt = {}});
				return 0;
			case MD_SPAN_IMG:
				m_inImage = false;
				m_inlineAccum->push_back(
						MdInline{.kind = InlineKind::ImageInline, .text = m_imageSrc, .alt = m_imageAlt});
				return 0;
			case MD_SPAN_CODE:
				m_inlineCode = false;
				return 0;
			default:
				return 0;
		}
	}

	// ---- text events --------------------------------------------------------
	auto onText(const MD_TEXTTYPE iType, const MD_CHAR* iText, const MD_SIZE iSize) -> int {
		const auto sz = static_cast<size_t>(iSize);
		if (m_codeAccum != nullptr) {
			m_codeAccum->append(iText, sz);
			return 0;
		}
		if (iType == MD_TEXT_BR) {
			if (m_inlineAccum != nullptr)
				m_inlineAccum->push_back(MdInline{.kind = InlineKind::LineBreak, .text = {}, .alt = {}});
			return 0;
		}
		if (iType == MD_TEXT_SOFTBR) {
			// In CommonMark a soft break is rendered as a single space.
			appendInlineText(" ", 1);
			return 0;
		}
		if (iType == MD_TEXT_HTML && std::string_view{iText, sz}.find_first_not_of(" \t\r\n") == std::string_view::npos)
			return 0;// line ends of an HTML block carry nothing
		if (iType == MD_TEXT_HTML && !m_inImage && !m_inLink) {
			if (auto img = parseImgTag(std::string_view{iText, sz})) {
				ensureInlineAccum();
				if (m_inlineAccum != nullptr)
					m_inlineAccum->push_back(std::move(*img));
				return 0;
			}
		}
		if (m_inlineCode) {
			emitInlineCode(iText, sz);
			return 0;
		}
		appendInlineText(iText, sz);
		return 0;
	}

	[[nodiscard]] auto lastList() -> MdList* {
		auto* container = m_blockStack.back();
		if (container == nullptr || container->empty())
			return nullptr;
		return std::get_if<MdList>(&container->back().data);
	}

	// ---- state --------------------------------------------------------------
	std::vector<MdBlock> m_root;
	// Stack of "current container" pointers. Top of stack is where new blocks land.
	std::vector<std::vector<MdBlock>*> m_blockStack;
	// Accumulator for inline spans (paragraph/heading/table cell). May be null.
	std::vector<MdInline>* m_inlineAccum = nullptr;
	// Accumulator for raw code text. May be null.
	std::string* m_codeAccum = nullptr;
	// True between MD_SPAN_CODE enter/leave (text in this span is emitted as `Code`).
	bool m_inlineCode = false;
	// True between MD_SPAN_A enter/leave (text in this span is buffered into `m_linkText`).
	bool m_inLink = false;
	// True between MD_SPAN_IMG enter/leave (text in this span is buffered into `m_imageAlt`).
	bool m_inImage = false;
	std::string m_linkHref;
	std::string m_linkText;
	std::string m_imageSrc;
	std::string m_imageAlt;
	// Currently-built table. Null outside a table.
	MdTable* m_currentTable = nullptr;
	bool m_inTableHead = false;
	int m_currentRowIndex = -1;
	int m_currentColIndex = 0;
};
}// namespace

auto headingSlug(const std::string_view iText) -> std::string {
	std::string slug;
	slug.reserve(iText.size());
	for (const char c: iText) {
		const auto uc = static_cast<unsigned char>(c);
		if (uc >= 0x80 || std::isalnum(uc) != 0 || c == '_' || c == '-')
			slug += static_cast<char>(std::tolower(uc));
		else if (c == ' ')
			slug += '-';
	}
	return slug;
}

auto MarkdownDocument::parse(const std::string_view iSource) -> bool {
	m_blocks.clear();
	if (iSource.empty())
		return true;
	Parser parser;
	m_blocks = parser.run(iSource);
	return true;
}

auto MarkdownDocument::takeBlocks() -> std::vector<MdBlock> {
	auto out = std::move(m_blocks);
	m_blocks.clear();
	return out;
}

}// namespace owl::nest::codeEditor
OWL_DIAG_POP
