#include "guis/GuiThemeInstaller.h"

#include "ApiSystem.h"
#include "components/OptionListComponent.h"
#include "guis/GuiSettings.h"
#include "views/ViewController.h"
#include "utils/StringUtil.h"
#include "components/ComponentGrid.h"
#include "components/MediaListEntry.h"
#include "LocaleES.h"
#include "ContentInstaller.h"
#include "GuiLoading.h"
#include "components/ButtonComponent.h"
#ifdef KNULLI
#include "guis/knulli/KnulliThemeCheck.h"
#endif

#define WINDOW_WIDTH (float)Math::min(Renderer::getScreenHeight() * 1.125f, Renderer::getScreenWidth() * 0.90f)

GuiThemeInstaller::GuiThemeInstaller(Window* window)
	: GuiComponent(window), mGrid(window, Vector2i(1, 4)), mBackground(window, ":/frame.png"), mReloadList(1), mTabFilter(0)
{
	addChild(&mBackground);
	addChild(&mGrid);

	// Form background
	auto theme = ThemeData::getMenuTheme();
	mBackground.setImagePath(theme->Background.path);
	mBackground.setEdgeColor(theme->Background.color);
	mBackground.setCenterColor(theme->Background.centerColor);
	mBackground.setCornerSize(theme->Background.cornerSize);
	mBackground.setPostProcessShader(theme->Background.menuShader);

	// Title
	mHeaderGrid = std::make_shared<ComponentGrid>(mWindow, Vector2i(1, 5));

	mTitle = std::make_shared<TextComponent>(mWindow, _("THEMES DOWNLOADER"), theme->Title.font, theme->Title.color, ALIGN_CENTER);
	mSubtitle = std::make_shared<TextComponent>(mWindow, _("SELECT THEMES TO INSTALL/REMOVE"), theme->TextSmall.font, theme->TextSmall.color, ALIGN_CENTER);
	mHeaderGrid->setEntry(mTitle, Vector2i(0, 1), false, true);
	mHeaderGrid->setEntry(mSubtitle, Vector2i(0, 3), false, true);

	mGrid.setEntry(mHeaderGrid, Vector2i(0, 0), false, true);

	// Tabs
	mTabs = std::make_shared<ComponentTab>(mWindow);
	mTabs->addTab(_("All"));
	mTabs->addTab(_("Installed"));
	mTabs->addTab(_("Available"));

	mTabs->setCursorChangedCallback([&](const CursorState& /*state*/)
	{
		if (mTabFilter != mTabs->getCursorIndex())
		{
			mTabFilter = mTabs->getCursorIndex();
			mReloadList = 3;
		}
	});

	mGrid.setEntry(mTabs, Vector2i(0, 1), false, true, Vector2i(1, 1), GridFlags::BORDER_BOTTOM);

	// Entries
	mList = std::make_shared<ComponentList>(mWindow);
	mList->setUpdateType(ComponentListFlags::UpdateType::UPDATE_ALWAYS);

	mGrid.setEntry(mList, Vector2i(0, 2), true, true);

	// Buttons
	std::vector<std::shared_ptr<ButtonComponent>> buttons;
	buttons.push_back(std::make_shared<ButtonComponent>(mWindow, _("BACK"), _("BACK"), [this] { delete this; }));

	mButtonGrid = makeButtonGrid(mWindow, buttons);
	mGrid.setEntry(mButtonGrid, Vector2i(0, 3), true, false, Vector2i(1, 1), GridFlags::BORDER_TOP);

	mGrid.setUnhandledInputCallback([this](InputConfig* config, Input input) -> bool
	{
		if (config->isMappedLike("down", input)) { mGrid.setCursorTo(mList); mList->setCursorIndex(0); return true; }
		if (config->isMappedLike("up", input)) { mList->setCursorIndex(mList->size() - 1); mGrid.moveCursor(Vector2i(0, 1)); return true; }
		return false;
	});

	centerWindow();

	ContentInstaller::RegisterNotify(this);
}

void GuiThemeInstaller::onSizeChanged()
{
	GuiComponent::onSizeChanged();

	mBackground.fitTo(mSize, Vector3f::Zero(), Vector2f(-32, -32));

	mGrid.setSize(mSize);

	const float titleHeight = mTitle->getFont()->getLetterHeight();
	const float subtitleHeight = mSubtitle->getFont()->getLetterHeight();
	const float titleSubtitleSpacing = mSize.y() * 0.03f;

	mGrid.setRowHeight(0, titleHeight + titleSubtitleSpacing + subtitleHeight + (Renderer::getScreenHeight()*0.05f));

	if (mTabs->size() == 0)
		mGrid.setRowHeight(1, 0.00001f);
	else
		mGrid.setRowHeight(1, titleHeight * 2);

	mGrid.setRowHeight(3, mButtonGrid->getSize().y());

	mHeaderGrid->setRowHeight(1, titleHeight);
	mHeaderGrid->setRowHeight(2, titleSubtitleSpacing);
	mHeaderGrid->setRowHeight(3, subtitleHeight);
}

