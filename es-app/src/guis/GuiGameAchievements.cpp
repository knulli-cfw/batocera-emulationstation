#include "guis/GuiGameAchievements.h"
#include "guis/GuiSettings.h"
#include "components/WebImageComponent.h"

#include "Window.h"
#include <string>
#include "Log.h"
#include "Settings.h"
#include "ApiSystem.h"
#include "LocaleES.h"
#include "GuiLoading.h"

#include "components/MediaListEntry.h"
#include "GuiGameAchievements.h"
#include "views/ViewController.h"

#define WINDOW_WIDTH (float)Math::min(Renderer::getScreenHeight() * 1.125f, Renderer::getScreenWidth() * 0.90f)

void GuiGameAchievements::show(Window* window, int gameId)
{
	window->pushGui(new GuiLoading<GameInfoAndUserProgress>(window, _("PLEASE WAIT"),
		[window, gameId](auto gui)
	{
		return RetroAchievements::getGameInfoAndUserProgress(gameId);
	},
		[window](GameInfoAndUserProgress ra)
	{
		if (ra.ID == 0 && !ra.Title.empty())
			window->pushGui(new GuiMsgBox(window, _("AN ERROR OCCURRED") + "\r\n" + ra.Title, _("OK")));
		else if (ra.ID == 0)
			window->pushGui(new GuiMsgBox(window, _("AN ERROR OCCURRED"), _("OK")));
		else
			window->pushGui(new GuiGameAchievements(window, ra));
	}));
}


GuiGameAchievements::GuiGameAchievements(Window* window, GameInfoAndUserProgress ra) : 
	GuiSettings(window, "", "", nullptr)
{
	// Required for WebImageComponent
	setUpdateType(ComponentListFlags::UPDATE_ALWAYS);

	setTitle(ra.Title);

	mMenu.clearButtons();

	mFile = GuiRetroAchievements::getFileData(std::to_string(ra.ID));
	if (mFile != nullptr)
	{
		auto file = mFile;
		mMenu.addButton(_("LAUNCH"), _("LAUNCH"), [this, file]
		{ 			
			Window* window = mWindow;
			while (window->peekGui() && window->peekGui() != ViewController::get())
				delete window->peekGui();

			ViewController::get()->launch(file);
		});
	}

	mMenu.addButton(_("BACK"), _("go back"), [this] { close(); });

	int totalPoints = 0;
	int userPoints = 0;

	for (auto& achievement : ra.Achievements)
	{
		MediaListEntry::Item item;
		item.title = achievement.Title;
		item.image = achievement.getBadgeUrl();

		std::string description = achievement.Description + _U(" - ") + _("Points") + ": " + achievement.Points;
		if (!achievement.DateEarnedHardcore.empty())
			description += _U("  \uf091  ") + _("Unlocked on") + ": " + achievement.DateEarnedHardcore + _U(" - ") + _("HARDCORE MODE");
		else if (!achievement.DateEarned.empty())
			description += _U("  \uf091  ") + _("Unlocked on") + ": " + achievement.DateEarned;
		else
			item.opacity.leading = 120;

		item.details.push_back(description);
		ComponentListRow row;
		row.addElement(std::make_shared<MediaListEntry>(mWindow, WINDOW_WIDTH, item), true);
		addRow(row);
	}

	centerWindow();	
}

void GuiGameAchievements::centerWindow()
{
	float width = (float)Math::min((int)Renderer::getScreenHeight(), (int)(Renderer::getScreenWidth() * 0.90f));

	if (Renderer::ScreenSettings::fullScreenMenus())
		mMenu.setSize(Renderer::getScreenWidth(), Renderer::getScreenHeight());
	else
		mMenu.setSize(WINDOW_WIDTH, Renderer::getScreenHeight() * 0.901f);

	mMenu.setPosition((Renderer::getScreenWidth() - mMenu.getSize().x()) / 2, (Renderer::getScreenHeight() - mMenu.getSize().y()) / 2);
}

void GuiGameAchievements::render(const Transform4x4f& parentTrans)
{
	GuiSettings::render(parentTrans);

	if (mProgress != nullptr)
	{
		auto theme = ThemeData::getMenuTheme();

		float w = mMenu.getSize().x();
		float x = w * 0.05f;
		float y = mMenu.getHeaderGridHeight();
		float lh = theme->TextSmall.font->sizeText("A8O", 1.1).y();
		float dot = theme->TextSmall.font->getLetterHeight() * 0.6f;

		float labelsWidth = theme->TextSmall.font->sizeText(mLabels->getText()).x();
		float valuesWidth = theme->TextSmall.font->sizeText(mValues->getText()).x();
		float valuesRight = Math::max(w * 0.43f, x + dot * 4.0f + labelsWidth + valuesWidth);
		float barLeft = Math::max(w * 0.48f, valuesRight + dot * 2.0f);

		mLabels->setPosition(x + dot * 2.0f, y);
		mLabels->setSize(labelsWidth, lh * 3.0f);

		mValues->setPosition(valuesRight - valuesWidth, y);
		mValues->setSize(valuesWidth, lh * 3.0f);

		mProgress->setPosition(barLeft, y + lh * 0.5f);
		mProgress->setSize(w * 0.8f - barLeft, lh * 2.0f);

		Transform4x4f trans = parentTrans * mMenu.getTransform();
		Renderer::setMatrix(trans);
		Renderer::drawRoundRect(x, y + (lh - dot) / 2.0f, dot, dot, dot / 2.0f, RETROACHIEVEMENTS_SOFTCORE_COLOR);
		Renderer::drawRoundRect(x, y + lh + (lh - dot) / 2.0f, dot, dot, dot / 2.0f, RETROACHIEVEMENTS_HARDCORE_COLOR);

		mLabels->render(trans);
		mValues->render(trans);
		mProgress->render(trans);
	}
}

bool GuiGameAchievements::input(InputConfig* config, Input input)
{
	if (config->isMappedTo("x", input) && input.value != 0)
	{
		if (mFile != nullptr)
		{
			auto file = mFile;
			if (file != nullptr)
			{
				Window* window = mWindow;
				while (window->peekGui() && window->peekGui() != ViewController::get())
					delete window->peekGui();

				ViewController::get()->launch(file);
			}
		}

		return true;
	}

	return GuiSettings::input(config, input);
}
std::vector<HelpPrompt> GuiGameAchievements::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts;
	prompts.push_back(HelpPrompt(BUTTON_BACK, _("BACK")));

	if (mFile != nullptr)
		prompts.push_back(HelpPrompt("x", _("LAUNCH")));

	return prompts;
}
