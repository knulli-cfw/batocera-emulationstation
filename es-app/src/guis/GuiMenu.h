#pragma once
#ifndef ES_APP_GUIS_GUI_MENU_H
#define ES_APP_GUIS_GUI_MENU_H

#include "components/MenuComponent.h"
#include "GuiComponent.h"
#include "guis/GuiSettings.h"
#include "components/OptionListComponent.h"
#include <SystemData.h>
#include "KeyboardMapping.h"
#include "utils/VectorEx.h"

class GuiMenu : public GuiComponent
{
public:
	bool closeForScreenSaver() override { delete this; return true; }
        GuiMenu(Window* window, bool animate = true);

        bool input(InputConfig* config, Input input) override;        
        std::vector<HelpPrompt> getHelpPrompts() override;      
        static void openQuitMenu_static(Window *window, bool quickAccessMenu = false, bool animate = true);


        static void openThemeConfiguration(Window* mWindow, GuiComponent* s, std::shared_ptr<OptionListComponent<std::string>> theme_set, const std::string systemTheme = "");

        static void updateGameLists(Window* window, bool confirm = true);

private:
        void addEntry(const std::string& name, bool add_arrow, const std::function<void()>& func, const std::string iconName = "");
        void addVersionInfo();
        void openCollectionSystemSettings();
        void openConfigInput(); 
        void openScraperSettings();
        void openSoundSettings(int selectDefault = 0);
        void openUISettings();
        void openUpdatesSettings(bool selectTorrentService = false);
        
        void openSystemSettings();
        void openGamesSettings();       
        void openNetworkSettings(bool selectWifiEnable = false);        
#if !WIN32
        void openWifiNetworks(int cursorIndex = 0);
        void openWifiNetwork(const std::string& slot, const std::function<void()>& onClose);
#endif
        void openQuitMenu();
        void openSystemInformations();
        void openServicesSettings();
        void openMultiScreensSettings();
        void openDmdSettings();
        void openDeveloperSettings();
        void openDeviceSettings();
        void openClockSettings();
        void openFormatDriveSettings();
        void exitKidMode();

#ifdef BATOCERA
        void openUnmountDriveSettings();
#endif

        // windows
        void openEmulatorSettings();
        void openSystemEmulatorSettings(SystemData* system);

        static void openWifiSettings(Window* win, std::string title, std::string data, const std::function<void(std::string)>& onsave);

        MenuComponent mMenu;
        std::shared_ptr<TextComponent> mVersion;

	bool checkNetwork();


public:

	virtual bool hitTest(int x, int y, Transform4x4f& parentTransform, std::vector<GuiComponent*>* pResult = nullptr) override;
	virtual bool onMouseClick(int button, bool pressed, int x, int y);
};

#endif // ES_APP_GUIS_GUI_MENU_H
