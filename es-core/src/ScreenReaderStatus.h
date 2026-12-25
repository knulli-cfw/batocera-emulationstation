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
	enum AlertStyle
	{
		Voice, Signal, SignalAndVoice
	};

	ScreenReaderStatus();
	~ScreenReaderStatus();

	bool handleEvent(unsigned int type);
	void update();
	bool waitingForSpeech() const;
	void speakBattery() const;

private:
	void updateBattery();
	void speakControls();
	std::string describeBattery(const Utils::Platform::BatteryInformation& battery) const;
	std::string describeScreen(bool locked) const;

	class PowerListener;
	std::unique_ptr<PowerListener> mPowerListener;
	Utils::Platform::BatteryInformation mPreviousBattery;
	bool mFullAnnounced = false;
	bool mLowAnnounced = false;
	bool mHighAnnounced = false;
	int mHighThreshold = -1;
	bool mSuspendPending = false;
	unsigned int mAudioTail = 0;
	unsigned int mSuspendDeadline = 0;
	unsigned int mControlsDeadline = 0;
	int mPendingVolume = -1;
	int mPendingBrightness = -1;
	int mLastSpokenVolume = -1;
	int mLastSpokenBrightness = -1;
	unsigned int mLastControlSpeech = 0;
};
