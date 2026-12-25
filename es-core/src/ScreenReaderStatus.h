#pragma once

#include "utils/Platform.h"
#include <memory>

class ScreenReaderStatus
{
public:
	enum Mode
	{
		Silent, State, Battery, Time, TimeAndBattery, All
	};

	ScreenReaderStatus();
	~ScreenReaderStatus();

	bool handleEvent(unsigned int type);
	void update();
	bool waitingForSpeech() const;
	void speakBattery() const;

private:
	void updateBattery();
	std::string describeBattery(const Utils::Platform::BatteryInformation& battery) const;
	std::string describeScreen(bool locked) const;

	class PowerListener;
	std::unique_ptr<PowerListener> mPowerListener;
	Utils::Platform::BatteryInformation mPreviousBattery;
	bool mFullAnnounced = false;
	bool mLowAnnounced = false;
	bool mSuspendPending = false;
	unsigned int mAudioTail = 0;
	unsigned int mSuspendDeadline = 0;
};
