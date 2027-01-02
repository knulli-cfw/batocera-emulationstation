#include "components/MediaListEntry.h"
#include "components/TextComponent.h"
#include "components/WebImageComponent.h"
#include "ThemeData.h"
#include "LocaleES.h"

MediaListEntry::MediaListEntry(Window* window, float width, const Item& item) :
	ComponentGrid(window, Vector2i(5, static_cast<int>(item.details.size()) + 3))
{
	auto theme = ThemeData::getMenuTheme();
	const float titleHeight = theme->Text.font->getHeight();
	const float detailHeight = theme->TextSmall.font->getHeight();
	const int IMGPADDING = Renderer::getScreenHeight() * 0.01f;
	float height = titleHeight + detailHeight * item.details.size() + 2 * IMGPADDING;

	float leadingWidth = 0;
	if (!item.image.empty())
	{
		leadingWidth = Math::max(height - 2 * IMGPADDING, Renderer::getScreenHeight() * (48.0f / 720.0f));
		height = leadingWidth + 2 * IMGPADDING;

		auto image = std::make_shared<WebImageComponent>(window);
		image->setMaxSize(leadingWidth, leadingWidth);
		image->setImage(item.image);
		image->setOpacity(item.opacity.leading);
		setEntry(image, Vector2i(0, 0), false, false, Vector2i(1, getGridSize().y()));
	}
	else if (!item.icon.empty())
		leadingWidth = theme->Text.font->getLetterHeight() * 1.5f;

	setColWidth(0, leadingWidth, false);
	setColWidth(1, leadingWidth > 0 ? IMGPADDING : 0, false);
	setColWidth(3, 0, false);
	setColWidth(4, 0, false);

	if (!item.preview.empty())
	{
		const float previewHeight = Renderer::getScreenHeight() * 0.14f;
		const Vector2f maxSize(Math::min(width * 0.24f, previewHeight * 16.0f / 9.0f), previewHeight);
		height = Math::max(height, maxSize.y());
		setColWidth(3, IMGPADDING, false);
		setColWidth(4, maxSize.x(), false);

		auto preview = std::make_shared<WebImageComponent>(window, 600);
		preview->setPadding(IMGPADDING);
		preview->setMaxSize(maxSize);
		preview->setImage(item.preview, false, maxSize);
		preview->setRoundCorners(0.03f);
		setEntry(preview, Vector2i(4, 0), false, false, Vector2i(1, getGridSize().y()));
	}

	// Center the text between two automatic rows. Each line truncates independently.
	setRowHeight(1, titleHeight, false);
	for (int row = 2; row < getGridSize().y() - 1; ++row)
		setRowHeight(row, detailHeight, false);
	setSize(width, height);

	const auto color = theme->Text.color;
	const auto textAlignment = EsLocale::isRTL() ? ALIGN_RIGHT : ALIGN_LEFT;
	mLabels.reserve(item.details.size() + 2);
	auto addLabel = [&](const std::string& text, const std::shared_ptr<Font>& font,
		int column, int row, unsigned char opacity, Alignment alignment)
	{
		auto label = std::make_shared<TextComponent>(window, text, font, color, alignment);
		label->setOpacity(opacity);
		setEntry(label, Vector2i(column, row), false, true);
		mLabels.push_back(label);
	};

	if (item.image.empty() && !item.icon.empty())
		addLabel(item.icon, theme->Text.font, 0, 1, item.opacity.leading, ALIGN_CENTER);
	addLabel(item.title, theme->Text.font, 2, 1, item.opacity.title, textAlignment);
	int row = 2;
	for (const auto& line : item.details)
		addLabel(line, theme->TextSmall.font, 2, row++, item.opacity.detail, textAlignment);
}

void MediaListEntry::setColor(unsigned int color)
{
	for (const auto& label : mLabels)
		label->setColor(color);
}
