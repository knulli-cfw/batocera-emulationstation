#pragma once

#include "utils/Platform.h"
#include <memory>
#include <vector>

class Window;
struct HelpPrompt;

class ScreenReaderStatus
{
public:
	enum Mode
	{
		Silent, State, Battery, Time, TimeAndBattery, All
	};
	enum RumbleDuration
	{
		Short, Medium, Long
	};
	enum BatteryGesture
	{
		Disabled, RightShoulder, DoubleTap, LeftStick, RightStick
	};

	explicit ScreenReaderStatus(Window& window);
	~ScreenReaderStatus();

	bool handleEvent(unsigned int type);
	void update();
	bool waitingForSpeech() const;
	bool shuttingDown() const { return mPowerSpeechPending && mShutdownSpeech; }
	void speakBattery() const;
	static BatteryGesture batteryGesture();
	static void announceStartup();
	static std::string shutdownMessage(bool restart);
	void setUsageHints(const std::vector<HelpPrompt>& prompts);
	void deferUsageHint();

private:
	void updateBattery();
	void speakControls();
	void speakUsageHint(unsigned int now);
	std::string describeBattery(const Utils::Platform::BatteryInformation& battery) const;
	std::string describeScreen(bool locked) const;

	class PowerListener;
	Window& mWindow;
	std::unique_ptr<PowerListener> mPowerListener;
	Utils::Platform::BatteryInformation mPreviousBattery;
	bool mFullAnnounced = false;
	bool mLowAnnounced = false;
	bool mHighAnnounced = false;
	int mHighThreshold = -1;
	bool mPowerSpeechPending = false;
	bool mShutdownSpeech = false;
	unsigned int mAudioTail = 0;
	unsigned int mPowerSpeechDeadline = 0;
	unsigned int mControlsDeadline = 0;
	int mPendingVolume = -1;
	int mPendingBrightness = -1;
	int mLastSpokenVolume = -1;
	int mLastSpokenBrightness = -1;
	unsigned int mLastControlSpeech = 0;
	std::string mUsageHint;
	unsigned int mHintDeadline = 0;
};
