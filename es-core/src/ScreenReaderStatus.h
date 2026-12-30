#pragma once

#include "utils/Platform.h"
#include <array>
#include <cstdint>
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
	enum LegacyBatteryGesture
	{
		Disabled, RightShoulder, DoubleTap, LeftStick, RightStick, AnyBatteryGesture
	};
	enum class DeviceReading
	{
		None, Time, Date, CpuLoad, GpuLoad, Memory, Storage, CpuTemperature, BatteryLevel, AllReadings,
		TimeAndDate, WiFi, Bluetooth, WiFiAndBluetooth, TimeAndBattery
	};
	enum class ShortcutInput
	{
		Chord, DoubleTap, Keyboard
	};
	enum BatteryAlertChannel
	{
		Popup = 1, Voice = 2, Tone = 4, Vibration = 8
	};
	enum class BatteryAlert
	{
		Low, High, Full
	};
	static const char* batteryAlertChannelsKey(BatteryAlert alert);
	static const char* batteryAlertRumbleKey(BatteryAlert alert);
	static int batteryAlertChannels(BatteryAlert alert);
	static RumbleDuration batteryAlertRumble(BatteryAlert alert);
	struct StatusShortcut
	{
		const char* setting;
		const char* button;
		std::string (*label)();
		const char* alternateButton = nullptr;
		ShortcutInput input = ShortcutInput::Chord;
		LegacyBatteryGesture legacyBatteryGesture = Disabled;
	};
	static const std::array<StatusShortcut, 12>& statusShortcuts();
	static DeviceReading deviceReading(const StatusShortcut& shortcut);
	static DeviceReading deviceReading(ShortcutInput input);

	explicit ScreenReaderStatus(Window& window);
	~ScreenReaderStatus();

	bool handleEvent(unsigned int type);
	void update();
	bool waitingForSpeech() const;
	bool shuttingDown() const { return mPowerSpeechPending && mShutdownSpeech; }
	void speakDeviceReading(DeviceReading reading) const;
	static void announceStartup();
	static std::string shutdownMessage(bool restart);
	void setUsageHints(const std::vector<HelpPrompt>& prompts);
	void deferUsageHint();

private:
	void updateBattery();
	void speakControls();
	void speakUsageHint(unsigned int now);
	void sampleCpuLoad();
	void sampleDeviceReadings(unsigned int now);
	std::string describeBattery(const Utils::Platform::BatteryInformation& battery) const;
	std::string describeDeviceReading(DeviceReading reading) const;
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
	unsigned int mHintFocus = 0;
	unsigned int mNextDeviceSample = 0;
	uint64_t mCpuTotal = 0;
	uint64_t mCpuIdle = 0;
	int mCpuPercent = -1;
	int mGpuPercent = -1;
};
