#include "BatteryLevelWatcher.h"
#if defined(KNULLI) && defined(_ENABLE_TTS_)
#include <SDL_events.h>

BatteryLevelWatcher::BatteryLevelWatcher()
{
	readerEventType();
}

uint32_t BatteryLevelWatcher::readerEventType()
{
	static const auto event = SDL_RegisterEvents(1);
	return event;
}
#endif

Utils::Platform::BatteryInformation BatteryLevelWatcher::getBatteryInfo() const
{
	std::lock_guard<std::mutex> lock(mBatteryMutex);
	return mBatteryInfo;
}

bool BatteryLevelWatcher::check()
{
	auto batteryInfo = Utils::Platform::queryBatteryInformation();
	bool changed;
	{
		std::lock_guard<std::mutex> lock(mBatteryMutex);
		changed = batteryInfo.hasBattery != mBatteryInfo.hasBattery || batteryInfo.isCharging != mBatteryInfo.isCharging ||
			batteryInfo.level != mBatteryInfo.level || batteryInfo.powerKnown != mBatteryInfo.powerKnown ||
			batteryInfo.powerConnected != mBatteryInfo.powerConnected || batteryInfo.isFull != mBatteryInfo.isFull ||
			batteryInfo.levelKnown != mBatteryInfo.levelKnown;
		mBatteryInfo = batteryInfo;
	}
#if defined(KNULLI) && defined(_ENABLE_TTS_)
	if (changed && readerEventType() != static_cast<uint32_t>(-1))
	{
		SDL_Event event{};
		event.type = readerEventType();
		SDL_PushEvent(&event);
	}
#endif
	return changed;
}
