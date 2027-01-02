#pragma once

#include "GuiComponent.h"
#include "components/MenuComponent.h"
#include "ApiSystem.h"
#include "ContentInstaller.h"

template<typename T>
class OptionListComponent;

class GuiBezelInstaller : public GuiComponent, IContentInstalledNotify
{
public:
	GuiBezelInstaller(Window* window);
	~GuiBezelInstaller();

	bool input(InputConfig* config, Input input) override;
	void update(int deltaTime) override;

	virtual std::vector<HelpPrompt> getHelpPrompts() override;

	void OnContentInstalled(int contentType, std::string contentName, bool success) override;
private:
	void processBezel(BatoceraBezel name);
	
	void loadBezelsAsync();
	void loadList();

	void centerWindow();

	int			  mReloadList;
	MenuComponent mMenu;	

	std::vector<BatoceraBezel> mBezels;
};
