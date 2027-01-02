#pragma once

#include "components/ComponentGrid.h"
#include <memory>
#include <string>
#include <vector>

class TextComponent;

class MediaListEntry : public ComponentGrid
{
public:
	struct Item
	{
		std::string title;
		std::vector<std::string> details;
		std::string icon;
		std::string image;
		std::string preview;
		struct
		{
			unsigned char leading = 255;
			unsigned char title = 255;
			unsigned char detail = 192;
		} opacity;
	};

	MediaListEntry(Window* window, float width, const Item& item);
	void setColor(unsigned int color) override;

private:
	std::vector<std::shared_ptr<TextComponent>> mLabels;
};
