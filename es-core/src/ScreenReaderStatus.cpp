#include "ScreenReaderStatus.h"

#if defined(KNULLI) && defined(_ENABLE_TTS_) && defined(__linux__)
#include "AudioManager.h"
#include "HelpPrompt.h"
#include "InputConfig.h"
#include "LocaleES.h"
#include "Log.h"
#include "Settings.h"
#include "SystemConf.h"
#include "TextToSpeech.h"
#include "Window.h"
#include "utils/FileSystemUtil.h"
#include "utils/StringUtil.h"
#include "watchers/BatteryLevelWatcher.h"
#include <SDL.h>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <mntent.h>
#include <mutex>
#include <numeric>
#include <poll.h>
#include <sstream>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

class ScreenReaderStatus::PowerListener
{
public:
	struct Events
	{
		char power = 0;
		int volume = -1;
		int brightness = -1;
	};

	PowerListener()
	{
		mEventType = SDL_RegisterEvents(1);
		mWake = eventfd(0, EFD_CLOEXEC);
		mSocket = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
		if (mWake < 0 || mSocket < 0 || mEventType == static_cast<unsigned int>(-1))
			return;

		sockaddr_un address{};
		address.sun_family = AF_UNIX;
		std::strcpy(address.sun_path, path());
		unlink(path());
		if (bind(mSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
		{
			LOG(LogWarning) << "TTS: could not bind the system power listener";
			return;
		}
		mBound = true;
		chmod(path(), 0600);
		mThread = std::thread(&PowerListener::run, this);
	}

	~PowerListener()
	{
		if (mThread.joinable())
		{
			const uint64_t stop = 1;
			while (write(mWake, &stop, sizeof(stop)) < 0 && errno == EINTR)
			{
			}
			mThread.join();
		}
		if (mBound)
			unlink(path());
		if (mSocket >= 0)
			close(mSocket);
		if (mWake >= 0)
			close(mWake);
	}

	bool matches(unsigned int type) const { return mBound && mEventType == type; }

	Events takeEvents()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		const auto events = mPending;
		mPending = {};
		return events;
	}

	void readyForPowerAction()
	{
		std::lock_guard<std::mutex> lock(mMutex);
		if (mClientLength)
		{
			const char done = 'D';
			sendto(mSocket, &done, sizeof(done), MSG_DONTWAIT, reinterpret_cast<const sockaddr*>(&mClient), mClientLength);
			mClientLength = 0;
		}
	}

private:
	static const char* path() { return "/var/run/knulli-reader-power.sock"; }

	void run()
	{
		pollfd events[] = {{mWake, POLLIN, 0}, {mSocket, POLLIN, 0}};
		for (;;)
		{
			if (poll(events, 2, -1) < 0)
			{
				if (errno == EINTR)
					continue;
				break;
			}
			if (events[0].revents || !(events[1].revents & POLLIN))
				break;

			sockaddr_un sender{};
			socklen_t length = sizeof(sender);
			char message[4];
			const auto size = recvfrom(mSocket, message, sizeof(message), MSG_TRUNC,
				reinterpret_cast<sockaddr*>(&sender), &length);
			if (size < 1 || size > static_cast<ssize_t>(sizeof(message)))
				continue;
			const auto command = message[0];
			{
				std::lock_guard<std::mutex> lock(mMutex);
				if (size == 1 && (command == 'L' || command == 'U' || command == 'Q' || command == 'R'))
				{
					mPending.power = command;
					mClient = sender;
					mClientLength = command == 'U' ? 0 : length;
				}
				else if (size >= 2 && (command == 'V' || command == 'B'))
				{
					int percent = 0;
					bool valid = true;
					for (ssize_t i = 1; i < size; ++i)
					{
						if (message[i] < '0' || message[i] > '9')
						{
							valid = false;
							break;
						}
						percent = percent * 10 + message[i] - '0';
					}
					if (!valid || percent > (command == 'V' ? 200 : 100))
						continue;
					(command == 'V' ? mPending.volume : mPending.brightness) = percent;
				}
				else
					continue;
			}
			SDL_Event event{};
			event.type = mEventType;
			SDL_PushEvent(&event);
		}
	}

	bool mBound = false;
	int mWake = -1;
	int mSocket = -1;
	unsigned int mEventType = 0;
	std::thread mThread;
	std::mutex mMutex;
	Events mPending;
	sockaddr_un mClient{};
	socklen_t mClientLength = 0;
};

static Utils::Platform::BatteryInformation currentBattery(bool readIfUnknown = false)
{
	auto watcher = WatchersManager::GetComponent<BatteryLevelWatcher>();
	const auto battery = watcher ? watcher->getBatteryInfo() : Utils::Platform::BatteryInformation{};
	return readIfUnknown && !battery.levelKnown ? Utils::Platform::queryBatteryInformation() : battery;
}

ScreenReaderStatus::ScreenReaderStatus(Window& window) : mWindow(window), mPowerListener(new PowerListener) {}
ScreenReaderStatus::~ScreenReaderStatus() = default;

const std::array<ScreenReaderStatus::StatusShortcut, 12>& ScreenReaderStatus::statusShortcuts()
{
	static const std::array<StatusShortcut, 12> shortcuts = {{
		{"TTSStatusFDoubleTap", nullptr, [] { return _("PRESS F TWICE"); }, nullptr, ShortcutInput::DoubleTap, DoubleTap},
		{"TTSStatusFLeftShoulder", "pageup", [] { return std::string("L1"); }, "l"},
		{"TTSStatusFRightShoulder", "pagedown", [] { return std::string("R1"); }, "r", ShortcutInput::Chord, RightShoulder},
		{"TTSStatusFLeftTrigger", "l2", [] { return std::string("L2"); }},
		{"TTSStatusFRightTrigger", "r2", [] { return std::string("R2"); }},
		{"TTSStatusFLeftStick", "l3", [] { return std::string("L3"); }, nullptr, ShortcutInput::Chord, LeftStick},
		{"TTSStatusFRightStick", "r3", [] { return std::string("R3"); }, nullptr, ShortcutInput::Chord, RightStick},
		{"TTSStatusFUp", "up", [] { return _("Up"); }},
		{"TTSStatusFDown", "down", [] { return _("Down"); }},
		{"TTSStatusFLeft", "left", [] { return _("Left"); }},
		{"TTSStatusFRight", "right", [] { return _("Right"); }},
		{"TTSStatusF6", nullptr, [] { return _("F6 ON USB KEYBOARD"); }, nullptr, ShortcutInput::Keyboard, AnyBatteryGesture}
	}};
	return shortcuts;
}

ScreenReaderStatus::DeviceReading ScreenReaderStatus::deviceReading(const StatusShortcut& shortcut)
{
	const auto settings = Settings::getInstance();
	const int reading = settings->getInt(shortcut.setting);
	if (reading >= static_cast<int>(DeviceReading::None) && reading <= static_cast<int>(DeviceReading::TimeAndBattery))
		return static_cast<DeviceReading>(reading);
	// Unset bindings inherit the old battery gesture without rewriting the profile.
	if (reading == -1 && shortcut.legacyBatteryGesture != Disabled)
	{
		int legacy = settings->getInt("TTSBatteryGesture");
		if (legacy < Disabled || legacy > RightStick)
			legacy = settings->getBool("TTSBatteryShortcut") ? RightShoulder : Disabled;
		if (legacy != Disabled && (legacy == shortcut.legacyBatteryGesture || shortcut.legacyBatteryGesture == AnyBatteryGesture))
			return DeviceReading::BatteryLevel;
	}
	return DeviceReading::None;
}

ScreenReaderStatus::DeviceReading ScreenReaderStatus::deviceReading(ShortcutInput input)
{
	for (const auto& shortcut : statusShortcuts())
		if (shortcut.input == input)
			return deviceReading(shortcut);
	return DeviceReading::None;
}

const char* ScreenReaderStatus::batteryAlertChannelsKey(BatteryAlert alert)
{
	if (alert == BatteryAlert::Full)
		return "TTSFullBatteryAlertChannels";
	return alert == BatteryAlert::High ? "TTSHighBatteryAlertChannels" : "TTSLowBatteryAlertChannels";
}

const char* ScreenReaderStatus::batteryAlertRumbleKey(BatteryAlert alert)
{
	if (alert == BatteryAlert::Full)
		return "TTSFullBatteryRumbleDuration";
	return alert == BatteryAlert::High ? "TTSHighBatteryRumbleDuration" : "TTSLowBatteryRumbleDuration";
}

int ScreenReaderStatus::batteryAlertChannels(BatteryAlert alert)
{
	const auto settings = Settings::getInstance();
	const int configured = settings->getInt(batteryAlertChannelsKey(alert));
	if (configured >= 0 && configured <= (Popup | Voice | Tone | Vibration))
		return configured;
	if (alert == BatteryAlert::Full)
		return Voice;
	return (settings->getBool("TTSBatteryAlertVisual") ? Popup : 0) |
		(settings->getBool("TTSBatteryAlertVoice") ? Voice : 0) |
		(settings->getBool("TTSBatteryAlertSound") ? Tone : 0) |
		(settings->getBool("TTSBatteryAlertRumble") ? Vibration : 0);
}

ScreenReaderStatus::RumbleDuration ScreenReaderStatus::batteryAlertRumble(BatteryAlert alert)
{
	const auto settings = Settings::getInstance();
	int duration = settings->getInt(batteryAlertRumbleKey(alert));
	if (alert != BatteryAlert::Full && (duration < Short || duration > Long))
		duration = settings->getInt("TTSBatteryRumbleDuration");
	return duration >= Short && duration <= Long ? static_cast<RumbleDuration>(duration) : Medium;
}

void ScreenReaderStatus::announceStartup()
{
	// /var/run is cleared at boot. An EmulationStation restart is not a new boot.
	const int marker = open("/var/run/knulli-reader-started", O_CREAT | O_EXCL | O_CLOEXEC | O_WRONLY, 0600);
	if (marker >= 0)
		close(marker);
	else if (errno == EEXIST)
		return;

	auto reader = TextToSpeech::getInstance();
	if (reader->isEnabled() && AudioManager::isInitialized() && Settings::getInstance()->getBool("TTSStartupAnnouncement"))
		reader->say(_("KNULLI is ready"), true);
}

std::string ScreenReaderStatus::shutdownMessage(bool restart)
{
	if (!TextToSpeech::getInstance()->isEnabled() || !AudioManager::isInitialized() ||
		!Settings::getInstance()->getBool("TTSShutdownAnnouncement"))
		return {};
	return restart ? _("Restarting KNULLI") : _("Shutting down KNULLI");
}

bool ScreenReaderStatus::handleEvent(unsigned int type)
{
	if (type == BatteryLevelWatcher::readerEventType())
	{
		if (!shuttingDown())
			updateBattery();
		return true;
	}
	if (!mPowerListener->matches(type))
		return false;

	const auto events = mPowerListener->takeEvents();
	const auto event = events.power;
	if (!event && !mPowerSpeechPending && (events.volume >= 0 || events.brightness >= 0))
	{
		if (events.volume >= 0)
			mPendingVolume = events.volume;
		if (events.brightness >= 0)
			mPendingBrightness = events.brightness;
		mControlsDeadline = SDL_GetTicks() + 85;
	}
	if (!event)
		return true;
	mControlsDeadline = 0;
	mHintDeadline = 0;
	mPendingVolume = mPendingBrightness = -1;
	auto reader = TextToSpeech::getInstance();
	mShutdownSpeech = event == 'Q' || event == 'R';
	const auto description = mShutdownSpeech ? shutdownMessage(event == 'R') :
		reader->isEnabled() && AudioManager::isInitialized() ? describeScreen(event == 'L') : "";
	if (!description.empty())
		reader->say(description);

	const bool waitForAudio = event != 'U';
	mPowerSpeechPending = waitForAudio && !description.empty();
	mAudioTail = 0;
	mPowerSpeechDeadline = SDL_GetTicks() + (mShutdownSpeech ? 4000 : 9300);
	if (waitForAudio && !mPowerSpeechPending)
		mPowerListener->readyForPowerAction();
	return true;
}

void ScreenReaderStatus::update()
{
	const auto now = SDL_GetTicks();
	if (TextToSpeech::getInstance()->isEnabled() && SDL_TICKS_PASSED(now, mNextDeviceSample))
		sampleDeviceReadings(now);
	if (mControlsDeadline && SDL_TICKS_PASSED(now, mControlsDeadline))
		speakControls();

	if (!mPowerSpeechPending)
	{
		speakUsageHint(now);
		return;
	}

	if (!TextToSpeech::getInstance()->isIdle())
		mAudioTail = 0;
	else if (!mAudioTail)
		mAudioTail = now + 85;

	if ((mAudioTail && SDL_TICKS_PASSED(now, mAudioTail)) || SDL_TICKS_PASSED(now, mPowerSpeechDeadline))
	{
		mPowerSpeechPending = false;
		mPowerListener->readyForPowerAction();
	}
}

bool ScreenReaderStatus::waitingForSpeech() const
{
	return mPowerSpeechPending || mControlsDeadline || mHintDeadline;
}

static std::string spokenButton(const std::string& button)
{
	const auto name = InputConfig::buttonDisplayName(button);
	if (name == "EAST")
		return "A";
	if (name == "SOUTH")
		return "B";
	return Utils::String::toUpper(name);
}

void ScreenReaderStatus::setUsageHints(const std::vector<HelpPrompt>& prompts)
{
	const HelpPrompt* primary = nullptr;
	const HelpPrompt* back = nullptr;
	const HelpPrompt* hold = nullptr;
	bool canAdjust = false;
	for (const auto& prompt : prompts)
	{
		if (!primary && prompt.first == BUTTON_OK)
			primary = &prompt;
		if (!back && prompt.first == BUTTON_BACK)
			back = &prompt;
		if (!hold && !prompt.holdAction.empty())
			hold = &prompt;
		if (prompt.first == "left/right" && prompt.second == _("CHANGE"))
			canAdjust = true;
	}

	std::string hint;
	if (primary)
	{
		const auto button = spokenButton(primary->first);
		if (!primary->pressAction.empty())
			hint = Utils::String::format(_("Press %s to %s").c_str(), button.c_str(), primary->pressAction.c_str());
		else if (primary->second == _("SELECT") || primary->second == _("OK"))
			hint = Utils::String::format(_("Press %s to activate").c_str(), button.c_str());
		else
			hint = Utils::String::format(_("Press %s. %s").c_str(), button.c_str(), primary->second.c_str());
	}
	else if (canAdjust)
		hint = _("Use Left and Right to change the value");
	else if (back)
		hint = Utils::String::format(_("Press %s. %s").c_str(), spokenButton(back->first).c_str(), back->second.c_str());

	if (hold)
	{
		if (!hint.empty())
			hint += ". ";
		hint += Utils::String::format(_("Hold %s to %s").c_str(), spokenButton(hold->first).c_str(), hold->holdAction.c_str());
	}

	if (hint == mUsageHint)
		return;
	mUsageHint = std::move(hint);
	mHintDeadline = mUsageHint.empty() ? 0 : SDL_GetTicks() + 850;
}

void ScreenReaderStatus::deferUsageHint()
{
	if (mHintDeadline)
		mHintDeadline = SDL_GetTicks() + 850;
}

void ScreenReaderStatus::speakUsageHint(unsigned int now)
{
	const auto reader = TextToSpeech::getInstance();
	const auto focus = reader->focusRevision();
	const bool changedFocus = mHintFocus != focus;
	mHintFocus = focus;
	if (!reader->isEnabled() || !Settings::getInstance()->getBool("TTSUsageHints"))
	{
		mHintDeadline = 0;
		return;
	}
	if (mUsageHint.empty())
		return;
	if (changedFocus)
		mHintDeadline = now + 850;
	if (mHintDeadline && AudioManager::isInitialized() && SDL_TICKS_PASSED(now, mHintDeadline) && reader->isIdle())
	{
		mHintDeadline = 0;
		reader->say(mUsageHint, true);
	}
}

void ScreenReaderStatus::speakControls()
{
	const auto settings = Settings::getInstance();
	const auto now = SDL_GetTicks();
	const bool recent = now - mLastControlSpeech < 250;
	std::vector<std::string> parts;
	const auto reader = TextToSpeech::getInstance();
	if (reader->isEnabled() && AudioManager::isInitialized())
	{
		if (mPendingVolume >= 0 && (!recent || mPendingVolume != mLastSpokenVolume) &&
			settings->getBool("TTSVolumeAnnouncements"))
		{
			parts.push_back(Utils::String::format(_("Volume %d percent").c_str(), mPendingVolume));
			mLastSpokenVolume = mPendingVolume;
		}
		if (mPendingBrightness >= 0 && (!recent || mPendingBrightness != mLastSpokenBrightness) &&
			settings->getBool("TTSBrightnessAnnouncements"))
		{
			parts.push_back(Utils::String::format(_("Brightness %d percent").c_str(), mPendingBrightness));
			mLastSpokenBrightness = mPendingBrightness;
		}
		if (!parts.empty())
		{
			mLastControlSpeech = now;
			reader->say(Utils::String::join(parts, ". "));
		}
	}
	mControlsDeadline = 0;
	mPendingVolume = mPendingBrightness = -1;
}

std::string ScreenReaderStatus::describeBattery(const Utils::Platform::BatteryInformation& battery) const
{
	if (!battery.hasBattery || !battery.levelKnown)
		return _("Battery level unavailable");
	return Utils::String::format(_("Battery %d percent").c_str(), battery.level);
}

void ScreenReaderStatus::sampleCpuLoad()
{
	std::ifstream stats("/proc/stat");
	std::string name;
	std::array<uint64_t, 8> ticks{};
	if (!(stats >> name) || name != "cpu")
	{
		mCpuPercent = -1;
		return;
	}
	for (auto& value : ticks)
	{
		if (!(stats >> value))
		{
			mCpuPercent = -1;
			return;
		}
	}
	const auto total = std::accumulate(ticks.begin(), ticks.end(), uint64_t{0});
	const auto idle = ticks[3] + ticks[4];
	if (mCpuTotal && total > mCpuTotal && idle >= mCpuIdle && idle - mCpuIdle <= total - mCpuTotal)
		mCpuPercent = 100 - static_cast<int>((idle - mCpuIdle) * 100 / (total - mCpuTotal));
	mCpuTotal = total;
	mCpuIdle = idle;
}

static int readMemoryLoad()
{
	std::ifstream memory("/proc/meminfo");
	uint64_t total = 0;
	std::string key;
	while (memory >> key)
	{
		if (key == "MemTotal:")
			memory >> total;
		else if (key == "MemAvailable:")
		{
			uint64_t available;
			if (memory >> available && total && available <= total)
				return static_cast<int>((total - available) * 100 / total);
			return -1;
		}
		memory.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
	}
	return -1;
}

static int readPercent(const std::string& path)
{
	int value;
	std::ifstream source(path);
	return source >> value && value >= 0 && value <= 100 ? value : -1;
}

static int readGpuLoad()
{
	for (const auto& device : Utils::FileSystem::getDirContent("/sys/class/drm"))
	{
		const int value = readPercent(device + "/device/gpu_busy_percent");
		if (value >= 0)
			return value;
	}
	for (const auto& device : Utils::FileSystem::getDirContent("/sys/class/devfreq"))
	{
		if (device.find("gpu") == std::string::npos && device.find("mali") == std::string::npos)
			continue;
		const int value = readPercent(device + "/load");
		if (value >= 0)
			return value;
	}
	const int utilization = readPercent("/sys/class/misc/mali0/device/utilization");
	if (utilization >= 0)
		return utilization;

	// Scarab's legacy H700 Mali driver reports busy time since the previous read here.
	std::ifstream sunxi("/sys/kernel/debug/sunxi_gpu/dump");
	std::string line;
	const std::string prefix = "Utilisation from last show:";
	while (std::getline(sunxi, line))
	{
		if (line.compare(0, prefix.size(), prefix) != 0)
			continue;
		int value;
		char suffix;
		std::istringstream reading(line.substr(prefix.size()));
		if (reading >> value >> suffix && suffix == '%' && value >= 0 && value <= 100)
			return value;
	}
	return -1;
}

void ScreenReaderStatus::sampleDeviceReadings(unsigned int now)
{
	mNextDeviceSample = now + 1000;
	bool cpu = false;
	bool gpu = false;
	for (const auto& shortcut : statusShortcuts())
	{
		const auto binding = deviceReading(shortcut);
		cpu |= binding == DeviceReading::CpuLoad || binding == DeviceReading::AllReadings;
		gpu |= binding == DeviceReading::GpuLoad || binding == DeviceReading::AllReadings;
	}
	if (cpu)
		sampleCpuLoad();
	else
	{
		mCpuTotal = mCpuIdle = 0;
		mCpuPercent = -1;
	}
	mGpuPercent = gpu ? readGpuLoad() : -1;
}

static std::string cpuTemperature()
{
	for (const auto& zone : Utils::FileSystem::getDirContent("/sys/class/thermal"))
	{
		std::ifstream type(zone + "/type");
		std::string name;
		if (!(type >> name) || (name.find("cpu") == std::string::npos && name != "x86_pkg_temp"))
			continue;
		std::ifstream temperature(zone + "/temp");
		int milliCelsius;
		if (temperature >> milliCelsius && milliCelsius >= -50000 && milliCelsius <= 150000)
			return Utils::String::format(_("CPU temperature %d degrees Celsius").c_str(), milliCelsius / 1000);
	}
	return _("CPU temperature unavailable");
}

static std::string storageUsage()
{
	std::vector<std::string> parts;
	auto mounts = setmntent("/proc/self/mounts", "r");
	if (mounts)
	{
		mntent entry{};
		char buffer[4096];
		while (const auto* mount = getmntent_r(mounts, &entry, buffer, sizeof(buffer)))
		{
			const std::string path(mount->mnt_dir);
			if (path != "/userdata" && path != "/boot" && path.compare(0, 7, "/media/") != 0)
				continue;
			// Network and virtual file systems can block or report unrelated capacity.
			if (std::strncmp(mount->mnt_fsname, "/dev/", 5) != 0)
				continue;
			struct statvfs space{};
			if (statvfs(path.c_str(), &space) != 0 || !space.f_blocks || space.f_bfree > space.f_blocks)
				continue;
			const auto used = static_cast<int>((space.f_blocks - space.f_bfree) * 100.0 / space.f_blocks + 0.5);
			const auto label = path == "/userdata" ? _("Games and user data") :
				path == "/boot" ? _("Boot partition") : path.substr(7);
			parts.push_back(Utils::String::format(_("%s, %d percent used").c_str(), label.c_str(), used));
		}
		endmntent(mounts);
	}
	return parts.empty() ? _("Local storage usage unavailable") : Utils::String::join(parts, ". ");
}

static std::string describeClock(bool date, time_t now = time(nullptr))
{
	tm local{};
	// TRANSLATION: strftime format for the spoken date. Keep the percent codes.
	const auto pattern = date ? _("%A, %d %B %Y") : Settings::ClockMode12() ? "%I:%M %p" : "%H:%M";
	char formatted[128];
	if (!localtime_r(&now, &local) || local.tm_year < 100 || !strftime(formatted, sizeof(formatted), pattern.c_str(), &local))
		return date ? _("Date unavailable") : _("Time unavailable");
	return Utils::String::format((date ? _("Date %s") : _("Time %s")).c_str(), formatted);
}

static std::string describeWiFi()
{
	if (!SystemConf::getInstance()->getBool("wifi.enabled"))
		return _("Wi-Fi off");

	bool connectionKnown = false;
	for (const auto& interface : Utils::FileSystem::getDirContent("/sys/class/net"))
	{
		if (!Utils::FileSystem::exists(interface + "/wireless") && !Utils::FileSystem::exists(interface + "/phy80211"))
			continue;
		std::ifstream carrier(interface + "/carrier");
		int connected;
		if (carrier >> connected)
		{
			if (connected == 1)
				return _("Wi-Fi connected");
			connectionKnown |= connected == 0;
		}
		else
		{
			std::ifstream operstate(interface + "/operstate");
			std::string state;
			if (operstate >> state)
				connectionKnown |= state == "down" || state == "dormant" || state == "lowerlayerdown";
		}
	}
	return connectionKnown ? _("Wi-Fi on, not connected") : _("Wi-Fi on, connection status unavailable");
}

static std::string describeBluetooth()
{
	return SystemConf::getInstance()->getBool("controllers.bluetooth.enabled") ? _("Bluetooth on") : _("Bluetooth off");
}

void ScreenReaderStatus::speakDeviceReading(DeviceReading reading) const
{
	TextToSpeech::getInstance()->say(describeDeviceReading(reading));
}

std::string ScreenReaderStatus::describeDeviceReading(DeviceReading reading) const
{
	const auto percent = [](int value, const std::string& format, const std::string& unavailable)
	{
		return value < 0 ? unavailable : Utils::String::format(format.c_str(), value);
	};
	switch (reading)
	{
	case DeviceReading::None: return {};
	case DeviceReading::Time: return describeClock(false);
	case DeviceReading::Date: return describeClock(true);
	case DeviceReading::TimeAndDate:
	{
		const auto now = time(nullptr);
		return describeClock(false, now) + ". " + describeClock(true, now);
	}
	case DeviceReading::WiFi: return describeWiFi();
	case DeviceReading::Bluetooth: return describeBluetooth();
	case DeviceReading::WiFiAndBluetooth: return describeWiFi() + ". " + describeBluetooth();
	case DeviceReading::TimeAndBattery: return describeClock(false) + ". " + describeBattery(currentBattery(true));
	case DeviceReading::CpuLoad: return percent(mCpuPercent, _("CPU load %d percent"), _("CPU load unavailable"));
	case DeviceReading::GpuLoad: return percent(mGpuPercent, _("GPU load %d percent"), _("GPU load unavailable"));
	case DeviceReading::Memory: return percent(readMemoryLoad(), _("RAM usage %d percent"), _("RAM usage unavailable"));
	case DeviceReading::Storage: return storageUsage();
	case DeviceReading::CpuTemperature: return cpuTemperature();
	case DeviceReading::BatteryLevel: return describeBattery(currentBattery(true));
	case DeviceReading::AllReadings:
	{
		std::vector<std::string> parts;
		for (const auto part : {DeviceReading::TimeAndDate, DeviceReading::BatteryLevel, DeviceReading::WiFiAndBluetooth,
			DeviceReading::CpuLoad, DeviceReading::GpuLoad, DeviceReading::Memory, DeviceReading::Storage, DeviceReading::CpuTemperature})
			parts.push_back(describeDeviceReading(part));
		return Utils::String::join(parts, ". ");
	}
	}
	return {};
}

std::string ScreenReaderStatus::describeScreen(bool locked) const
{
	const int mode = Settings::getInstance()->getInt(locked ? "TTSScreenLock" : "TTSScreenUnlock");
	std::vector<std::string> parts;
	if (mode == State || mode == All)
		parts.push_back(locked ? _("Screen locked") : _("Screen unlocked"));
	if (mode == Time || mode == TimeAndBattery || mode == All)
	{
		parts.push_back(describeClock(false));
	}
	if (mode == Battery || mode == TimeAndBattery || mode == All)
		parts.push_back(describeBattery(currentBattery(true)));
	return Utils::String::join(parts, ". ");
}

void ScreenReaderStatus::updateBattery()
{
	const auto battery = currentBattery();
	if (!battery.hasBattery)
		return;

	const auto settings = Settings::getInstance();
	const bool chargeChanged = mPreviousBattery.hasBattery && battery.powerKnown && mPreviousBattery.powerKnown &&
		battery.powerConnected != mPreviousBattery.powerConnected;
	const bool full = battery.powerConnected && (battery.levelKnown ? battery.level == 100 : battery.isFull);
	const int threshold = settings->getInt("TTSLowBattery");
	const bool low = threshold > 0 && battery.levelKnown && !battery.isCharging &&
		!battery.powerConnected && battery.level <= threshold;
	const auto highThreshold = settings->getInt("TTSHighBattery");
	if (mHighThreshold != highThreshold || (battery.powerKnown && !battery.powerConnected))
		mHighAnnounced = false;
	mHighThreshold = highThreshold;
	const bool high = highThreshold > 0 && battery.powerConnected && battery.levelKnown && battery.level >= highThreshold;
	const bool newlyHigh = high && !mHighAnnounced &&
		mPreviousBattery.levelKnown && mPreviousBattery.level < highThreshold;
	const bool newlyFull = full && !mFullAnnounced && mPreviousBattery.hasBattery;
	const bool newlyLow = low && !mLowAnnounced;
	mPreviousBattery = battery;

	const auto thresholdAlert = newlyHigh ? BatteryAlert::High : BatteryAlert::Low;
	const int channels = newlyLow || newlyHigh ? batteryAlertChannels(thresholdAlert) : 0;
	const int fullChannels = newlyFull && settings->getBool("TTSFullBatteryAlert") ? batteryAlertChannels(BatteryAlert::Full) : 0;
	const auto level = describeBattery(battery);
	const auto alertReason = newlyLow ? _("Low battery") : _("Battery charge target reached");
	const auto fullReason = _("Battery fully charged");
	if (fullChannels & Popup)
		mWindow.displayNotificationMessage(fullReason, 4200, false);
	else if (channels & Popup)
		mWindow.displayNotificationMessage(alertReason + ". " + level, 4200, false);

	if ((channels | fullChannels) & Vibration)
	{
		const auto duration = batteryAlertRumble(fullChannels & Vibration ? BatteryAlert::Full : thresholdAlert);
		const char* command = duration == Short ? "knulli-rumble 0.15" :
			duration == Long ? "knulli-rumble 0.65" : "knulli-rumble 0.35";
		Utils::Platform::ProcessStartInfo rumble(command);
		rumble.waitForExit = false;
		rumble.run();
	}

	if (AudioManager::isInitialized())
	{
		auto reader = TextToSpeech::getInstance();
		std::vector<std::string> parts;
		const bool readerEnabled = reader->isEnabled();
		if (chargeChanged && readerEnabled && settings->getBool("TTSChargeAnnouncements"))
		{
			parts.push_back(battery.powerConnected ? _("Charging started") : _("Charging stopped"));
			parts.push_back(level);
		}
		if ((fullChannels & Voice) && readerEnabled)
			parts.push_back(fullReason);
		else if ((channels & Voice) && readerEnabled)
		{
			if (parts.empty())
				parts.push_back(level);
			parts.push_back(alertReason);
		}
		if ((channels | fullChannels) & Tone)
			reader->signalBatteryAlert(newlyHigh || (fullChannels & Tone), Utils::String::join(parts, ". "), mPowerSpeechPending);
		else if (!parts.empty())
			reader->say(Utils::String::join(parts, ". "), mPowerSpeechPending);
	}

	if (full)
		mFullAnnounced = true;
	else if (battery.powerKnown && !battery.powerConnected)
		mFullAnnounced = false;
	if (high)
		mHighAnnounced = true;
	if (newlyLow)
		mLowAnnounced = true;
	else if (battery.powerConnected || battery.level > threshold + 3 || threshold == 0)
		mLowAnnounced = false;
}
#endif
