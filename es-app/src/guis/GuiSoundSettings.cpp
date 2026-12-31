#include "GuiSoundSettings.h"
#include "SystemConf.h"
#include "components/SwitchComponent.h"
#include "ThemeData.h"
#include "ApiSystem.h"
#include "views/UIModeController.h"
#include "components/OptionListComponent.h"
#include "guis/GuiMsgBox.h"
#include "views/ViewController.h"
#include "Scripting.h"
#include "ThreadedHasher.h"
#include "scrapers/ThreadedScraper.h"
#include "utils/Platform.h"
#include "GuiMenu.h"
#include "VolumeControl.h"
#include "components/SliderComponent.h"
#include "AudioManager.h"
#include "FavoriteMusicManager.h"
#include "GuiFavoriteMusicSelector.h"

GuiSoundSettings::GuiSoundSettings(Window* window, int selectDefault) : GuiSettings(window, _("SOUND SETTINGS").c_str())
{
	if (VolumeControl::getInstance()->isAvailable())
	{
		addGroup(_("VOLUME"));

		// volume
		auto volume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
		volume->setValue((float)VolumeControl::getInstance()->getVolume());
		volume->setOnValueChanged([](const float& newVal) { VolumeControl::getInstance()->setVolume((int)Math::round(newVal)); });
		addWithLabel(_("SYSTEM VOLUME"), volume);
		addSaveFunc([this, volume]
			{
				VolumeControl::getInstance()->setVolume((int)Math::round(volume->getValue()));
#if !WIN32
				SystemConf::getInstance()->set("audio.volume", std::to_string((int)round(volume->getValue())));
#endif
			});

		// Video Volume
		if (Settings::getInstance()->getBool("VideoAudio"))
		{
			auto videoVolume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
			videoVolume->setValue(Settings::getInstance()->getInt("VideoVolume"));
			videoVolume->setOnValueChanged([](const float& newVal) { Settings::getInstance()->setInt("VideoVolume", (int)round(newVal)); });
			addWithLabel(_("VIDEO VOLUME"), videoVolume);
		}

		if (Settings::getInstance()->getBool("audio.bgmusic"))
		{
			// Music Volume
			auto musicVolume = std::make_shared<SliderComponent>(mWindow, 0.f, 100.f, 1.f, "%");
			musicVolume->setValue(Settings::getInstance()->getInt("MusicVolume"));
			musicVolume->setOnValueChanged([](const float& newVal) { Settings::getInstance()->setInt("MusicVolume", (int)round(newVal)); });
			addWithLabel(_("MUSIC VOLUME"), musicVolume);
		}

		addSwitch(_("SHOW OVERLAY WHEN VOLUME CHANGES"), "VolumePopup", true);
	}

	addGroup(_("SOUNDS"));

	addSwitch(_("ENABLE NAVIGATION SOUNDS"), "EnableSounds", true, []
		{
			if (Settings::getInstance()->getBool("EnableSounds") && PowerSaver::getMode() == PowerSaver::INSTANT)
			{
				Settings::getInstance()->setPowerSaverMode("default");
				PowerSaver::init();
			}
		});

	auto videoSwitch = addSwitch(_("ENABLE VIDEO PREVIEW AUDIO"), "VideoAudio", true, nullptr, selectDefault == 1);
	// Finish the input event before closing the menu and saving its controls.
	auto refresh = [this](int focus)
	{
		mWindow->postToUiThread([this, focus]
		{
			Window* window = mWindow;
			if (window->peekGui() != this)
				return;
			close();
			window->pushGui(new GuiSoundSettings(window, focus));
		}, this);
	};
	videoSwitch->setOnChangedCallback([refresh] { refresh(1); });

	addGroup(_("MUSIC"));

	auto musicSwitch = addSwitch(_("FRONTEND MUSIC"), "audio.bgmusic", true, []
		{
			if (Settings::getInstance()->getBool("audio.bgmusic"))
				AudioManager::getInstance()->playRandomMusic();
			else
				AudioManager::getInstance()->stopMusic();
		}, selectDefault == 2);

	musicSwitch->setOnChangedCallback([refresh] { refresh(2); });

	if (Settings::getInstance()->getBool("audio.bgmusic"))
	{
		addSwitch(_("DISPLAY SONG TITLES"), "audio.display_titles", true);

		// how long to display the song titles?
		auto titles_time = std::make_shared<SliderComponent>(mWindow, 2.f, 120.f, 2.f, "s");
		titles_time->setValue(Settings::getInstance()->getInt("audio.display_titles_time"));
		addWithLabel(_("SONG TITLE DISPLAY DURATION"), titles_time);
		addSaveFunc([titles_time] {
			Settings::getInstance()->setInt("audio.display_titles_time", (int)Math::round(titles_time->getValue()));
			});

		addSwitch(_("ONLY PLAY SYSTEM-SPECIFIC MUSIC FOLDER"), "audio.persystem", true, [] { AudioManager::getInstance()->changePlaylist(ViewController::get()->getState().getSystem()->getTheme(), true); });
		addSwitch(_("PLAY SYSTEM-SPECIFIC MUSIC"), "audio.thememusics", true, [] { AudioManager::getInstance()->changePlaylist(ViewController::get()->getState().getSystem()->getTheme(), true); });
		addSwitch(_("LOWER MUSIC WHEN PLAYING VIDEO"), "VideoLowersMusic", true);


		auto favoriteSwitch = std::make_shared<SwitchComponent>(mWindow);
		std::string favoritesFile = FavoriteMusicManager::getFavoriteMusicFilePath();
		bool hasFavorites = false;
		if (Utils::FileSystem::exists(favoritesFile))
		{
			auto favorites = FavoriteMusicManager::loadFavoriteSongs(favoritesFile);
			hasFavorites = !favorites.empty();
		}
		bool shouldUseFavorites = Settings::getInstance()->getBool("audio.useFavoriteMusic") && hasFavorites;
		if (Settings::getInstance()->getBool("audio.useFavoriteMusic") && !hasFavorites)
		{
			Settings::getInstance()->setBool("audio.useFavoriteMusic", false);
			Settings::getInstance()->saveFile();
		}
		favoriteSwitch->setState(shouldUseFavorites);
		addWithDescription(_("PLAY ONLY SONGS FROM YOUR FAVORITES PLAYLIST"), "", favoriteSwitch, nullptr);
		addSaveFunc([favoriteSwitch, hasFavorites]()
			{
				bool useFavorite = favoriteSwitch->getState();
				if (useFavorite && !hasFavorites)
				{
					useFavorite = false;
				}
				if (Settings::getInstance()->setBool("audio.useFavoriteMusic", useFavorite))
					AudioManager::getInstance()->playRandomMusic(useFavorite);
			});

		addEntry(_("SELECTION OF FAVORITE SONGS"), true, [this] {
			GuiFavoriteMusicSelector::openSelectFavoriteSongs(mWindow, false, true);
			});
	}
}
