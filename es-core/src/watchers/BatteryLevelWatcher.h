#pragma once

#include "WatchersManager.h"
#include "utils/Platform.h"

class BatteryLevelWatcher : public IWatcher
{
public:
	Utils::Platform::BatteryInformation getBatteryInfo() const;
#if defined(KNULLI) && defined(_ENABLE_TTS_)
	BatteryLevelWatcher();
	static uint32_t readerEventType();
#endif

protected:
	bool enabled() override { return true; };

	int  initialUpdateTime() override { return 0; }		// Immediate
	int  updateTime() override { return 5 * 1000; }		// 5 seconds

	bool check() override;

private:
	Utils::Platform::BatteryInformation mBatteryInfo;	
	mutable std::mutex mBatteryMutex;
};