GuiThemeInstaller::~GuiThemeInstaller()
{
	ContentInstaller::UnregisterNotify(this);
}

void GuiThemeInstaller::OnContentInstalled(int contentType, std::string contentName, bool success)
{
	if (contentType == ContentInstaller::CONTENT_THEME_INSTALL || contentType == ContentInstaller::CONTENT_THEME_UNINSTALL)
	{
		mReloadList = 2;

		for (auto theme : mThemes)
		{
			if (theme.name == contentName)
			{
				auto curr = Utils::String::toLower(Settings::getInstance()->getString("ThemeSet"));
				if (Utils::String::toLower(curr) == Utils::String::toLower(Utils::FileSystem::getFileName(theme.url)))
				{
					auto window = mWindow;

					window->postToUiThread([window]
					{						
						auto win = window;
						auto viewController = ViewController::get();

						GuiComponent *gui;
						while ((gui = win->peekGui()) != NULL)
						{
							win->removeGui(gui);

							if (gui != viewController)
								delete gui;
						}

						viewController->reloadAllGames(win);
					});
				}

				break;
			}
		}

	}
}

void GuiThemeInstaller::update(int deltaTime)
{
	GuiComponent::update(deltaTime);

	if (mReloadList != 0)
	{
		bool silent = (mReloadList == 2 || mReloadList == 3);
		bool updateInstalledState = (mReloadList == 2);

		mReloadList = 0;

		if (silent)
		{
			if (updateInstalledState)
			{
				for (auto it = mThemes.begin(); it != mThemes.end(); it++)
					it->isInstalled = ApiSystem::getInstance()->isThemeInstalled(it->name, it->url);
			}

			loadList();
		}
		else
			loadThemesAsync();
	}
}

static MediaListEntry::Item themeItem(const BatoceraTheme& entry, bool pending, bool current)
{
	MediaListEntry::Item item;
	item.title = Utils::String::replace(entry.name, "_", " ");
	item.preview = entry.image;
	item.icon = entry.isInstalled ? _U("\uF058") : _U("\uF019");
	if (pending)
	{
		item.icon = current ? _U("\uF05E") : _U("\uF04B");
		item.opacity = { 120, 150, 120 };
	}

	if (pending && !current)
	{
		item.details.push_back(_("CURRENTLY IN DOWNLOAD QUEUE"));
		return item;
	}

	std::string author = _U("\uf007  ") + entry.author;
	if (entry.size > 0)
		author += _U("  \uf019  ") + std::to_string(entry.size) + "Mb";
	if (current)
		author = _U("\uf05A  ") + _("CURRENT THEME") + std::string("  ") + author;

	item.details.push_back(author);
	if (!entry.lastUpdate.empty())
	{
		std::string updated = _U("\uf073  ") + entry.lastUpdate + "  ";
		for (int i = 0; i < entry.upToDate; ++i)
			updated += _U("\uf006 ");
		item.details.push_back(updated);
	}
	item.details.push_back(_U("\uf0AC  ") + entry.url);
	return item;
}

void GuiThemeInstaller::loadList()
{
	int idx = mList->getCursorIndex();
	mList->clear();

	int i = 0;
	const auto currentTheme = Utils::String::toLower(Settings::getInstance()->getString("ThemeSet"));
	for (const auto& theme : mThemes)
	{

#ifdef KNULLI
		if (!KnulliThemeCheck::isCompatible(theme.name))
			continue;
#endif

		if (mTabFilter == 1 && !theme.isInstalled)
			continue;

		if (mTabFilter == 2 && theme.isInstalled)
			continue;

		ComponentListRow row;

		const bool pending = ContentInstaller::IsInQueue(ContentInstaller::CONTENT_THEME_INSTALL, theme.name) ||
			ContentInstaller::IsInQueue(ContentInstaller::CONTENT_THEME_UNINSTALL, theme.name);
		const bool current = currentTheme == Utils::String::toLower(Utils::FileSystem::getFileName(theme.url)) ||
			currentTheme == Utils::String::toLower(theme.name);
		const auto item = themeItem(theme, pending, current);
		row.addElement(std::make_shared<MediaListEntry>(mWindow, WINDOW_WIDTH, item), true);

		if (!pending)
			row.makeAcceptInputHandler([this, theme, current] { processTheme(theme, current); });

		mList->addRow(row, i == idx);
		i++;
	}
	
	if (i == 0)
	{
		auto theme = ThemeData::getMenuTheme();
		ComponentListRow row;
		row.selectable = false;
		auto text = std::make_shared<TextComponent>(mWindow, _("No items"), theme->TextSmall.font, theme->Text.color, ALIGN_CENTER);
		row.addElement(text, true);
		mList->addRow(row, false, false);
	}

	centerWindow();
	mReloadList = 0;
}

