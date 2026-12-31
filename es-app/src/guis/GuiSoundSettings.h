#pragma once

#include "GuiSettings.h"

class Window;

class GuiSoundSettings : public GuiSettings
{
public:
	GuiSoundSettings(Window* window, int selectDefault = 0);
};