void GuiThemeInstaller::loadThemesAsync()
{
	Window* window = mWindow;

	mWindow->pushGui(new GuiLoading<std::vector<BatoceraTheme>>(mWindow, _("PLEASE WAIT"),
		[this, window](auto gui)
		{
			return ApiSystem::getInstance()->getBatoceraThemesList();		
		},
		[this, window](std::vector<BatoceraTheme> themes)
		{
			mThemes = themes;
			loadList();
		}
	));
}

void GuiThemeInstaller::centerWindow()
{
	if (Renderer::ScreenSettings::fullScreenMenus())
		setSize(Renderer::getScreenWidth(), Renderer::getScreenHeight());
	else
		setSize(WINDOW_WIDTH, Renderer::getScreenHeight() * 0.875f);

	setPosition((Renderer::getScreenWidth() - getSize().x()) / 2, (Renderer::getScreenHeight() - getSize().y()) / 2);
}

void GuiThemeInstaller::processTheme(BatoceraTheme theme, bool isCurrentTheme)
{
	if (theme.name.empty())
		return;

	GuiSettings* msgBox = new GuiSettings(mWindow, theme.name);
	msgBox->setSubTitle(theme.url);
	msgBox->setTag("popup");

	if (theme.isInstalled)
	{
		msgBox->addEntry(_U("\uF019 ") + _("UPDATE"), false, [this, msgBox, theme]
		{
			char trstring[1024];
			snprintf(trstring, 1024, _("'%s' ADDED TO DOWNLOAD QUEUE").c_str(), theme.name.c_str());
			mWindow->displayNotificationMessage(_U("\uF019 ") + std::string(trstring));

			ContentInstaller::Enqueue(mWindow, ContentInstaller::CONTENT_THEME_INSTALL, theme.name);
			
			mReloadList = 2;			
			msgBox->close();
		});

		if (!isCurrentTheme)
		{
			msgBox->addEntry(_U("\uF014 ") + _("REMOVE"), false, [this, msgBox, theme]
			{
				auto updateStatus = ApiSystem::getInstance()->uninstallBatoceraTheme(theme.name);

				if (updateStatus.second == 0)
					mWindow->displayNotificationMessage(_U("\uF019 ") + theme.name + " : " + _("THEME UNINSTALLED SUCCESSFULLY"));
				else
				{
					std::string error = _("AN ERROR OCCURRED") + std::string(": ") + updateStatus.first;
					mWindow->displayNotificationMessage(_U("\uF019 ") + error);
				}

				mReloadList = 2;
				msgBox->close();
			});
		}
	}
	else
	{
		msgBox->addEntry(_U("\uF019 ") + _("INSTALL"), false, [this, msgBox, theme]
		{
			char trstring[1024];
			snprintf(trstring, 1024, _("'%s' ADDED TO DOWNLOAD QUEUE").c_str(), theme.name.c_str());
			mWindow->displayNotificationMessage(_U("\uF019 ") + std::string(trstring));

			ContentInstaller::Enqueue(mWindow, ContentInstaller::CONTENT_THEME_INSTALL, theme.name);

			mReloadList = 2;
			msgBox->close();			
		});
	}

	mWindow->pushGui(msgBox);
}

bool GuiThemeInstaller::input(InputConfig* config, Input input)
{
	if(GuiComponent::input(config, input))
		return true;
	
	if(input.value != 0 && config->isMappedTo(BUTTON_BACK, input))
	{
		delete this;
		return true;
	}

	if(config->isMappedTo("start", input) && input.value != 0)
	{
		// close everything
		Window* window = mWindow;
		while(window->peekGui() && window->peekGui() != ViewController::get())
			delete window->peekGui();

		return true;
	}

	if (mTabs->input(config, input))
		return true;

	return false;
}

std::vector<HelpPrompt> GuiThemeInstaller::getHelpPrompts()
{
	std::vector<HelpPrompt> prompts = mList->getHelpPrompts();
	prompts.push_back(HelpPrompt(BUTTON_BACK, _("BACK")));
	prompts.push_back(HelpPrompt("start", _("CLOSE")));
	return prompts;
}
